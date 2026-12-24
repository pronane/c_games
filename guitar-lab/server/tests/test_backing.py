"""Song-minus-guitar backing track."""
import numpy as np

from server.backing import backing_track


def _tone(n, freq=220, sr=1000):
    t = np.arange(n) / sr
    y = (0.2 * np.sin(2 * np.pi * freq * t)).astype(np.float32)
    return np.stack([y, y], axis=1)


def test_backing_is_the_sum_of_non_guitar_stems():
    n = 1000
    guitar = _tone(n, 330)
    bass = _tone(n, 80)
    drums = _tone(n, 50)
    stems = {'guitar': guitar, 'bass': bass, 'drums': drums, 'vocals': np.zeros_like(guitar),
             'piano': np.zeros_like(guitar), 'other': np.zeros_like(guitar)}
    backing = backing_track(stems, mix=guitar + bass + drums)
    assert backing.shape == (n, 2)
    assert np.allclose(backing, bass + drums, atol=1e-6)


def test_backing_falls_back_to_the_residual_when_other_stems_are_silent():
    n = 800
    guitar = _tone(n, 330)
    mix = guitar + _tone(n, 90)
    silent = np.zeros_like(guitar)
    stems = {'guitar': guitar, 'bass': silent, 'drums': silent, 'vocals': silent, 'piano': silent, 'other': silent}
    backing = backing_track(stems, mix=mix)
    assert np.allclose(backing, mix - guitar, atol=1e-5)


def test_guitar_parts_are_left_out_of_the_sum():
    n = 400
    left = _tone(n, 300)
    right = _tone(n, 360)
    bass = _tone(n, 70)
    stems = {'guitar_left': left, 'guitar_right': right, 'bass': bass, 'guitar': left + right}
    backing = backing_track(stems)
    assert np.allclose(backing, bass, atol=1e-6)
