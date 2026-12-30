"""Two-guitar split evaluation on GOAT train items. Research only, CC BY-NC 4.0.

Builds synthetic mixes from train items 4, 5, 46 and 101. Official test items
are refused. Audio stays in a gitignored folder. The report is note F1 at
±50 ms per guitar and assignment accuracy, pan split versus the sound split.

From ``guitar-lab/``::

    python -m benchmarks.two_guitar_eval --root benchmarks/goat/private
"""
from __future__ import annotations

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import soundfile as sf

from benchmarks.goat.score import discover, reference_notes
from benchmarks.goat.split import require_development
from benchmarks.regression.metrics import score_notes
from server.guitar_split import assign_notes, split_guitar_parts
from server.song_analysis import mono, pan_parts

TRAIN_ITEMS = (4, 5, 46, 101)
CONDITIONS = ('stereo', 'mono', 'aac96', 'mp3_128', 'lowpass6k', 'noise')
PANS = ('centre', 'hard')

# Clean or DI against a distorted amp, and two distorted amps.
PAIRS = (
    {'id': '4di_5amp3', 'a': (4, 'di'), 'b': (5, 'amp_3'), 'kind': 'clean_vs_distorted'},
    {'id': '5di_101amp4', 'a': (5, 'di'), 'b': (101, 'amp_4'), 'kind': 'clean_vs_distorted'},
    {'id': '4di_46amp1', 'a': (4, 'di'), 'b': (46, 'amp_1'), 'kind': 'clean_vs_distorted'},
    {'id': '4amp2_5amp3', 'a': (4, 'amp_2'), 'b': (5, 'amp_3'), 'kind': 'two_distorted'},
    {'id': '46amp1_101amp4', 'a': (46, 'amp_1'), 'b': (101, 'amp_4'), 'kind': 'two_distorted'},
    {'id': '4amp1_101amp2', 'a': (4, 'amp_1'), 'b': (101, 'amp_2'), 'kind': 'two_distorted'},
)


def _audio_path(folder: Path, item: int, signal: str) -> Path:
    stem = f'item_{item}' if signal == 'di' else f'item_{item}_{signal}'
    for ext in ('.wav', '.flac'):
        path = folder / f'{stem}{ext}'
        if path.is_file():
            return path
    raise FileNotFoundError(stem)


def load_signal(root: Path, item: int, signal: str):
    found = {i: (folder, midi) for i, folder, midi in discover(root)}
    require_development([item])
    if item not in found:
        raise FileNotFoundError(f'item_{item} is not under {root}')
    folder, midi = found[item]
    path = _audio_path(folder, item, signal)
    y, sr = sf.read(path, dtype='float32')
    if y.ndim == 2:
        y = y.mean(axis=1)
    return y.astype(np.float32), int(sr), midi


def _match_length(a, b):
    n = min(len(a), len(b))
    return a[:n].copy(), b[:n].copy()


def _rms(y):
    return float(np.sqrt(np.mean(np.asarray(y, dtype=np.float64) ** 2)) + 1e-9)


def make_mix(a, b, pan: str):
    a, b = _match_length(a, b)
    b = b * (_rms(a) / _rms(b))
    if pan == 'hard':
        stereo = np.stack([a, b], axis=1)
    else:
        mix = a + b
        stereo = np.stack([mix, mix], axis=1)
    peak = float(np.max(np.abs(stereo))) or 1.0
    stereo = (0.89 * stereo / peak).astype(np.float32)
    a = (0.89 * a / peak).astype(np.float32)
    b = (0.89 * b / peak).astype(np.float32)
    return stereo, a, b


def degrade(stereo, sr, condition: str):
    stereo = np.asarray(stereo, dtype=np.float32)
    if condition == 'stereo':
        return stereo, sr
    if condition == 'mono':
        m = stereo.mean(axis=1)
        return np.stack([m, m], axis=1).astype(np.float32), sr
    if condition == 'lowpass6k':
        out = np.stack([_lowpass(stereo[:, c], sr, 6000) for c in range(stereo.shape[1])], axis=1)
        return out.astype(np.float32), sr
    if condition == 'noise':
        rng = np.random.default_rng(0)
        hiss = rng.normal(0.0, 0.01, size=stereo.shape).astype(np.float32)
        # Soft 6 kHz-ish hiss: differentiate then mix back, a cheap high shelf of noise.
        hiss = hiss + 0.5 * np.diff(hiss, axis=0, prepend=hiss[:1])
        peak = float(np.max(np.abs(stereo + hiss))) or 1.0
        return ((stereo + hiss) * (0.89 / peak)).astype(np.float32), sr
    if condition in ('aac96', 'mp3_128'):
        return _codec(stereo, sr, condition)
    raise ValueError(condition)


def _lowpass(y, sr, hz):
    from scipy.signal import butter, sosfiltfilt
    sos = butter(6, hz, btype='low', fs=sr, output='sos')
    return sosfiltfilt(sos, y).astype(np.float32)


