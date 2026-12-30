"""Learn-a-song sessions: one upload -> all instruments separated, the chosen instrument
transcribed to tab and notation, plus key, tempo, chords and a tuning suggestion.

Same privacy model as practice jobs: explicit consent, temporary files, one-hour expiry,
immediate deletion on request. Streaming-service links are refused (their terms forbid
downloading and the audio is DRM-protected); only direct audio-file links are fetched.
"""
from __future__ import annotations

import asyncio
from dataclasses import dataclass, field
import ipaddress
import json
from pathlib import Path
import shutil
import socket
import subprocess
import time
from urllib.parse import urljoin, urlparse
from uuid import uuid4

from fastapi import APIRouter, File, Form, Header, HTTPException, UploadFile
from fastapi.responses import FileResponse
from pydantic import BaseModel, Field
import numpy as np
import soundfile as sf

from . import compare as take_diff
from . import models
from . import song_analysis as sa
from .instruments import CATALOGUE, resolve_profile
from .refine import combine_refinements, refine_transcription, refinement_gate, skipped_refinement
from .runtime import EXECUTOR, LOCK, ROOT, TTL_SECONDS
from .devices import policy_for

router = APIRouter(prefix='/api/songs')
SONGS: dict = {}
MAX_SONG_BYTES = 120*1024*1024
MAX_SONG_SECONDS = 10*60
TARGET_SR = 44100
STREAMING_HOSTS = ('youtube.com', 'youtu.be', 'spotify.com', 'soundcloud.com', 'music.apple.com', 'tidal.com',
                   'deezer.com', 'bandcamp.com', 'music.amazon', 'pandora.com')


@dataclass
class Song:
    id: str
    folder: Path
    instrument: str
    name: str
    status: str = 'queued'
    stage: str = 'Waiting for audio worker'
    created: float = field(default_factory=time.time)
    result: dict | None = None
    error: str | None = None
    cancelled: bool = False
    active: bool = True
    notes: dict = field(default_factory=dict)     # part id -> transcribed notes (pre-fingering)
    tab_parts: dict | None = None                 # the player's tab lined up with this song
    policy: str = 'cpu'                           # separation device: 'cpu' or 'auto' (graphics card)
    tone: str = 'auto'                            # guitar sound for transcription: auto, clean, crunch, distorted
    transcriber: str = 'basic_pitch'              # note detector chosen in the studio
    comparisons: list = field(default_factory=list)  # last few take-vs-target results (no audio)
    reference: str | None = None                  # optional recording/MIDI for the advisory fingerprint check
    refine: bool = False                          # opt-in render-and-revise loop (also needs FRETWORK_REFINE=1)


def client(x_fretwork_client):
    if x_fretwork_client != 'studio':
        raise HTTPException(403, 'Use the studio client header.')


def cleanup():
    with LOCK:
        for key, song in list(SONGS.items()):
            if time.time()-song.created > TTL_SECONDS:
                song.cancelled = True
                if not song.active:
                    shutil.rmtree(song.folder, ignore_errors=True)
                    del SONGS[key]


def get_song(key) -> Song:
    cleanup()
    with LOCK:
        song = SONGS.get(key)
        if not song or song.cancelled:
            raise HTTPException(404, 'Song session not found or expired.')
        return song


def serialize(song: Song):
    return {'id': song.id, 'name': song.name, 'instrument': song.instrument, 'status': song.status,
            'stage': song.stage, 'error': song.error, 'result': song.result,
            'expires_at': song.created+TTL_SECONDS}


# ---------------------------------------------------------------- input

def check_public_url(url: str):
    """Allow only https links to public hosts; refuse streaming services and private networks."""
    parsed = urlparse(url)
    if parsed.scheme != 'https' or not parsed.hostname:
        raise HTTPException(422, 'Use an https:// link to an audio file.')
    host = parsed.hostname.lower()
    if any(host == h or host.endswith('.'+h) for h in STREAMING_HOSTS):
        raise HTTPException(422, 'Streaming-service links (YouTube, Spotify, SoundCloud and similar) cannot be '
                                 'downloaded: their terms forbid it and the audio is protected. Upload a file you own instead.')
    try:
        infos = socket.getaddrinfo(host, parsed.port or 443, type=socket.SOCK_STREAM)
    except OSError as exc:
        raise HTTPException(422, 'That web address could not be found.') from exc
    for info in infos:
        ip = ipaddress.ip_address(info[4][0])
        if not ip.is_global:
            raise HTTPException(422, 'Links to private or local network addresses are not allowed.')


async def fetch_url(url: str, dest: Path):
    import httpx
    async with httpx.AsyncClient(timeout=60, follow_redirects=False) as http:
        for _ in range(4):
            check_public_url(url)
            async with http.stream('GET', url, headers={'User-Agent': 'GuitarLab/0.3'}) as r:
                if r.status_code in (301, 302, 303, 307, 308) and 'location' in r.headers:
                    url = urljoin(url, r.headers['location'])
                    continue
                if r.status_code != 200:
                    raise HTTPException(422, f'The link returned HTTP {r.status_code}.')
                kind = r.headers.get('content-type', '').split(';')[0].strip().lower()
                if not (kind.startswith('audio/') or kind in ('application/octet-stream', 'application/ogg', 'video/mp4',
                                                               'video/webm', 'video/x-matroska', 'video/quicktime')):
                    raise HTTPException(422, 'That link is a web page, not an audio file. Link directly to an MP3, WAV, FLAC, M4A or OGG file.')
                total = 0
                with dest.open('wb') as out:
                    async for block in r.aiter_bytes(1024*1024):
                        total += len(block)
                        if total > MAX_SONG_BYTES:
                            raise HTTPException(413, 'Songs must be under 120 MB.')
                        out.write(block)
                return Path(urlparse(url).path).name or 'linked-song'
        raise HTTPException(422, 'Too many redirects.')


async def save_upload(upload: UploadFile, dest: Path):
    total = 0
    try:
        with dest.open('wb') as out:
            while block := await upload.read(1024*1024):
                total += len(block)
                if total > MAX_SONG_BYTES:
                    raise HTTPException(413, 'Songs must be under 120 MB.')
                out.write(block)
    finally:
        await upload.close()
    if total == 0:
        raise HTTPException(422, 'The uploaded file is empty.')


