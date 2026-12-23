"""Automatic guitar effect and tone guess for the Riley decoder.

Each 20 s stretch is labelled from the waveform: clean or DI, reverb or delay,
overdrive, or heavy distortion. The labels choose decoder behaviour. Clean and
uncertain stretches keep the existing reverb onset rule and are not collapsed.
A stretch is heavy only when the older tone guess already says distorted, so a
clean DI is not treated as an amplifier. Reverb is the same wet onset-ratio the
decoder already uses.
"""
from __future__ import annotations

import numpy as np

WINDOW_S = 20.0


def _slice(audio, sr, start, end):
    a = max(0, int(round(start * sr)))
    b = min(len(audio), int(round(end * sr)))
    if b - a < sr // 4:
        return None
    return np.asarray(audio[a:b], dtype=np.float32)


def classify_window(audio, sr, wet=False):
    """One stretch: tone, whether it is wet, and the decoder family."""
    from server.song_analysis import tone_estimate

    if audio is None or sr is None or len(audio) < 16:
        return {
            'tone': 'uncertain', 'effect': 'clean', 'wet': bool(wet),
            'family': 'reverb' if wet else 'clean',
        }
    guess = tone_estimate(audio, sr)
    tone = guess.get('tone') or 'uncertain'
    if tone == 'distorted':
        family = 'heavy'
        effect = 'distortion'
    elif tone == 'crunch':
        family = 'overdrive'
        effect = 'overdrive'
    elif wet:
        family = 'reverb'
        effect = 'reverb'
    elif tone == 'clean':
        family = 'clean'
        effect = 'clean'
    else:
        family = 'clean'
        effect = 'uncertain'
    return {
        'tone': tone,
        'effect': effect,
        'wet': bool(wet),
        'family': family,
        'brightness': guess.get('brightness'),
        'loudness_spread_db': guess.get('loudness_spread_db'),
        'crest_factor': guess.get('crest_factor'),
    }


def classify_track(audio, sr, wet_windows=None, window_s=WINDOW_S):
    """Label each decoder window. ``wet_windows`` is one bool per stretch."""
    if audio is None or sr is None:
        return []
    y = np.asarray(audio, dtype=np.float32)
    if y.ndim > 1:
        y = y.mean(axis=-1)
    duration = len(y) / float(sr)
    n = max(1, int(np.ceil(duration / window_s)))
    labels = []
    for index in range(n):
        start = index * window_s
        end = min(duration, start + window_s)
        wet = bool(wet_windows[index]) if wet_windows is not None and index < len(wet_windows) else False
        piece = _slice(y, sr, start, end)
        row = classify_window(piece, sr, wet=wet)
        row['start'] = round(start, 3)
        row['end'] = round(end, 3)
        labels.append(row)
    return labels


def track_family(labels):
    """The family that covers most of the labelled stretches."""
    if not labels:
        return 'clean'
    counts = {}
    for row in labels:
        counts[row['family']] = counts.get(row['family'], 0) + 1
    return max(counts, key=counts.get)
