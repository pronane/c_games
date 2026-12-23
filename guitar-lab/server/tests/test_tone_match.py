"""Tone-match estimates: gain, EQ, effects, uncertainty, take comparison."""
from __future__ import annotations

import io

import numpy as np
import soundfile as sf
from fastapi.testclient import TestClient

from server.fx.renderers import apply_effect
from server.tone_match import NOT_SURE, analyze_tone, compare_tones
from training.amp import reamp
from training.riffs import pluck

SR = 22050
HEADERS = {'X-Fretwork-Client': 'studio'}


def _phrase(seconds=6.0, kind='lead', seed=0):
    rng = np.random.default_rng(seed)
    out = np.zeros(int(seconds * SR))
    t = 0.05
    notes = [52, 55, 57, 59, 64, 62, 59, 55]
    i = 0
    while t < seconds - 0.45:
        dur = 1.6 if kind == 'sustain' else 0.32
        y = pluck(notes[i % len(notes)], dur, rng, palm=(kind == 'chug'), sr=SR)
        a = int(t * SR)
        out[a:a + len(y)] += y[:len(out) - a]
        t += 1.85 if kind == 'sustain' else 0.38
        i += 1
    peak = np.max(np.abs(out)) + 1e-9
    return (out / peak * 0.55).astype(np.float32)


def test_quiet_audio_is_not_sure():
    out = analyze_tone(np.zeros(SR, np.float32), SR)
    assert out['gain']['label'] == NOT_SURE
    assert all(e['status'] == NOT_SURE for e in out['effects'].values())


def test_clean_phrase_is_not_called_high_gain():
    out = analyze_tone(_phrase(), SR)
    assert out['gain']['lean'] != 'high-gain'
    assert out['effects']['fuzz']['status'] != 'present'


def test_hard_clip_raises_gain_and_fuzz():
    dry = _phrase()
    wet = np.tanh(18 * dry).astype(np.float32) * 0.5
    clean = analyze_tone(dry, SR)
    driven = analyze_tone(wet, SR)
    assert driven['gain']['scores']['high-gain'] >= clean['gain']['scores']['high-gain']
    assert driven['effects']['fuzz']['confidence'] > clean['effects']['fuzz']['confidence']
    assert driven['settings']['knobs']['gain'] >= clean['settings']['knobs']['gain']


def test_delay_on_a_riff_is_detected_and_timed():
    dry = _phrase()
    wet = apply_effect('delay', dry, sr=SR, delay_ms=310, feedback=0.42, mix=0.42)
    out = analyze_tone(wet, SR)
    delay = out['effects']['delay']
    assert delay['status'] == 'present', delay
    assert delay['lag_s'] is not None and abs(delay['lag_s'] - 0.31) < 0.04


def test_sustained_notes_are_not_confidently_called_delay():
    out = analyze_tone(_phrase(kind='sustain'), SR)
    assert out['effects']['delay']['status'] != 'present', out['effects']['delay']


def test_reverb_raises_reverb_confidence():
    dry = _phrase()
    wet = apply_effect('reverb', dry, sr=SR, rt60=1.5, mix=0.5)
    assert analyze_tone(wet, SR)['effects']['reverb']['confidence'] >= analyze_tone(dry, SR)['effects']['reverb']['confidence']


def test_eq_tilt_follows_a_bass_boost():
    dry = _phrase()
    # Simple one-pole low shelf via FFT scale of lows.
    spec = np.fft.rfft(dry)
    freqs = np.fft.rfftfreq(len(dry), 1 / SR)
    spec[freqs < 250] *= 3.0
    bass = np.fft.irfft(spec, n=len(dry)).astype(np.float32)
    dry_eq = analyze_tone(dry, SR)['eq']
    bass_eq = analyze_tone(bass, SR)['eq']
    assert bass_eq['shares']['bass'] > dry_eq['shares']['bass']
    assert bass_eq['knobs']['bass'] >= dry_eq['knobs']['bass']


def test_compare_says_less_gain_when_take_is_hotter():
    dry = _phrase()
    song = analyze_tone(dry, SR)
    take = analyze_tone(np.tanh(18 * dry).astype(np.float32) * 0.5, SR)
    cmp = compare_tones(song, take)
    assert any('gain' in a for a in cmp['advice']) or 'gain' in cmp['summary']
    assert 'settings' in song and 'nam' in song
    assert 'does not download' in song['nam']['licence_note']


def test_guitarset_reamp_orders_clean_below_high_gain():
    import pathlib
    path = pathlib.Path(__file__).resolve().parents[2] / 'benchmarks/regression/data/guitarset/05_Rock1-90-C#_solo_mic.wav'
    y, sr = sf.read(path, dtype='float32')
    if y.ndim > 1:
        y = y.mean(1)
    y = y[: sr * 8]
    rng = np.random.default_rng(1)
    clean = analyze_tone(y, sr)
    high = analyze_tone(reamp(y, sr, rng, 'high_gain'), sr)
    assert clean['gain']['crest'] > high['gain']['crest']
    assert high['effects']['fuzz']['confidence'] >= clean['effects']['fuzz']['confidence']


def test_song_compare_endpoint_does_not_need_transcription(monkeypatch, tmp_path):
    from server import songs
    from server import app as module

    key = 'tone-song'
    folder = tmp_path / key
    tracks = folder / 'tracks'
    tracks.mkdir(parents=True)
    dry = _phrase(seconds=4)
    sf.write(tracks / 'guitar.flac', dry, SR)
    song = songs.Song(key, folder, 'guitar', 'clip.wav', status='complete',
                      result={'duration': 4.0, 'tone_match': analyze_tone(dry, SR),
                              'selected_stem': 'guitar'})
    songs.SONGS[key] = song
    try:
        client = TestClient(module.app)
        buf = io.BytesIO()
        wet = np.tanh(16 * dry).astype(np.float32) * 0.5
        sf.write(buf, wet, SR, format='WAV')
        r = client.post(f'/api/songs/{key}/tone-compare', headers=HEADERS,
                        files={'take': ('take.wav', buf.getvalue(), 'audio/wav')})
        assert r.status_code == 200, r.text
        body = r.json()
        assert 'summary' in body and 'advice' in body
        missing = client.post(f'/api/songs/{key}/tone-compare',
                              files={'take': ('take.wav', buf.getvalue(), 'audio/wav')})
        assert missing.status_code == 403
    finally:
        songs.SONGS.pop(key, None)