def decode(path: Path, min_seconds=5):
    """Decode with libsndfile (WAV/FLAC/OGG/MP3), falling back to ffmpeg for WebM, M4A/AAC, MP4 and
    other containers. Any video track is ignored."""
    try:
        audio, sr = sf.read(path, always_2d=True, dtype='float32')
    except Exception:
        if not shutil.which('ffmpeg'):
            raise ValueError('This format (e.g. WebM, M4A, MP4) needs ffmpeg on the server. Upload WAV, FLAC, OGG or MP3, '
                             'or run the installer again to add ffmpeg.')
        proc = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', str(path), '-vn', '-t', str(MAX_SONG_SECONDS+1),
                               '-f', 'f32le', '-ac', '2', '-ar', str(TARGET_SR), '-'], capture_output=True, timeout=300)
        if proc.returncode != 0 or not proc.stdout:
            raise ValueError('The file could not be decoded as audio.')
        audio, sr = np.frombuffer(proc.stdout, dtype=np.float32).reshape(-1, 2).copy(), TARGET_SR
    if audio.shape[1] > 2:
        audio = audio[:, :2]
    if audio.shape[1] == 1:
        audio = np.repeat(audio, 2, axis=1)
    duration = len(audio)/sr
    if duration < min_seconds:
        raise ValueError(f'The recording is shorter than {min_seconds} seconds.')
    if duration > MAX_SONG_SECONDS:
        raise ValueError('Songs up to 10 minutes are supported. Trim the file and try again.')
    if not np.isfinite(audio).all() or np.sqrt(np.mean(audio**2)) < 1e-4:
        raise ValueError('The audio is silent or invalid.')
    if sr != TARGET_SR:
        import librosa
        audio = librosa.resample(audio.T, orig_sr=sr, target_sr=TARGET_SR).T.astype(np.float32)
        sr = TARGET_SR
    return audio, sr


def write_track(folder: Path, name: str, audio, sr):
    """FLAC for analysis, MP3 for fast playback on phones."""
    sf.write(folder/f'{name}.flac', audio, sr, subtype='PCM_16')
    peak = float(np.max(np.abs(audio))) if len(audio) else 0
    safe = audio/peak*.98 if peak > .98 else audio
    sf.write(folder/f'{name}.mp3', safe, sr, format='MP3')


# ---------------------------------------------------------------- pipeline

STEM_LABELS = {'guitar': 'Guitar', 'bass': 'Bass', 'drums': 'Drums', 'vocals': 'Vocals', 'piano': 'Piano / keys',
               'other': 'Other instruments'}
POSITION_LABELS = {'left': 'left', 'centre': 'centre', 'right': 'right', 'one': '1', 'two': '2'}


def check(song):
    if song.cancelled:
        raise RuntimeError('Session cancelled')


def reference_check(audio, sr, reference):
    """Shazam-style advisory check against an optional reference; never raises, never gates."""
    if not reference:
        return None
    try:
        from . import fingerprint
        ref, ref_sr = fingerprint._load(reference)
        out = fingerprint.match(audio, sr, ref, ref_sr)
        out['reference'] = Path(reference).name
        return out
    except Exception as exc:  # noqa: BLE001 - advisory only
        return {'matched': False, 'status': 'error', 'advisory': True, 'detail': f'check skipped: {exc}'}


