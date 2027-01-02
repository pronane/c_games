"""Riley et al.'s high-resolution guitar transcriber, run inside the engine.

The CRNN (Kong et al.'s onset/offset/frame/velocity regression model) and its note decoder
are adapted into this folder, so no extra package is needed beyond torchlibrosa. The
checkpoint (about 100 MB) is fetched from Hugging Face on first use and cached.
"""
from __future__ import annotations

import numpy as np

from . import config

REPO = 'xavriley/midi-transcription-models'
CHECKPOINTS = {'riley': 'guitar-fl.pth', 'gaps': 'guitar-gaps.pth'}
SAMPLE_RATE = config.sample_rate
# Published decoder thresholds.
THRESHOLDS = {'onset': 0.3, 'offset': 0.3, 'frame': 0.1}

_loaded: dict = {}


def clear_cache():
    """Drop loaded Riley weights so a later checkpoint path can take effect."""
    _loaded.clear()
    from .adapter import clear_adapter_cache
    clear_adapter_cache()


def load(which: str = 'riley', device: str = 'cpu'):
    """The model for `which` ('riley' or 'gaps'), downloading its checkpoint the first time."""
    key = (which, device)
    if key in _loaded:
        return _loaded[key]
    import torch
    from huggingface_hub import hf_hub_download
    from .models import Regress_onset_offset_frame_velocity_CRNN
    import os
    custom = os.environ.get('FRETWORK_RILEY_CHECKPOINT') if which == 'riley' else None
    path = custom or hf_hub_download(repo_id=REPO, filename=CHECKPOINTS[which])
    model = Regress_onset_offset_frame_velocity_CRNN(frames_per_second=config.frames_per_second,
                                                    classes_num=config.classes_num)
    # The checkpoints are plain pickles from before torch 2.6's weights-only default.
    state = torch.load(path, map_location=device, weights_only=False)
    model.load_state_dict(state['model'] if 'model' in state else state, strict=False)
    model.to(device).eval()
    _loaded[key] = model
    return model


