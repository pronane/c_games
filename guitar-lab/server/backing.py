"""Song minus the guitar, for playing over.

The backing track is the sum of every stem that is not guitar. When those
stems are missing or silent, it is the mix minus the guitar stem (the
separator residual). Other features, including play-along, call
``backing_track`` or fetch ``/api/songs/{id}/tracks/backing``.
"""
from __future__ import annotations

import numpy as np

GUITAR_NAMES = ('guitar', 'guitar_left', 'guitar_centre', 'guitar_right', 'guitar_one', 'guitar_two')


def _stereo(audio):
    y = np.asarray(audio, dtype=np.float32)
    if y.ndim == 1:
        y = np.stack([y, y], axis=1)
    elif y.shape[1] == 1:
        y = np.repeat(y, 2, axis=1)
    return y[:, :2]


def _fit(audio, n):
    y = _stereo(audio)
    if len(y) == n:
        return y
    out = np.zeros((n, 2), np.float32)
    out[: min(n, len(y))] = y[:n]
    return out


def backing_track(stems, mix=None, guitar_key='guitar'):
    """Stereo song-minus-guitar.

    ``stems`` maps names to arrays. Guitar parts (``guitar``, ``guitar_left``,
    ...) are left out. If the remaining stems are missing or nearly silent and
    ``mix`` is given, the residual ``mix - guitar`` is used instead.
    """
    guitar = None
    others = []
    length = 0
    for name, audio in (stems or {}).items():
        y = _stereo(audio)
        length = max(length, len(y))
        if name == guitar_key or name.startswith('guitar_'):
            guitar = y if guitar is None else guitar + _fit(y, len(guitar))
        elif name not in ('mix', 'backing'):
            others.append(y)
    if mix is not None:
        length = max(length, len(_stereo(mix)))
    if length == 0:
        return np.zeros((0, 2), np.float32)

    if others:
        summed = np.zeros((length, 2), np.float32)
        energy = 0.0
        for y in others:
            fitted = _fit(y, length)
            summed += fitted
            energy += float(np.mean(np.square(fitted)))
        if energy > 1e-8:
            return summed

    if mix is None or guitar is None:
        return np.zeros((length, 2), np.float32)
    return (_fit(mix, length) - _fit(guitar, length)).astype(np.float32)