def run_song(song: Song):
    import librosa
    try:
        check(song)
        song.status, song.stage = 'decoding', 'Reading the song'
        audio, sr = decode(song.folder/'source')
        (song.folder/'source').unlink(missing_ok=True)       # keep only what is needed
        tracks = song.folder/'tracks'
        tracks.mkdir()
        write_track(tracks, 'mix', audio, sr)
        check(song)
        chosen = models.choose_separator(song.policy)
        song.status, song.stage = 'separating', (
            'Separating the band, then the guitar with the Mega 53 guitar model' if chosen == 'mega'
            else 'Separating every instrument (htdemucs_6s, six stems)' if chosen == 'demucs'
            else 'Separating every instrument (BS-RoFormer SW, six stems)')
        stems, sr_s, provenance = models.run_separator(audio, sr, song.policy)
        check(song)
        song.stage = 'Finding which instruments play'
        peak = float(np.max(np.abs(audio)))
        found = sa.presence(stems, sr_s, peak)
        for name, y in stems.items():
            write_track(tracks, name, y, sr_s)
        from .backing import backing_track
        mix_for_backing = np.asarray(audio, dtype=np.float32)
        mix_for_backing = np.stack([mix_for_backing, mix_for_backing], 1) if mix_for_backing.ndim == 1 else mix_for_backing
        if sr != sr_s:
            import librosa
            mix_for_backing = librosa.resample(mix_for_backing.T, orig_sr=sr, target_sr=sr_s).T.astype(np.float32)
        # Song minus the guitar that was actually transcribed. Mega marks a residual;
        # Demucs and BS-RoFormer SW sum the other stems.
        if provenance.get('residual'):
            guitar = stems[resolve_profile(song.instrument)['separation_stem']]
            n = min(len(mix_for_backing), len(guitar))
            backing = (mix_for_backing[:n] - guitar[:n]).astype(np.float32)
        else:
            backing = backing_track(stems, mix_for_backing)
        write_track(tracks, 'backing', backing, sr_s)
        profile = resolve_profile(song.instrument)
        stem_name = profile['separation_stem']
        solo = song.instrument != 'piano' and sa.solo_recording(found, stem_name)
        if solo:
            # A solo take the separator filed under 'other': transcribe the whole recording.
            mix = np.asarray(audio, dtype=np.float32)
            mix = np.stack([mix, mix], 1) if mix.ndim == 1 else mix
            if sr != sr_s:
                import librosa
                mix = librosa.resample(mix.T, orig_sr=sr, target_sr=sr_s).T.astype(np.float32)
            stems[stem_name] = mix
            write_track(tracks, stem_name, mix, sr_s)
        stem = stems[stem_name]

        song.stage = f'Looking for more than one {profile["name"].lower()} part'
        from .guitar_split import assign_notes, split_guitar_parts
        split = split_guitar_parts(stem, sr_s) if song.instrument != 'piano' else [('centre', stem, 1.0)]
        parts = []
        for pos, y, share in split:
            pid = stem_name if len(split) == 1 else f'{stem_name}_{pos}'
            if len(split) > 1:
                write_track(tracks, pid, y, sr_s)
            label = STEM_LABELS[stem_name] if len(split) == 1 else f'{STEM_LABELS[stem_name]} ({POSITION_LABELS[pos]})'
            parts.append({'id': pid, 'label': label, 'position': pos, 'share': share, 'audio': y})
        if len(parts) == 2:
            similarity = sa.chroma_similarity(parts[0]['audio'], parts[1]['audio'], sr_s)
            for p in parts:
                p['doubled'] = similarity > .9
        check(song)

        duration = len(audio)/sr
        song.stage = 'Estimating tempo, bars and key'
        def mono22(y):
            return librosa.resample(sa.mono(y), orig_sr=sr_s, target_sr=22050)
        drums_present = any(r['stem'] == 'drums' and r['verdict'] == 'present' for r in found)
        rhythm = mono22(stems['drums']+stems['bass']) if drums_present else mono22(audio)
        harmonic = mono22(sum(stems[k] for k in sa.HARMONIC_STEMS if k in stems))
        grid = sa.beat_grid(rhythm, 22050, mono22(stems['bass']), harmonic,
                            mix_audio=librosa.resample(sa.mono(audio), orig_sr=sr, target_sr=22050) if drums_present else None)
        cents = sa.estimate_tuning_cents(harmonic, 22050)
        chroma = librosa.feature.chroma_cqt(y=harmonic+mono22(stems['vocals'])*.5, sr=22050, hop_length=512,
                                            tuning=cents/100)
        key = sa.estimate_key(chroma.sum(axis=1))
        chord_chroma = librosa.feature.chroma_cqt(y=harmonic, sr=22050, hop_length=512, tuning=cents/100)
        # Only beats inside the audio; the grid may start with a pickup bar before 0 s.
        beat_times = [b for b in grid['beats'] if 0 <= b < duration]
        frames = librosa.time_to_frames(beat_times, sr=22050, hop_length=512)
        frames = np.clip(frames, 0, chord_chroma.shape[1]-1)
        bounds = list(frames)+[chord_chroma.shape[1]]
        synced = np.stack([np.median(chord_chroma[:, a:max(b, a+1)], axis=1) for a, b in zip(bounds[:-1], bounds[1:])], axis=1)
        labels = sa.chords_per_beat(synced, key)
        chord_source, chord_note = 'chord templates on the separated instruments', None
        from . import chord_model
        if chord_model.status()[0]:
            # The trained model, on the whole mix (measured better than templates on stems).
            try:
                labels = chord_model.chords_per_beat(librosa.resample(sa.mono(audio), orig_sr=sr, target_sr=22050),
                                                     beat_times, duration, flats=key.get('fifths', 0) < 0 if key else False)
                chord_source = chord_model.NAME
            except Exception as exc:  # keep the template chords
                chord_note = f'The trained chord model failed ({exc}); chords are from templates.'
        chords = sa.chord_segments(labels, beat_times)
        key = sa.resolve_mode(key, chords)
        check(song)

        # Clean, crunch or high gain: from the player's choice, else a guess from the stem.
        tone = sa.tone_estimate(stems[stem_name], sr_s) if song.instrument != 'piano' else None
        sound = song.tone if song.tone != 'auto' else (tone['tone'] if tone else 'clean')
        # Effect-chain estimate (library templates). Informational only: a failure
        # or a hit must not change tone, thresholds, or the stem sent to transcription.
        effects_detected = None
        if song.instrument != 'piano':
            try:
                from .fx.classify import match_effects
                stem_mono = np.array(sa.mono(stems[stem_name]), dtype=np.float64, copy=True)
                effects_detected = match_effects(stem_mono, sr_s)
            except Exception as exc:  # noqa: BLE001 — prototype path
                effects_detected = {'effects': [], 'error': str(exc)}
        thresholds = models.thresholds_for(sound, chosen_by_user=song.tone != 'auto')
        from .transcribers import backend_name, transcription_label as _tx_label
        song.stage = f'Transcribing the {profile["name"].lower()} notes ({_tx_label(song.transcriber)})'
        widest = min(min(t) for t in profile['tunings'].values()) if profile['tunings'] else profile['midi_min']
        # Notation never reaches this path. Audio targets can opt into the loop.
        refine_gate = refinement_gate(song.instrument, song.refine)
        refine_logs = []
        for p in parts:
            check(song)
            # Keep stereo so models.transcribe can run L/R channel merge on the stem.
            y = np.asarray(p['audio'], dtype=np.float32)
            if abs(cents) >= 20:
                # Re-centre an off-A440 recording so notes round to the right semitone.
                if y.ndim == 2 and y.shape[1] >= 2:
                    y = np.stack([librosa.effects.pitch_shift(y[:, c], sr=sr_s, n_steps=-cents/100)
                                  for c in range(y.shape[1])], axis=1)
                else:
                    y = librosa.effects.pitch_shift(sa.mono(y), sr=sr_s, n_steps=-cents/100)
            path = song.folder/f'transcribe-{p["id"]}.wav'
            sf.write(path, y, sr_s, subtype='PCM_16')
            try:
                from . import clean_model
                if clean_model.active_for(sound):
                    # Opt-in (FRETWORK_CLEAN_MODEL=1) second-stage filter for processed guitar only.
                    cand, post = models.transcribe(path, midi_min=widest, midi_max=profile['midi_max'],
                                                   posteriors=True, thresholds=clean_model.CANDIDATE_THRESHOLDS)
                    song.notes[p['id']], _info = clean_model.refine(cand, post, effects_detected)
                else:
                    song.notes[p['id']] = models.transcribe(path, midi_min=widest, midi_max=profile['midi_max'],
                                                            thresholds=thresholds, backend=song.transcriber)
                    if sa.promote_enabled() and song.transcriber == 'basic_pitch':
                        # Low-threshold pool for evidence-gated promotion of missed notes.
                        # An optional backend does not get a Basic Pitch note mixed in.
                        p['candidates'] = models.transcribe(path, midi_min=widest, midi_max=profile['midi_max'],
                                                            thresholds=sa.PROMOTE_THRESHOLDS, backend='basic_pitch')
                if refine_gate is None:
                    song.stage = f'Refining the {p["label"]} transcription until it matches'
                    def progress(msg):
                        check(song)
                        song.stage = msg
                    try:
                        refined = refine_transcription(
                            path, notes=song.notes[p['id']], midi_min=widest, midi_max=profile['midi_max'],
                            tone=sound, on_progress=progress)
                        song.notes[p['id']] = refined['notes']
                        refine_logs.append(dict(refined['refinement'], part=p['id']))
                    except Exception as exc:  # noqa: BLE001 — keep pass 1 if the loop itself breaks
                        refine_logs.append(dict(
                            skipped_refinement(f'refinement failed: {exc}', requested=True), part=p['id']))
            finally:
                path.unlink(missing_ok=True)
        from .guitar_split import sound_split_enabled
        if sound_split_enabled() and len(parts) > 1 and any(len(song.notes[p['id']]) == 0 for p in parts):
            # Pan named two sides, but one side wrote no notes. Read the mixed stem
            # and give each heard note to a guitar from register, timbre and role.
            mix_path = song.folder/'transcribe-guitar-mix.wav'
            sf.write(mix_path, np.asarray(stem, dtype=np.float32), sr_s, subtype='PCM_16')
            try:
                mixed = models.transcribe(mix_path, midi_min=widest, midi_max=profile['midi_max'],
                                          thresholds=thresholds, backend=song.transcriber)
            finally:
                mix_path.unlink(missing_ok=True)
            kept_parts = [p for p in parts if song.notes[p['id']]]
            empty_parts = [p for p in parts if not song.notes[p['id']]]
            if len(kept_parts) == 1 and empty_parts:
                claimed = song.notes[kept_parts[0]['id']]
                extra = [n for n in mixed if not any(
                    c['midi'] == n['midi'] and abs(c['time'] - n['time']) <= 0.05 for c in claimed)]
                if extra:
                    song.notes[empty_parts[0]['id']] = extra
            else:
                first, second = assign_notes(mixed, stem, sr_s)
                if second and len(parts) == 2:
                    song.notes[parts[0]['id']] = first
                    song.notes[parts[1]['id']] = second
        # Lock the beat grid to the transcribed onsets so notes quantise to exact positions.
        onsets = [n['time'] for v in song.notes.values() for n in v]
        grid['beats'] = sa.refine_beats(grid['beats'], onsets)
        grid['bars'] = grid['beats'][::4]
        grid['bpm'] = round(60/float(np.median(np.diff(grid['beats']))), 1)
        # Panning masks leak; find bars where a part only carries another part's bleed and
        # drop those notes so they do not appear twice in tab or count as a second lead.
        edges = sa.bar_edges(grid['bars'], duration)
        if len(parts) > 1:
            levels = {p['position']: sa.bar_levels(p['audio'], sr_s, edges) for p in parts}
            by_pos = {p['position']: song.notes[p['id']] for p in parts}
            bleed = sa.bleed_bars(levels, by_pos, edges)
        else:
            bleed = {p['position']: None for p in parts}
        for p in parts:
            flags = bleed[p['position']]
            if flags:
                song.notes[p['id']] = [n for n in song.notes[p['id']]
                                       if not flags[min(len(flags)-1, max(0, int(np.searchsorted(edges, n['time'], 'right'))-1))]]
            # Ghost cleanup BEFORE roles: harmonic ghosts otherwise make mono riffs look
            # chordal, which labelled them 'rhythm' and skipped drop_overtones entirely.
            song.notes[p['id']] = sa.suppress_harmonic_ghosts(
                song.notes[p['id']], tone=sound, window=.15)
            p['roles'] = sa.bar_roles(song.notes[p['id']], grid['bars'], duration, bleed=flags)
            song.notes[p['id']] = sa.drop_overtones(song.notes[p['id']], p['roles'], window=.15, tone=sound)
            cands = p.pop('candidates', None)
            if cands:
                song.notes[p['id']] = sa.promote_candidates(song.notes[p['id']], cands, p['audio'], sr_s)
            if sa.subpartial_enabled():
                song.notes[p['id']] = sa.drop_sub_partials(song.notes[p['id']], p['audio'], sr_s, tone=sound)
            for i, n in enumerate(song.notes[p['id']]):
                n['id'] = i
            p['role'] = sa.summarise_roles(p['roles'])
            p['notes'] = len(song.notes[p['id']])
            del p['audio']
        if {p['position'] for p in parts} == {'one', 'two'}:
            pooled = []
            for p in parts:
                pooled.extend(song.notes[p['id']])
            first, second = assign_notes(pooled, stem, sr_s)
            if second:
                by_pos = {p['position']: p for p in parts}
                song.notes[by_pos['one']['id']] = first
                song.notes[by_pos['two']['id']] = second
            else:
                mix_path = song.folder/'transcribe-guitar-mix.wav'
                sf.write(mix_path, np.asarray(stem, dtype=np.float32), sr_s, subtype='PCM_16')
                try:
                    mixed = models.transcribe(mix_path, midi_min=widest, midi_max=profile['midi_max'],
                                              thresholds=thresholds, backend=song.transcriber)
                finally:
                    mix_path.unlink(missing_ok=True)
                by_pos = {p['position']: p for p in parts}
                song.notes[by_pos['one']['id']] = mixed
                song.notes[by_pos['two']['id']] = []
            for p in parts:
                p['roles'] = sa.bar_roles(song.notes[p['id']], grid['bars'], duration)
                p['role'] = sa.summarise_roles(p['roles'])
                p['notes'] = len(song.notes[p['id']])
                for i, n in enumerate(song.notes[p['id']]):
                    n['id'] = i
        # A part that is bleed everywhere stays in the mix (it is still part of the guitars'
        # sound) but is labelled 'silent' so the UI does not offer it as something to learn.
        all_notes = [n for v in song.notes.values() for n in v]
        tuning = sa.suggest_tuning(all_notes, cents, profile['tunings'], flats=bool(key and key['fifths'] < 0)) if profile['tunings'] else None

        if tone:
            tone = dict(tone, chosen=song.tone, used=sound)
        song.result = {
            'duration': duration,
            'instruments': [dict(r, label=STEM_LABELS.get(r['stem'], r['stem'])) for r in found],
            'selected_stem': stem_name, 'parts': parts, 'tempo': grid, 'key': key, 'chords': chords,
            'tuning': tuning, 'reference_cents': round(cents, 1), 'tone': tone,
            'effects_detected': effects_detected,
            'provenance': dict(provenance,
                               chords=chord_source,
                               transcription=_tx_label(song.transcriber),
                               onset_threshold=thresholds[0],
                               frame_threshold=thresholds[1]),
            'warnings': [
                *(['Nothing but the guitar plays, so this was treated as a solo recording and the whole take '
                   'was transcribed, including what the separator put in other stems.'] if solo else []),
                'Every result here is an automatic estimate. Check notes and chords by ear and correct them.',
                'Two guitars are told apart by stereo pan when that cue is present, otherwise by timbre, register and playing role. Parts that share those cues and play at the same time can still be mixed up.',
                'Tab positions are suggestions: the same note can be played on several strings.',
            ]+([chord_note] if chord_note else [])+([tone['detail']] if tone and tone['tone'] == 'distorted' and song.tone == 'auto' else [])
             + ([f'Transcribed for a {sound} guitar sound (onset {thresholds[0]}, note {thresholds[1]}).'] if sound != 'clean' else []),
            'refinement': combine_refinements(refine_logs) if refine_logs else skipped_refinement(
                refine_gate or 'no guitar part to refine', requested=bool(song.refine)),
        }
        # Advisory fingerprint side check: computed after every output is final.
        # No reference returns None and the result dict is left untouched, so the
        # breakdown stays byte-identical. A non-match is not an error and only adds this key.
        checked = reference_check(audio, sr, song.reference)
        if checked is not None:
            song.result['reference_check'] = checked
        # Tone match is advisory and runs after every transcription output is final.
        # A failure here must not change notes, thresholds, or the rest of the breakdown.
        if song.instrument != 'piano':
            try:
                from .tone_match import analyze_tone
                stem_audio = stems[stem_name]
                song.result['tone_match'] = analyze_tone(stem_audio, sr_s)
            except Exception as exc:  # noqa: BLE001 — advisory only
                song.result['tone_match'] = {'error': str(exc), 'note': 'Tone match could not be estimated.'}
        song.status, song.stage = 'complete', 'Breakdown ready'
    except Exception as exc:
        song.status, song.stage = 'failed', 'Processing stopped; no substitute was used'
        song.error = str(exc)
    finally:
        with LOCK:
            song.active = False
            if song.cancelled:
                shutil.rmtree(song.folder, ignore_errors=True)
                SONGS.pop(song.id, None)


