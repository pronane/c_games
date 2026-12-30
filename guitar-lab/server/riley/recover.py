"""Missed-note recovery for amplifier guitar.

Lower-threshold Riley candidates are added only when the onset peak, the frame
posterior, and a free pitch all agree. Ungated recovery raised some weak
amplifiers and lowered item 4 amplifiers 2 and 5. The gated path runs only
when the effect guess is overdrive or heavy distortion and the decoded list
is still sparse (at most 2.4 notes a second), and each candidate must clear a
higher onset and envelope floor. A collapsed repeat pile is left alone:
adding lower-threshold notes back onto item 5 reintroduced the retriggers. The gated path is the default. ``FRETWORK_RILEY_AMP_RECOVER=1`` repeats the
old ungated comparison. ``FRETWORK_RILEY_AMP_RECOVER=0`` turns recovery off.
"""
from __future__ import annotations

import os

import numpy as np

from . import config
from .sustain import envelope_rise

MIN_ONSET = 0.38
FRAME_FLOOR = 0.30
ENV_FLOOR = 1.04
ONSET_FLOOR = 0.30
GATED_MIN_ONSET = 0.46
GATED_FRAME_FLOOR = 0.38
GATED_ENV_FLOOR = 1.12
GATED_MAX_NPS = 2.4
GATED_MAX_DURATION_S = 45.0
HELP_FAMILIES = ('heavy', 'overdrive')


def recovery_mode() -> str:
    """``gated`` (default), ``ungated`` (the rejected comparison) or ``off``."""
    flag = os.getenv('FRETWORK_RILEY_AMP_RECOVER')
    if flag == '0':
        return 'off'
    if flag == '1':
        return 'ungated'
    return 'gated'


def recovery_enabled() -> bool:
    return recovery_mode() != 'off'


def recovery_should_run(family, notes, duration_s) -> bool:
    """True when this stretch is a weak amplifier the recovery is allowed to touch."""
    mode = recovery_mode()
    if mode == 'off' or family not in HELP_FAMILIES:
        return False
    if mode == 'ungated':
        return True
    if duration_s is None or duration_s <= 0:
        return False
    # Long song-path takes stay on the locked decoder. The GOAT train clips
    # that gained notes are all under 45 s.
    if float(duration_s) > GATED_MAX_DURATION_S:
        return False
    return (len(notes) / float(duration_s)) <= GATED_MAX_NPS


def _peak(onset, midi, time, radius=3):
    if onset is None or midi is None:
        return 0.0
    col = int(midi) - config.begin_note
    if not 0 <= col < onset.shape[1]:
        return 0.0
    c = int(round(float(time) * config.frames_per_second))
    sl = onset[max(0, c - radius):c + radius + 1, col]
    return float(sl.max()) if len(sl) else 0.0


def _frame_peak(frame, midi, time, radius=4):
    if frame is None or midi is None:
        return 0.0
    col = int(midi) - config.begin_note
    if not 0 <= col < frame.shape[1]:
        return 0.0
    c = int(round(float(time) * config.frames_per_second))
    sl = frame[max(0, c - radius):c + radius + 1, col]
    return float(sl.max()) if len(sl) else 0.0


def _near(notes, note, tol=0.05):
    midi = note.get('midi')
    t = float(note['time'])
    return any(n.get('midi') == midi and abs(float(n['time']) - t) <= tol for n in notes)


def _sounding(notes, midi, time):
    for note in notes:
        if note.get('midi') != midi:
            continue
        start = float(note['time'])
        end = start + float(note['duration'])
        if start - 0.08 <= time <= end + 0.02:
            return True
    return False


def recover_missed(notes, post, audio, sr, gated=None):
    """Add confirmed onset-0.3 candidates. Returns ``(notes, n_added)``."""
    from . import notes_from_posteriors

    if gated is None:
        gated = recovery_mode() == 'gated'
    min_onset = GATED_MIN_ONSET if gated else MIN_ONSET
    frame_floor = GATED_FRAME_FLOOR if gated else FRAME_FLOOR
    env_floor = GATED_ENV_FLOOR if gated else ENV_FLOOR
    peak_keep = 0.52 if gated else 0.48

    cand = notes_from_posteriors(post, onset=ONSET_FLOOR)
    onset = None if post.get('reg_onset_output') is None else np.asarray(post['reg_onset_output'])
    frame = None if post.get('frame_output') is None else np.asarray(post['frame_output'])
    added = []
    for note in cand:
        if _near(notes, note) or _near(added, note):
            continue
        peak = _peak(onset, note.get('midi'), note['time'])
        fr = _frame_peak(frame, note.get('midi'), note['time'])
        if peak < min_onset or fr < frame_floor:
            continue
        if _sounding(notes, note.get('midi'), float(note['time'])):
            continue
        rise = envelope_rise(audio, sr, note['time'])
        if rise < env_floor and peak < peak_keep:
            continue
        harmonic = False
        for other in list(notes) + added:
            if abs(float(other['time']) - float(note['time'])) > 0.04:
                continue
            delta = int(note['midi']) - int(other['midi'])
            if delta in (12, 19, 24, 7, -12) and _peak(onset, other.get('midi'), other['time']) + 0.02 >= peak:
                harmonic = True
                break
        if harmonic:
            continue
        added.append(dict(note))
    out = list(notes) + added
    out.sort(key=lambda n: (n['time'], n.get('midi') or 0))
    return out, len(added)
