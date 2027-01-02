"""Effect labels, held-repeat collapse, and the rejected recovery flag."""
import numpy as np

from server.riley.effects import classify_window, track_family
from server.riley.recover import recovery_enabled
from server.riley.sustain import (
    collapse_held_repeats, collapse_pile, drop_octave_ghosts, file_is_repeat_pile,
)


def _note(time, midi, duration=0.2):
    return {'time': time, 'duration': duration, 'midi': midi, 'amplitude': 0.5}


def test_clean_plucks_and_clipped_sustain_get_different_families():
    sr = 16000
    t = np.arange(int(sr * 0.5)) / sr
    pluck = (np.sin(2 * np.pi * 196 * t) + 0.5 * np.sin(2 * np.pi * 392 * t)) * np.exp(-t * 8)
    clean = np.tile(pluck, 8).astype(np.float32) * 0.3
    distorted = np.clip(clean * 40, -0.3, 0.3).astype(np.float32)
    assert classify_window(clean, sr)['family'] == 'clean'
    assert classify_window(distorted, sr)['family'] == 'heavy'
    assert classify_window(clean, sr, wet=True)['family'] == 'reverb'
    assert track_family([{'family': 'heavy'}, {'family': 'heavy'}, {'family': 'clean'}]) == 'heavy'


def test_repeat_pile_needs_enough_same_pitch_neighbours():
    dry = [_note(i * 0.2, 52) for i in range(16)]
    strict = dry[::2]
    assert file_is_repeat_pile(dry, strict)
    other = [_note(i * 0.5, 40 + i) for i in range(12)]
    assert not file_is_repeat_pile(other, other[:2])
    sparse = [_note(i * 0.5, 52) for i in range(20)]
    assert collapse_pile(dry, strict, sparse, duration_s=20.0)
    dense = [_note(i * 0.1, 52) for i in range(80)]
    assert not collapse_pile(dry, strict, dense, duration_s=20.0)
    mid = [_note(i * 0.38, 52) for i in range(53)]
    assert not collapse_pile(dry, strict, mid, duration_s=20.0)


def test_held_repeat_collapses_only_when_the_envelope_does_not_rise():
    sr = 16000
    frame = np.ones((80, 88), np.float32)
    held = np.full(sr, 0.2, np.float32)
    notes = [_note(0.10, 40, 0.15), _note(0.40, 40, 0.15)]
    collapsed, n = collapse_held_repeats(notes, frame, held, sr)
    assert n == 1 and len(collapsed) == 1
    attack = held.copy()
    attack[int(0.40 * sr):] = 0.8
    kept, n_kept = collapse_held_repeats(notes, frame, attack, sr)
    assert n_kept == 0 and len(kept) == 2
    dipped = frame.copy()
    dipped[10:40, 19] = 0.2
    kept_dip, n_dip = collapse_held_repeats(notes, dipped, held, sr)
    assert n_dip == 0 and len(kept_dip) == 2


def test_octave_ghost_drops_the_lower_partial_and_keeps_a_lone_note():
    notes = [_note(1.0, 75, 0.4), _note(1.02, 63, 0.3), _note(2.0, 73, 0.2)]
    kept, n = drop_octave_ghosts(notes, onset=None)
    assert n == 1
    assert [note['midi'] for note in kept] == [75, 73]


def test_recovery_defaults_to_the_gated_path(monkeypatch):
    from server.riley.recover import recovery_mode, recovery_should_run
    monkeypatch.delenv('FRETWORK_RILEY_AMP_RECOVER', raising=False)
    assert recovery_enabled() is True
    assert recovery_mode() == 'gated'
    monkeypatch.setenv('FRETWORK_RILEY_AMP_RECOVER', '1')
    assert recovery_mode() == 'ungated'
    monkeypatch.setenv('FRETWORK_RILEY_AMP_RECOVER', '0')
    assert recovery_enabled() is False
    assert recovery_mode() == 'off'
    monkeypatch.delenv('FRETWORK_RILEY_AMP_RECOVER', raising=False)
    sparse = [{'time': 0.1, 'duration': 0.2, 'midi': 52}]
    dense = [{'time': i * 0.1, 'duration': 0.08, 'midi': 52} for i in range(40)]
    assert recovery_should_run('heavy', sparse, duration_s=20.0)
    assert recovery_should_run('overdrive', sparse, duration_s=20.0)
    assert not recovery_should_run('clean', sparse, duration_s=20.0)
    assert not recovery_should_run('reverb', sparse, duration_s=20.0)
    assert not recovery_should_run('heavy', dense, duration_s=10.0)
    assert not recovery_should_run('heavy', sparse, duration_s=120.0)