# ---------------------------------------------------------------- routes

@router.post('', status_code=202)
async def create_song(file: UploadFile | None = File(None), url: str | None = Form(None),
                      consent: bool = Form(False), instrument: str = Form('guitar'), processing: str = Form('cpu'),
                      tone: str = Form('auto'), refine: bool = Form(False), transcriber: str = Form(''),
                      x_fretwork_client: str | None = Header(None)):
    client(x_fretwork_client)
    if not consent:
        raise HTTPException(422, 'Explicit upload consent is required.')
    try:
        policy = policy_for(processing)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    from .transcribers import checked_backend
    try:
        transcriber = checked_backend(transcriber)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    if tone not in ('auto', 'clean', 'crunch', 'distorted'):
        raise HTTPException(422, 'Guitar sound must be auto, clean, crunch or distorted.')
    if (file is None) == (not url):
        raise HTTPException(422, 'Provide either a song file or a link, not both.')
    try:
        resolve_profile(instrument)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    caps = models.capabilities()
    if not caps['separation']['configured'] or not caps['transcription']['configured']:
        raise HTTPException(503, 'Instrument separation and transcription models must both be installed; see server/README.md.')
    if url:
        check_public_url(url.strip())
    cleanup()
    with LOCK:
        if len(SONGS) >= 4 or sum(s.active for s in SONGS.values()) >= 2:
            raise HTTPException(429, 'The song worker is busy. Delete an old song or try again shortly.')
        key = uuid4().hex
        folder = ROOT/f'song-{key}'
        folder.mkdir(mode=0o700)
        song = Song(key, folder, instrument, (file.filename if file else '') or 'Uploaded song',
                    stage='Receiving the song', policy=policy, tone=tone, refine=refine, transcriber=transcriber)
        SONGS[key] = song
    try:
        if file is not None:
            await save_upload(file, folder/'source')
        else:
            song.name = await fetch_url(url.strip(), folder/'source')
        song.name = Path(song.name).name[:120]
        EXECUTOR.submit(run_song, song)
    except BaseException:
        shutil.rmtree(folder, ignore_errors=True)
        with LOCK:
            SONGS.pop(key, None)
        raise
    return serialize(song)