def posteriors(audio: np.ndarray, which: str = 'riley', device: str = 'cpu', segment_s: float = 10.0):
    """Frame-wise outputs for mono 16 kHz audio: reg_onset/offset, frame, velocity (frames x 88)."""
    import torch
    model = load(which, device)
    seg = int(segment_s * SAMPLE_RATE)
    n = len(audio)
    padded = np.concatenate([audio.astype(np.float32), np.zeros(max(seg, int(np.ceil(n / seg)) * seg) - n, np.float32)])
    # Half-overlapping segments; keep the middle half of each (as the original deframe does).
    starts = list(range(0, len(padded) - seg + 1, seg // 2)) or [0]
    outs = {}
    with torch.no_grad():
        for s in starts:
            x = torch.from_numpy(padded[s:s + seg][None].astype(np.float32)).to(device)
            for k, v in model(x).items():
                outs.setdefault(k, []).append(v[0].cpu().numpy())
    framed = {k: _deframe(v)[: int(np.ceil(n / SAMPLE_RATE * config.frames_per_second))] for k, v in outs.items()}
    if which == 'riley':
        from .adapter import apply_adapter
        framed = apply_adapter(framed, device)
    return framed


def _deframe(chunks):
    if len(chunks) == 1:
        return chunks[0]
    frames = chunks[0].shape[0] - 1  # the model emits segment_frames + 1
    q = frames // 4
    parts = [chunks[0][: 3 * q]]
    for c in chunks[1:-1]:
        parts.append(c[q: 3 * q])
    parts.append(chunks[-1][q:])
    return np.concatenate(parts, axis=0)


def notes_from_posteriors(out: dict, onset=None, offset=None, frame=None):
    """Note events from the model outputs with the original regression decoder."""
    from .postprocess import RegressionPostProcessor
    pp = RegressionPostProcessor(config.frames_per_second, classes_num=config.classes_num,
                                 onset_threshold=onset or THRESHOLDS['onset'],
                                 offset_threshold=offset or THRESHOLDS['offset'],
                                 frame_threshold=frame or THRESHOLDS['frame'], pedal_offset_threshold=0.2)
    events = pp.output_dict_to_note_events(out) if hasattr(pp, 'output_dict_to_note_events') else \
        pp.output_dict_to_midi_events(out)[0]
    return [{'time': float(e['onset_time']), 'duration': float(max(e['offset_time'] - e['onset_time'], 0.03)),
             'midi': int(e['midi_note']), 'amplitude': float(e['velocity']) / 127} for e in events]


# Reverb: tails re-trigger the onset head, so at the published 0.3 onset threshold a wet take
# comes out with 2-9x too many notes (recall stays high, precision collapses). Measured on
# GuitarSet + IDMT clips through synthetic rooms (RT60 0.8 / 2.0 / 3.5 s), note F1:
#   published 0.3:   dry .897  room .851  hall .585  wash .259
#   this rule:       dry .905  room .879  hall .801  wash .587
# Dry clips barely change between 0.3 and 0.65 (note-count ratio 1.00-1.22), wet ones balloon
# (1.6-9.4), so the ratio decides the onset threshold per file.
DRY_ONSET, WET_ONSET, WET_RATIO = 0.5, 0.65, 1.5


def decode(out: dict, window_s: float = 20.0, audio=None, sr=None):
    """Notes with the onset threshold chosen for how reverberant the audio is, decided per
    20 s stretch so a song with a dry intro and a wet (or heavy) section gets each right.
    Short files (one stretch) behave exactly as a single per-file decision.

    When ``audio`` is passed and the automatic tone guess says distorted, a
    sustain correction from ``server.riley.sustain`` also runs. Clean, crunch
    and uncertain audio, and a call with no audio, keep the reverb rule alone.
    A whole-file pile of same-pitch retriggers also collapses held repeats and
    drops octave ghosts, including when the tone guess called that pile clean.
    Returns (notes, info): info gives the share of the audio decoded as heavy
    reverb, and the per-window effect guess."""
    from .effects import classify_track, track_family
    from .sustain import (
        REPEAT_KEEP_DRY, REPEAT_STRICT, collapse_held_repeats, drop_octave_ghosts,
        collapse_pile, join_short_dips, pile_collapse_enabled,
        same_pitch_repeat_fraction, tone_is_distorted,
    )
    loose = notes_from_posteriors(out)
    strict = notes_from_posteriors(out, onset=WET_ONSET)
    dry = notes_from_posteriors(out, onset=DRY_ONSET)
    distorted = audio is not None and tone_is_distorted(audio, sr or SAMPLE_RATE)
    end = max([n['time'] + n['duration'] for n in loose] + [window_s])
    edges = np.arange(0.0, end + window_s, window_s)
    count = lambda notes, a, b: sum(1 for n in notes if a <= n['time'] < b)

    def _in(notes, a, b):
        return [n for n in notes if a <= n['time'] < b]

    notes, wet_windows, ratios, strict_windows = [], 0, [], 0
    wet_flags = []
    for a, b in zip(edges[:-1], edges[1:]):
        ratio = count(loose, a, b) / max(count(strict, a, b), 1)
        wet = ratio > WET_RATIO and count(loose, a, b) >= 8   # a near-empty stretch decides nothing
        ratios.append(ratio)
        wet_windows += wet
        wet_flags.append(wet)
        use_strict = wet
        if distorted:
            fraction = same_pitch_repeat_fraction(_in(dry, a, b), _in(strict, a, b))
            if fraction is not None and fraction >= REPEAT_STRICT:
                use_strict = True
            elif wet and fraction is not None and fraction < REPEAT_KEEP_DRY:
                use_strict = False
        strict_windows += use_strict
        notes += _in(strict if use_strict else dry, a, b)
    n_joined = 0
    if distorted:
        notes, n_joined = join_short_dips(notes, out.get('frame_output'), out.get('reg_onset_output'))
    n_collapsed = n_ghosts = 0
    duration_s = (len(audio) / float(sr or SAMPLE_RATE)) if audio is not None else 0.0
    piled = collapse_pile(dry, strict, notes, duration_s)
    if piled and audio is not None and pile_collapse_enabled():
        notes, n_collapsed = collapse_held_repeats(
            notes, out.get('frame_output'), audio, sr or SAMPLE_RATE)
        notes, n_ghosts = drop_octave_ghosts(notes, out.get('reg_onset_output'))
    total = len(edges) - 1
    whole = len(loose) / max(len(strict), 1)
    labels = classify_track(audio, sr or SAMPLE_RATE, wet_windows=wet_flags, window_s=window_s) if audio is not None else []
    n_recovered = 0
    if audio is not None and not piled:
        from .recover import recover_missed, recovery_should_run
        family = track_family(labels) if labels else None
        duration_s = len(audio) / float(sr or SAMPLE_RATE)
        if recovery_should_run(family, notes, duration_s):
            notes, n_recovered = recover_missed(notes, out, audio, sr or SAMPLE_RATE)
    info = {'reverb': 'heavy' if wet_windows > total / 2 else 'light' if not wet_windows else 'mixed',
            'wet_share': round(wet_windows / max(total, 1), 2), 'onset_ratio': round(whole, 2),
            'onset_threshold': WET_ONSET if strict_windows > total / 2 else DRY_ONSET,
            'effect': track_family(labels) if labels else None,
            'effects': labels}
    if distorted:
        info['sustain_joins'] = n_joined
    if piled:
        info['repeat_pile'] = True
        info['pile_collapses'] = n_collapsed
        info['octave_ghosts'] = n_ghosts
    if n_recovered:
        info['recovered'] = n_recovered
    return notes, info
