"""Sound-based two-guitar split. Pan stays in charge when left and right differ."""
import numpy as np

from server import guitar_split as gs
from server import song_analysis as sa


def _pluck(freq, n, sr, period, amp=0.3, bright=False):
    t = np.arange(n) / sr
    y = np.zeros(n, np.float32)
    for start in np.arange(0.15, n / sr - 0.2, period):
        i0 = int(start * sr)
        length = min(int(0.28 * sr), n - i0)
        env = np.exp(-np.linspace(0, 5 if not bright else 2.2, length)).astype(np.float32)
        tone = np.sin(2 * np.pi * freq * t[i0:i0 + length])
        if bright:
            tone = tone + 0.45 * np.sin(2 * np.pi * freq * 3 * t[i0:i0 + length])
            tone = np.tanh(2.4 * tone)
        y[i0:i0 + length] += (amp * env * tone).astype(np.float32)
    return y


def test_hard_pan_still_splits_left_and_right():
    sr = 22050
    n = sr * 3
    left = _pluck(196, n, sr, 0.5)
    right = _pluck(659, n, sr, 0.37, bright=True)
    stem = np.stack([left, right], axis=1)
    parts = gs.split_guitar_parts(stem, sr, method='sound')
    assert [p[0] for p in parts] == ['left', 'right']
    total = sum(p[1] for p in parts)
    assert np.max(np.abs(total - stem)) < 1e-3


def test_centre_mix_of_two_timbres_splits_without_pan():
    sr = 22050
    n = sr * 4
    clean = _pluck(196, n, sr, 0.55, bright=False)
    dirty = _pluck(523, n, sr, 0.31, bright=True)
    mix = clean + dirty
    stem = np.stack([mix, mix], axis=1).astype(np.float32)
    assert sa.pan_parts(stem, sr)[0][0] == 'centre'
    parts = gs.split_guitar_parts(stem, sr, method='sound')
    assert [p[0] for p in parts] == ['one', 'two']
    assert all(p[1].shape == stem.shape for p in parts)


def test_one_guitar_in_the_centre_stays_one_part():
    sr = 22050
    n = sr * 3
    one = _pluck(247, n, sr, 0.4)
    stem = np.stack([one, one], axis=1).astype(np.float32)
    # The app path stays conservative: one centre guitar is not invented as two.
    parts = gs.split_guitar_parts(stem, sr, method='auto')
    assert len(parts) == 1 and parts[0][0] == 'centre'


def test_flag_off_keeps_the_pan_split(monkeypatch):
    monkeypatch.delenv('FRETWORK_SOUND_GUITAR_SPLIT', raising=False)
    sr = 22050
    n = sr * 3
    mix = _pluck(196, n, sr, 0.5) + _pluck(523, n, sr, 0.3, bright=True)
    stem = np.stack([mix, mix], axis=1).astype(np.float32)
    parts = gs.split_guitar_parts(stem, sr, method='auto')
    assert [p[0] for p in parts] == ['centre']
    monkeypatch.setenv('FRETWORK_SOUND_GUITAR_SPLIT', '1')
    # Flag on still leaves one centre guitar as one part.
    one = _pluck(247, n, sr, 0.4)
    solo = gs.split_guitar_parts(np.stack([one, one], axis=1).astype(np.float32), sr, method='auto')
    assert len(solo) == 1 and solo[0][0] == 'centre'
    # Flag on still leaves a hard-panned pair to the pan split.
    left = _pluck(196, n, sr, 0.5)
    right = _pluck(659, n, sr, 0.37, bright=True)
    panned = gs.split_guitar_parts(np.stack([left, right], axis=1), sr, method='auto')
    assert [p[0] for p in panned] == ['left', 'right']


def test_notes_in_two_registers_are_assigned_apart():
    sr = 22050
    n = sr * 2
    audio = np.stack([_pluck(196, n, sr, 0.4), _pluck(196, n, sr, 0.4)], axis=1)
    notes = (
        [{'time': 0.2 + 0.3 * i, 'duration': 0.2, 'midi': 48} for i in range(4)]
        + [{'time': 0.35 + 0.3 * i, 'duration': 0.2, 'midi': 72} for i in range(4)]
    )
    low, high = gs.assign_notes(notes, audio, sr, force=True)
    assert {n['midi'] for n in low} == {48}
    assert {n['midi'] for n in high} == {72}


def test_viterbi_keeps_a_voice_from_flickering():
    cost = np.array([[0.1, 2.0], [0.2, 1.8], [1.7, 0.2], [0.1, 1.9], [0.2, 1.7]])
    path = gs._viterbi_labels(cost, stay=1.4)
    assert list(path) == [0, 0, 0, 0, 0]