@router.get('/{key}')
def song_status(key: str):
    return serialize(get_song(key))


@router.get('/{key}/tracks/{track}')
def track_audio(key: str, track: str, format: str = 'mp3'):
    song = get_song(key)
    if format not in ('mp3', 'flac') or not track.replace('_', '').isalnum():
        raise HTTPException(404, 'Unknown track.')
    path = song.folder/'tracks'/f'{track}.{format}'
    if not path.is_file():
        raise HTTPException(404, 'Track not ready.')
    return FileResponse(path, media_type='audio/mpeg' if format == 'mp3' else 'audio/flac',
                        headers={'Cache-Control': 'private, max-age=3600'})


class ScoreRequest(BaseModel):
    part: str = Field(default='all', max_length=40)       # a part id, or 'all'
    role: str = Field(default='any', pattern='^(any|lead|rhythm)$')
    tuning: str = Field(default='standard', max_length=40)
    capo: int = Field(default=0, ge=0, le=12)


@router.post('/{key}/score')
def score(key: str, body: ScoreRequest, x_fretwork_client: str | None = Header(None)):
    client(x_fretwork_client)
    song = get_song(key)
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    try:
        profile = resolve_profile(song.instrument, body.tuning if song.instrument != 'piano' else 'none', body.capo)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    parts = {p['id']: p for p in song.result['parts']}
    chosen = list(parts) if body.part == 'all' else [body.part]
    if any(p not in parts for p in chosen):
        raise HTTPException(404, 'Unknown part.')
    notes = []
    for pid in chosen:
        roles = parts[pid]['roles']
        for n in song.notes.get(pid, []):
            if body.role != 'any':
                bar = next((r for r in roles if r['start'] <= n['time'] < r['end']), None)
                if not bar or bar['role'] != body.role:
                    continue
            notes.append(dict(n, part=pid))
    # Doubled parts play the same notes; keep one copy of near-identical events.
    notes.sort(key=lambda n: (n['time'], n['midi']))
    deduped = []
    for n in notes:
        if deduped and n['midi'] == deduped[-1]['midi'] and abs(n['time']-deduped[-1]['time']) < .05:
            continue
        deduped.append(n)
    strings = profile['open_strings']
    tabbed = sa.fingering(deduped, strings, profile['max_fret']) if strings else [dict(n, string=None, fret=None) for n in deduped]
    unplayable = sum(1 for n in tabbed if strings and n['string'] is None)
    key_info = song.result['key']
    label = 'All parts' if body.part == 'all' else parts[body.part]['label']
    if body.role != 'any':
        label += f' · {body.role} passages'
    clef = 'treble8vb' if song.instrument == 'guitar' else 'bass' if song.instrument == 'bass' else 'treble'
    xml = sa.musicxml(tabbed, song.result['tempo']['beats'], key_info, strings, title=Path(song.name).stem,
                      part_name=label, chords=song.result['chords'], tab=bool(strings), clef=clef)
    return {'part': body.part, 'role': body.role, 'label': label, 'instrument_profile': profile,
            'notes': tabbed, 'unplayable_notes': unplayable, 'musicxml': xml,
            'chords': song.result['chords'], 'key': key_info, 'tempo': {k: song.result['tempo'][k] for k in ('bpm', 'time_signature')}}