def _codec(stereo, sr, condition):
    suffix = '.m4a' if condition == 'aac96' else '.mp3'
    bitrate = '96k' if condition == 'aac96' else '128k'
    codec = 'aac' if condition == 'aac96' else 'libmp3lame'
    with tempfile.TemporaryDirectory() as folder:
        wav = Path(folder) / 'mix.wav'
        enc = Path(folder) / f'mix{suffix}'
        dec = Path(folder) / 'back.wav'
        sf.write(wav, stereo, sr, subtype='PCM_16')
        subprocess.check_call(
            ['ffmpeg', '-y', '-hide_banner', '-loglevel', 'error', '-i', str(wav),
             '-c:a', codec, '-b:a', bitrate, str(enc)])
        subprocess.check_call(
            ['ffmpeg', '-y', '-hide_banner', '-loglevel', 'error', '-i', str(enc),
             '-ac', '2', '-ar', str(sr), str(dec)])
        y, out_sr = sf.read(dec, dtype='float32', always_2d=True)
        return y.astype(np.float32), int(out_sr)


_NOTE_CACHE = {}


def transcribe(audio, sr):
    """Riley on one part, same decoder the song path uses."""
    import hashlib
    import librosa
    from server import riley

    y = mono(audio).astype(np.float32)
    key = hashlib.sha256(y.tobytes() + str(sr).encode()).hexdigest()
    if key in _NOTE_CACHE:
        return _NOTE_CACHE[key]
    if sr != riley.SAMPLE_RATE:
        y = librosa.resample(y, orig_sr=sr, target_sr=riley.SAMPLE_RATE)
        sr = riley.SAMPLE_RATE
    post = riley.posteriors(y, 'riley')
    notes, _info = riley.decode(post, audio=y, sr=sr)
    slim = [{'time': float(n['time']), 'duration': float(n['duration']), 'midi': int(n['midi'])} for n in notes]
    _NOTE_CACHE[key] = slim
    return slim


def _parts_for(method, stereo, sr):
    if method == 'pan':
        return pan_parts(stereo, sr)
    return split_guitar_parts(stereo, sr, method='sound')


def _assign_estimated(parts_notes, ref_a, ref_b):
    """Map estimated parts onto the two reference guitars by best note-F1 sum."""
    if len(parts_notes) == 1:
        # One mixed part did not name guitar 1 versus guitar 2. Guitar 1 is scored
        # against the mixed notes, and guitar 2 is empty, so the miss is visible.
        notes = parts_notes[0]
        return [notes, []], (score_notes(notes, ref_a)['note_f1'], 0.0)
    n0, n1 = parts_notes[0], parts_notes[1]
    direct = score_notes(n0, ref_a)['note_f1'] + score_notes(n1, ref_b)['note_f1']
    swapped = score_notes(n1, ref_a)['note_f1'] + score_notes(n0, ref_b)['note_f1']
    if direct >= swapped:
        return [n0, n1], (score_notes(n0, ref_a)['note_f1'], score_notes(n1, ref_b)['note_f1'])
    return [n1, n0], (score_notes(n1, ref_a)['note_f1'], score_notes(n0, ref_b)['note_f1'])


def assignment_accuracy(est_parts, ref_a, ref_b, tol=0.05):
    """Share of matched estimated notes that landed on the right guitar."""
    refs = (ref_a, ref_b)
    if len(est_parts) < 2 or not est_parts[0] or not est_parts[1]:
        return 0.0
    ok = total = 0
    for guitar, notes in enumerate(est_parts):
        for note in notes:
            owners = []
            for g, ref in enumerate(refs):
                if any(r['midi'] == note['midi'] and abs(r['time'] - note['time']) <= tol for r in ref):
                    owners.append(g)
            if not owners:
                continue
            total += 1
            if guitar in owners:
                ok += 1
    return (ok / total) if total else 0.0


def score_method(method, stereo, sr, ref_a, ref_b):
    parts = _parts_for(method, stereo, sr)
    notes = [transcribe(audio, sr) for _name, audio, _share in parts]
    if method == 'sound':
        pan_failed = len(parts) < 2 or any(len(n) == 0 for n in notes)
        sound_named = len(parts) == 2 and parts[0][0] in ('one', 'two')
        # Pan already named the parts when both sides wrote notes. If pan found
        # two sides but one side wrote nothing, or pan never split, use the mix.
        if pan_failed or sound_named:
            mixed = transcribe(stereo, sr)
            kept = [n for n in notes if n]
            if len(parts) == 2 and len(kept) == 1 and kept[0]:
                # One pan side wrote notes and the other wrote none. Keep the side
                # that worked, and give unmatched mix notes to the silent side.
                claimed = kept[0]
                extra = []
                for note in mixed:
                    if not any(c['midi'] == note['midi'] and abs(c['time'] - note['time']) <= 0.05 for c in claimed):
                        extra.append(note)
                if extra:
                    notes = [claimed, extra]
                    parts = [('one', stereo, 0.5), ('two', stereo, 0.5)]
            else:
                first, second = assign_notes(mixed, stereo, sr)
                if second:
                    notes = [first, second]
                    parts = [('one', stereo, 0.5), ('two', stereo, 0.5)]
                else:
                    # Register did not separate two guitars. Keep the mixed notes,
                    # which is what the pan split writes when it cannot split.
                    notes = [mixed]
                    parts = [('centre', stereo, 1.0)]
    mapped, f1s = _assign_estimated(notes, ref_a, ref_b)
    return {
        'parts': [p[0] for p in parts],
        'f1_guitar_1': round(float(f1s[0]), 4),
        'f1_guitar_2': round(float(f1s[1]), 4),
        'f1_mean': round(float((f1s[0] + f1s[1]) / 2), 4),
        'assignment_accuracy': round(float(assignment_accuracy(mapped, ref_a, ref_b)), 4),
        'n_notes': [len(n) for n in notes],
    }


