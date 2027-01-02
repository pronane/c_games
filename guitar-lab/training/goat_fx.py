"""Simulated amp, pedal and reverb chains for GOAT DI tracks.

GOAT amplifier renders are a random NAM profile plus a cabinet, with a room
send on about a quarter of them. They are not chorus, phaser, delay or wah.
These chains fill that gap on the DI, so a fine-tune hears clean, reverb,
overdrive, heavy distortion, delay, modulation and stacked pedals. Notes stay
the aligned MIDI. Research only: GOAT is CC BY-NC 4.0.
"""
from __future__ import annotations

import numpy as np

STYLES = (
    'clean',
    'reverb',
    'overdrive',
    'heavy',
    'delay',
    'chorus',
    'phaser',
    'wah',
    'multi',
)


def _peak_norm(y, peak):
    y = np.nan_to_num(np.asarray(y, dtype=np.float32))
    mag = float(np.abs(y).max()) if y.size else 0.0
    if mag < 1e-8:
        return y
    return (y / mag * peak).astype(np.float32)


def chain(rng: np.random.Generator, style: str):
    """One pedalboard for ``style``. Settings are drawn per clip."""
    from pedalboard import (
        Chorus, Compressor, Delay, Distortion, Gain, HighpassFilter, LowpassFilter,
        PeakFilter, Pedalboard, Phaser, Reverb,
    )

    if style not in STYLES:
        raise ValueError(f'unknown effect style {style!r}')
    boards = [HighpassFilter(cutoff_frequency_hz=float(rng.uniform(60, 140)))]
    if style == 'clean':
        boards.append(Gain(gain_db=float(rng.uniform(-2, 3))))
        if rng.random() < 0.4:
            boards.append(Compressor(threshold_db=float(rng.uniform(-22, -12)), ratio=float(rng.uniform(1.5, 3))))
    elif style == 'reverb':
        boards.append(Gain(gain_db=float(rng.uniform(-1, 3))))
        boards.append(Reverb(
            room_size=float(rng.uniform(0.25, 0.85)),
            wet_level=float(rng.uniform(0.18, 0.48)),
            dry_level=float(rng.uniform(0.55, 0.9)),
            damping=float(rng.uniform(0.2, 0.7)),
        ))
    elif style == 'overdrive':
        boards.extend([
            Gain(gain_db=float(rng.uniform(0, 6))),
            Distortion(drive_db=float(rng.uniform(10, 22))),
            PeakFilter(cutoff_frequency_hz=float(rng.uniform(500, 1200)), gain_db=float(rng.uniform(-4, 4)), q=0.9),
            LowpassFilter(cutoff_frequency_hz=float(rng.uniform(4500, 8000))),
        ])
        if rng.random() < 0.5:
            boards.append(Compressor(threshold_db=float(rng.uniform(-20, -10)), ratio=float(rng.uniform(2, 5))))
    elif style == 'heavy':
        boards.extend([
            Gain(gain_db=float(rng.uniform(2, 8))),
            Distortion(drive_db=float(rng.uniform(28, 48))),
            PeakFilter(cutoff_frequency_hz=float(rng.uniform(400, 900)), gain_db=float(rng.uniform(-10, 2)), q=1.0),
            PeakFilter(cutoff_frequency_hz=float(rng.uniform(1800, 3500)), gain_db=float(rng.uniform(0, 6)), q=1.2),
            LowpassFilter(cutoff_frequency_hz=float(rng.uniform(3800, 6500))),
            LowpassFilter(cutoff_frequency_hz=float(rng.uniform(5000, 8500))),
        ])
        if rng.random() < 0.7:
            boards.append(Compressor(threshold_db=float(rng.uniform(-24, -12)), ratio=float(rng.uniform(3, 8))))
        if rng.random() < 0.35:
            boards.append(Reverb(room_size=float(rng.uniform(0.08, 0.35)), wet_level=float(rng.uniform(0.05, 0.18)), dry_level=0.9))
    elif style == 'delay':
        boards.append(Delay(
            delay_seconds=float(rng.uniform(0.12, 0.38)),
            feedback=float(rng.uniform(0.15, 0.42)),
            mix=float(rng.uniform(0.18, 0.4)),
        ))
    elif style == 'chorus':
        boards.append(Chorus(
            rate_hz=float(rng.uniform(0.4, 1.6)),
            depth=float(rng.uniform(0.15, 0.45)),
            mix=float(rng.uniform(0.25, 0.55)),
        ))
    elif style == 'phaser':
        boards.append(Phaser(
            rate_hz=float(rng.uniform(0.3, 1.4)),
            depth=float(rng.uniform(0.3, 0.8)),
            mix=float(rng.uniform(0.3, 0.6)),
        ))
    elif style == 'wah':
        # Pedalboard has no dedicated wah; a moving-ish resonant peak stands in.
        boards.append(PeakFilter(
            cutoff_frequency_hz=float(rng.uniform(400, 1800)),
            gain_db=float(rng.uniform(8, 16)),
            q=float(rng.uniform(2.5, 6.0)),
        ))
        boards.append(LowpassFilter(cutoff_frequency_hz=float(rng.uniform(3500, 7000))))
    elif style == 'multi':
        boards.extend([
            Distortion(drive_db=float(rng.uniform(14, 36))),
            Chorus(rate_hz=float(rng.uniform(0.5, 1.4)), depth=0.3, mix=float(rng.uniform(0.15, 0.35))),
            Delay(delay_seconds=float(rng.uniform(0.14, 0.32)), feedback=float(rng.uniform(0.12, 0.35)), mix=float(rng.uniform(0.12, 0.28))),
            Reverb(room_size=float(rng.uniform(0.2, 0.6)), wet_level=float(rng.uniform(0.1, 0.3)), dry_level=0.8),
            LowpassFilter(cutoff_frequency_hz=float(rng.uniform(4200, 7500))),
        ])
    return Pedalboard(boards)


def render(y: np.ndarray, sr: int, rng: np.random.Generator, style: str) -> np.ndarray:
    """DI through one chain. Redraws a silent or non-finite result."""
    x = _peak_norm(y, 0.5)
    for _ in range(5):
        out = np.asarray(chain(rng, style)(x[None, :], sr)[0], dtype=np.float32)
        peak = float(np.abs(out).max()) if np.isfinite(out).all() else 0.0
        if peak > 1e-4:
            return _peak_norm(out, float(rng.uniform(0.3, 0.9)))
    raise RuntimeError(f'no working {style} chain for this clip')