class CheckRequest(BaseModel):
    part: str = Field(max_length=40)


@router.post('/{key}/check')
async def check_transcription(key: str, body: CheckRequest, x_fretwork_client: str | None = Header(None)):
    """Play one part's transcription back against the audio it was transcribed from, and mark
    the stretches where the two disagree (server/transcription_check.py). The playback is
    written as a track so the studio can play recording, playback, or both."""
    client(x_fretwork_client)
    song = get_song(key)
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    if body.part not in song.notes:
        raise HTTPException(404, 'Unknown part.')
    cached = song.folder/f'check_{body.part}.json'
    if cached.is_file():
        return json.loads(cached.read_text())

    def work():
        from . import transcription_check as tc
        audio, sr = sf.read(song.folder/'tracks'/f'{body.part}.flac', dtype='float32')
        report, played = tc.check(audio, sr, song.notes[body.part])
        write_track(song.folder/'tracks', f'{body.part}_check', played, tc.SR)
        return report

    report = await asyncio.to_thread(work)
    report.update(part=body.part, recording_track=body.part, playback_track=f'{body.part}_check',
                  notes=[{'time': round(float(n['time']), 3), 'duration': round(float(n.get('duration', 0.3)), 3),
                          'midi': int(n['midi'])} for n in song.notes[body.part]])
    cached.write_text(json.dumps(report))
    return report


MUTED_ROLES = {'any': None, 'lead': ('lead', 'mixed'), 'rhythm': ('rhythm',)}


def target_audio(song: Song, parts: list[str], role: str, sr=22050):
    """Mono sum of the chosen parts, silent outside their lead / rhythm bars when asked."""
    import librosa
    known = {p['id']: p for p in song.result['parts']}
    total = None
    for pid in parts:
        if pid not in known:
            raise HTTPException(404, 'Unknown part.')
        y, rate = sf.read(song.folder/'tracks'/f'{pid}.flac', always_2d=True, dtype='float32')
        y = librosa.resample(y.mean(axis=1), orig_sr=rate, target_sr=sr)
        keep = MUTED_ROLES[role]
        if keep:
            gate = np.zeros_like(y)
            for bar in known[pid]['roles']:
                if bar['role'] in keep:
                    gate[int(bar['start']*sr):int(bar['end']*sr)] = 1
            y = y*gate
        total = y if total is None else total[:len(y)]+y[:len(total)]
    return total


@router.post('/{key}/locate')
async def locate_take(key: str, take: UploadFile = File(...), parts: str = Form(...),
                      role: str = Form('any'), x_fretwork_client: str | None = Header(None)):
    """Where in the song does this take belong? Matches against the part being learned."""
    client(x_fretwork_client)
    song = get_song(key)
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    if role not in MUTED_ROLES:
        raise HTTPException(422, 'Unknown role.')
    path = song.folder/f'locate-{uuid4().hex}'
    try:
        await save_upload(take, path)
        try:
            audio, sr = decode(path, min_seconds=2)
        except ValueError as exc:
            raise HTTPException(422, str(exc)) from exc
        import librosa
        y = librosa.resample(audio.mean(axis=1), orig_sr=sr, target_sr=22050)
        ids = [p for p in parts.split(',') if p][:6]
        def work():
            reference = target_audio(song, ids, role)
            return sa.locate(reference, y, 22050, song.result['tempo']['bars'])
        try:
            found = await asyncio.to_thread(work)
        except ValueError as exc:
            raise HTTPException(422, str(exc)) from exc
        return dict(found, take_seconds=len(y)/22050)
    finally:
        path.unlink(missing_ok=True)