def evaluate(root: Path, limit_pairs=None, conditions=None, pans=None):
    require_development(TRAIN_ITEMS)
    rows = []
    pairs = PAIRS[:limit_pairs] if limit_pairs else PAIRS
    conditions = conditions or CONDITIONS
    pans = pans or PANS
    cache = {}
    for pair in pairs:
        for side in ('a', 'b'):
            item, signal = pair[side]
            cache[(item, signal)] = load_signal(root, item, signal)
        ya, sr, midi_a = cache[pair['a']]
        yb, sr_b, midi_b = cache[pair['b']]
        if sr != sr_b:
            raise RuntimeError('sample rates differ')
        stereo0, _a, _b = make_mix(ya, yb, 'centre')
        duration = len(stereo0) / sr
        ref_a = reference_notes(midi_a, duration)
        ref_b = reference_notes(midi_b, duration)
        for pan in pans:
            stereo, _a, _b = make_mix(ya, yb, pan)
            for condition in conditions:
                degraded, dsr = degrade(stereo, sr, condition)
                # References stay on the original clock. Codec delay is small
                # next to the 50 ms window; a constant shift is not fitted.
                pan_score = score_method('pan', degraded, dsr, ref_a, ref_b)
                sound_score = score_method('sound', degraded, dsr, ref_a, ref_b)
                rows.append({
                    'pair': pair['id'],
                    'kind': pair['kind'],
                    'pan': pan,
                    'condition': condition,
                    'pan_split': pan_score,
                    'sound_split': sound_score,
                })
                print(
                    f"{pair['id']} {pan:6s} {condition:10s} "
                    f"pan F1 {pan_score['f1_mean']:.3f} acc {pan_score['assignment_accuracy']:.3f} | "
                    f"sound F1 {sound_score['f1_mean']:.3f} acc {sound_score['assignment_accuracy']:.3f}",
                    flush=True,
                )
    return rows


def summarise(rows):
    table = []
    for pan in PANS:
        for condition in CONDITIONS:
            group = [r for r in rows if r['pan'] == pan and r['condition'] == condition]
            if not group:
                continue
            def mean(method, key):
                return round(float(np.mean([r[method][key] for r in group])), 4)
            table.append({
                'pan': pan,
                'condition': condition,
                'n': len(group),
                'pan_f1': mean('pan_split', 'f1_mean'),
                'sound_f1': mean('sound_split', 'f1_mean'),
                'pan_assign': mean('pan_split', 'assignment_accuracy'),
                'sound_assign': mean('sound_split', 'assignment_accuracy'),
                'sound_beats_or_ties_f1': mean('sound_split', 'f1_mean') + 1e-9 >= mean('pan_split', 'f1_mean'),
                'sound_beats_or_ties_assign': mean('sound_split', 'assignment_accuracy') + 1e-9 >= mean('pan_split', 'assignment_accuracy'),
            })
    wins = all(r['sound_beats_or_ties_f1'] and r['sound_beats_or_ties_assign'] for r in table)
    return {'rows': table, 'beats_or_ties_every_condition': wins}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path('benchmarks/goat/private'))
    parser.add_argument('--out', type=Path, default=Path('benchmarks/goat/private/two_guitar_eval.json'))
    parser.add_argument('--limit-pairs', type=int, default=None)
    parser.add_argument('--condition', action='append', default=None)
    parser.add_argument('--pan', action='append', default=None)
    args = parser.parse_args(argv)
    rows = evaluate(args.root, limit_pairs=args.limit_pairs, conditions=args.condition, pans=args.pan)
    summary = summarise(rows)
    payload = {
        'license': 'GOAT CC BY-NC 4.0, research only. Audio is not in this report.',
        'items': list(TRAIN_ITEMS),
        'held_out_excluded': [35, 60, 103, 118, 152, 156, 166],
        'summary': summary,
        'rows': rows,
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(payload, indent=2) + '\n')
    print(json.dumps(summary, indent=2))
    print(f'wrote {args.out}')


if __name__ == '__main__':
    main()