def _selected_notes(song: Song, parts: str, role: str):
    """Same part/role selection the score endpoint writes notation from, without fingering."""
    known = {p['id']: p for p in song.result['parts']}
    ids = list(known) if parts in ('', 'all') else [p for p in parts.split(',') if p]
    if any(p not in known for p in ids):
        raise KeyError(parts)
    notes = []
    for pid in ids:
        roles = known[pid]['roles']
        for n in song.notes.get(pid, []):
            if role != 'any':
                bar = next((r for r in roles if r['start'] <= n['time'] < r['end']), None)
                if not bar or bar['role'] != role:
                    continue
            notes.append(dict(n))
    notes.sort(key=lambda n: (n['time'], n['midi']))
    deduped = []
    for n in notes:
        if deduped and n['midi'] == deduped[-1]['midi'] and abs(n['time'] - deduped[-1]['time']) < .05:
            continue
        deduped.append(n)
    return deduped


def _beats_per_bar(tempo):
    sig = str((tempo or {}).get('time_signature') or '4/4')
    try:
        return max(1, int(sig.split('/')[0]))
    except ValueError:
        return 4


def _score_recorded_take(path, targets, backend=None):
    notes, heard = take_diff.transcribe_take_heard(path, backend=backend)
    from .transcribers import clean_take_label
    return take_diff.compare_take(notes, targets, transcription=clean_take_label(backend), heard=heard)


@router.post('/{key}/compare')
async def compare_song_take(key: str, take: UploadFile = File(...), parts: str = Form('all'),
                            role: str = Form('any'), tuning: str = Form('standard'), capo: int = Form(0),
                            start: float = Form(0), end: float = Form(0), speed: float = Form(1),
                            transcriber: str = Form(''), tab_part: str = Form(''),
                            x_fretwork_client: str | None = Header(None)):
    """Transcribe this take (clean guitar) and score it against the stem and the written notation.

    When both targets exist the response has each score plus their average. ``tab_part`` names a
    part of the player's own tab (lined up with this song through /tab-parts): it is then scored
    first and its score is the take's score, because a tab is a far more reliable reference than
    a transcription of a band recording. The last few takes are kept on the session so a player
    can look back without us storing audio.
    """
    client(x_fretwork_client)
    song = get_song(key)
    if song.instrument != 'guitar':
        raise HTTPException(422, 'This comparison is for guitar. Other instruments keep the existing check.')
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    from .transcribers import checked_backend
    try:
        chosen_backend = checked_backend(transcriber or song.transcriber)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    if role not in ('any', 'lead', 'rhythm'):
        raise HTTPException(422, 'Unknown role.')
    if not 0.25 <= speed <= 1.25:
        raise HTTPException(422, 'Speed must be between 25% and 125%.')
    duration = float(song.result.get('duration') or 0)
    if end <= 0:
        end = duration or start + 1
    if start < 0 or end <= start:
        raise HTTPException(422, 'The excerpt end must be after its start.')
    try:
        profile = resolve_profile('guitar', tuning, capo)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    try:
        stem = _selected_notes(song, parts, role)
    except KeyError as exc:
        raise HTTPException(404, 'Unknown part.') from exc
    tempo = song.result['tempo']
    beats = tempo.get('beats') or []
    bpm = float(tempo.get('bpm') or 120)
    per_bar = _beats_per_bar(tempo)
    written = take_diff.notation_notes(stem, beats, profile['open_strings'], profile['max_fret']) if len(beats) > 1 else []
    stem_plain = [{'time': n['time'], 'duration': n['duration'], 'midi': n['midi']} for n in stem]
    stem_w, bars_w, bpm_w, bpb = take_diff.place_in_take_time(
        stem_plain, tempo.get('bars'), start, end, speed, bpm, per_bar)
    note_w, _, _, _ = take_diff.place_in_take_time(written, tempo.get('bars'), start, end, speed, bpm, per_bar)
    targets = [
        {'source': 'stem', 'label': 'Guitar stem', 'notes': stem_w, 'bars': bars_w, 'bpm': bpm_w, 'beats_per_bar': bpb},
        {'source': 'notation', 'label': 'Written notation', 'notes': note_w, 'bars': bars_w, 'bpm': bpm_w, 'beats_per_bar': bpb},
    ]
    if tab_part:
        tab = next((p for p in (song.tab_parts or {}).get('parts', []) if p['name'] == tab_part), None)
        if tab is None:
            raise HTTPException(404, 'That tab part is not loaded for this song. Load the tab again.')
        tab_plain = [{'time': n['time'], 'duration': n.get('duration', 0.25), 'midi': n['midi']} for n in tab['notes']]
        tab_w, _, _, _ = take_diff.place_in_take_time(tab_plain, tempo.get('bars'), start, end, speed, bpm, per_bar)
        if not tab_w:
            raise HTTPException(422, f'The tab part "{tab_part}" has no notes in this stretch of the song.')
        targets.insert(0, {'source': 'tab', 'label': f'Your tab: {tab_part}', 'notes': tab_w, 'bars': bars_w,
                           'bpm': bpm_w, 'beats_per_bar': bpb})
    path = song.folder / f'take-{uuid4().hex}.wav'
    try:
        await save_upload(take, path)
        try:
            info = sf.info(path)
        except Exception as exc:
            raise HTTPException(422, 'The take must be a WAV recording.') from exc
        if info.duration < 0.4:
            raise HTTPException(422, 'The take is shorter than 0.4 seconds.')
        try:
            result = await asyncio.to_thread(_score_recorded_take, path, targets, backend=chosen_backend)
        except models.ModelUnavailable as exc:
            raise HTTPException(503, str(exc)) from exc
        except ValueError as exc:
            raise HTTPException(422, str(exc)) from exc
    finally:
        path.unlink(missing_ok=True)
    overall = None
    if tab_part and result['reports']:
        overall = result['reports'][0]['summary']['overall']
    elif result.get('combined') and result['combined'].get('overall') is not None:
        overall = result['combined']['overall']
    elif result['reports']:
        overall = result['reports'][0]['summary']['overall']
    entry = {'id': uuid4().hex[:8], 'created': time.time(), 'label': f'Take {len(song.comparisons) + 1}',
             'overall': overall, 'comparison': result}
    with LOCK:
        song.comparisons = take_diff.remember_take(song.comparisons, entry)
    return dict(result, take_id=entry['id'],
                history=[{'id': h['id'], 'created': h['created'], 'label': h['label'], 'overall': h['overall']}
                         for h in song.comparisons])


@router.post('/{key}/tone-compare')
async def compare_song_tone(key: str, take: UploadFile = File(...),
                            x_fretwork_client: str | None = Header(None)):
    """Compare a take's tone with the song guitar. Does not transcribe or change notes."""
    client(x_fretwork_client)
    song = get_song(key)
    if song.instrument == 'piano':
        raise HTTPException(422, 'Tone match is for guitar and bass.')
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    path = song.folder / f'tone-take-{uuid4().hex}.wav'
    try:
        await save_upload(take, path)
        try:
            take_audio, take_sr = sf.read(path, dtype='float32', always_2d=False)
        except Exception as exc:
            raise HTTPException(422, 'The take must be a WAV recording.') from exc
        if np.asarray(take_audio).ndim > 1:
            take_audio = np.mean(take_audio, axis=1)
        if len(take_audio) < int(0.4 * take_sr):
            raise HTTPException(422, 'The take is shorter than 0.4 seconds.')
        stem_name = song.result.get('selected_stem') or 'guitar'
        stem_path = song.folder / 'tracks' / f'{stem_name}.flac'
        if not stem_path.is_file():
            raise HTTPException(404, 'The guitar stem is no longer available.')
        from .tone_match import analyze_tone, compare_tones
        song_match = song.result.get('tone_match')
        if not song_match or song_match.get('error'):
            stem_audio, stem_sr = sf.read(stem_path, dtype='float32')
            song_match = analyze_tone(stem_audio, stem_sr)
        take_match = analyze_tone(take_audio, take_sr)
        return compare_tones(song_match, take_match)
    finally:
        path.unlink(missing_ok=True)


@router.delete('/{key}', status_code=204)
def delete_song(key: str, x_fretwork_client: str | None = Header(None)):
    client(x_fretwork_client)
    song = get_song(key)
    with LOCK:
        song.cancelled = True
        if not song.active:
            shutil.rmtree(song.folder, ignore_errors=True)
            SONGS.pop(key, None)


class TabNote(BaseModel):
    time: float = Field(ge=0)
    duration: float = Field(gt=0, le=60)
    midi: int = Field(ge=0, le=127)
    bar: int | None = None
    string: int | None = None
    fret: int | None = None


class TabTrack(BaseModel):
    name: str = Field(max_length=120)
    track: int | None = None
    notes: list[TabNote] = Field(max_length=40000)


class TabPartsRequest(BaseModel):
    tracks: list[TabTrack] = Field(min_length=1, max_length=16)


@router.post('/{key}/tab-parts')
async def tab_parts(key: str, request: TabPartsRequest, x_fretwork_client: str | None = Header(None)):
    """Name and split the song's guitar parts from the player's own tab file.

    The studio reads the tab (repeats played out) and sends each track's notes on the tab's
    clock. The tab is lined up with the recording, each track's notes are moved onto the
    recording's clock, and every note the app heard is given to the tab part it matches."""
    client(x_fretwork_client)
    song = get_song(key)
    if song.status != 'complete' or not song.result:
        raise HTTPException(409, 'Wait for the breakdown to finish.')
    tracks = [{'name': t.name, 'track': t.track, 'notes': [n.model_dump() for n in t.notes]}
              for t in request.tracks if t.notes]
    if not tracks:
        raise HTTPException(422, 'The tab has no pitched notes in the chosen tracks.')
    from . import tab_align as ta

    def work():
        mix, sr = sf.read(song.folder/'tracks'/'mix.flac', dtype='float32')
        mono = mix.mean(axis=1) if mix.ndim > 1 else mix
        everything = [n for t in tracks for n in t['notes']]
        # Charts are often written in standard tuning for songs played a half or whole step down.
        mapping = ta.line_up(everything, mono, sr, transposes=(0, -1, 1, -2, 2))
        placed = ta.place_tracks(tracks, mapping)
        heard = []
        for pid, notes in song.notes.items():
            for n in notes:
                heard.append(dict(n, id=f"{pid}:{n.get('id', len(heard))}", part=pid))
        assigned = ta.assign(heard, placed)
        return mapping, placed, assigned, tab_check(placed, mix, sr)

    def tab_check(placed, mix, sr):
        """Each tab note looked up in the recording (guitar stem when there is one). None when
        the Riley detector is not installed: the tab is still lined up and named."""
        from . import tab_check as tc
        from .transcribers import availability
        if not availability().get('riley', {}).get('installed'):
            return None
        stem = song.folder/'tracks'/'guitar.flac'
        audio, rate = sf.read(stem, dtype='float32') if stem.is_file() else (mix, sr)
        if not np.any(audio):
            audio, rate = mix, sr
        try:
            return tc.check(placed, tc.onset_map(audio, rate))
        except Exception:                                   # weights not downloadable, out of memory…
            import logging
            logging.getLogger(__name__).exception('tab check failed')
            return None

    try:
        mapping, placed, assigned, checked = await asyncio.to_thread(work)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    song.tab_parts = {'parts': placed, 'assigned': assigned}
    return {
        'alignment': {'tempo_ratio': mapping['tempo_ratio'], 'similarity': mapping['similarity'],
                      'start': round(float(ta.to_audio_time(mapping, 0.0)), 2), 'refined': mapping.get('refined', False),
                      'attack_match': mapping.get('attack_match'), 'transpose': mapping.get('transpose', 0),
                      'tab_from': round(float(mapping['tab'][0]), 2), 'tab_to': round(float(mapping['tab'][-1]), 2)},
        'check': checked and {'confirmed': checked['confirmed'], 'stretches': checked['stretches']},
        'parts': [{'name': t['name'], 'track': t['track'], 'sections': t['sections'],
                   'notes': t['notes'], 'match': assigned['match'][t['name']],
                   'confirmed': checked['parts'][i]['confirmed'] if checked else None,
                   'heard_ids': assigned['by_track'][t['name']]} for i, t in enumerate(placed)],
        'unassigned': len(assigned['unassigned']),
        'heard': sum(len(v) for v in song.notes.values()),
    }
