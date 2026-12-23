"""Tone match: suggest how to get the guitar sound on a separated stem.

The IDMT-trained effect forest in ``server.fx`` is a hint on isolated 2 s clips
and is unreliable on real songs (sustained notes often look like delay). This
module does not change transcription. It estimates gain, EQ tilt and a few
effects from physical cues, and says ``not sure`` when those cues are weak.

NAM captures are not bundled. The recommendation is a category to search for,
and only a profile whose licence allows the player's use.
"""
from __future__ import annotations

import numpy as np
from scipy import signal

GAIN_LABELS = ('clean', 'crunch', 'high-gain')
EFFECT_LABELS = ('reverb', 'delay', 'chorus', 'wah', 'fuzz')
# Guitar-band edges used for EQ tilt (Hz).
BANDS = {'bass': (80.0, 250.0), 'mid': (250.0, 2000.0), 'treble': (2000.0, 6000.0), 'presence': (4000.0, 8000.0)}
# Typical miked-guitar shares on clean GuitarSet excerpts; used only as a tilt reference.
REF_SHARE = {'bass': 0.18, 'mid': 0.48, 'treble': 0.20, 'presence': 0.08}

NOT_SURE = 'not sure'


def _mono(audio) -> np.ndarray:
    x = np.asarray(audio, dtype=np.float64)
    if x.ndim > 1:
        x = x.mean(axis=-1) if x.shape[-1] <= 8 else x.mean(axis=0)
    return np.nan_to_num(x, nan=0.0, posinf=0.0, neginf=0.0)


def _resample(x: np.ndarray, sr: int, target: int) -> tuple[np.ndarray, int]:
    if sr == target or len(x) < 8:
        return x, sr
    y = signal.resample_poly(x, target, sr)
    return y.astype(np.float64), target


def _clip_for_analysis(x: np.ndarray, sr: int, max_s: float = 24.0) -> np.ndarray:
    """Keep a loud stretch so a long stem stays cheap, without dropping the tone."""
    n = int(max_s * sr)
    if len(x) <= n:
        return x
    hop = max(1, sr // 2)
    best_i, best_e = 0, -1.0
    for i in range(0, len(x) - n + 1, hop):
        e = float(np.mean(x[i:i + n] ** 2))
        if e > best_e:
            best_e, best_i = e, i
    return x[best_i:best_i + n]


def _stft_mag(x: np.ndarray, sr: int, n_fft: int = 2048, hop: int = 512):
    freqs, _, z = signal.stft(x, fs=sr, nperseg=n_fft, noverlap=n_fft - hop, window='hann', padded=False)
    return freqs, np.abs(z) + 1e-12


def _frame_rms(x: np.ndarray, win: int, hop: int) -> np.ndarray:
    if len(x) < win:
        return np.array([np.sqrt(np.mean(x ** 2) + 1e-16)])
    n = 1 + (len(x) - win) // hop
    out = np.empty(n)
    for i in range(n):
        seg = x[i * hop:i * hop + win]
        out[i] = np.sqrt(np.mean(seg ** 2) + 1e-16)
    return out


def _clamp01(v: float) -> float:
    return float(min(1.0, max(0.0, v)))


def _verdict(confidence: float, present_at: float = 0.62, absent_at: float = 0.38) -> str:
    if confidence >= present_at:
        return 'present'
    if confidence <= absent_at:
        return 'absent'
    return NOT_SURE


def _crest_and_spread(x: np.ndarray, sr: int) -> dict:
    peak = float(np.max(np.abs(x)) + 1e-12)
    rms = float(np.sqrt(np.mean(x ** 2)) + 1e-12)
    hop = max(1, int(0.05 * sr))
    n = len(x) // hop
    if n < 4:
        spread = 0.0
    else:
        frame = np.sqrt((x[:n * hop].reshape(n, hop) ** 2).mean(axis=1))
        db = 20 * np.log10(frame[frame > np.percentile(frame, 40)] + 1e-9)
        spread = float(np.percentile(db, 90) - np.percentile(db, 10)) if len(db) else 0.0
    squash = float(np.mean(np.abs(x) > 0.65 * peak))
    return {'crest': peak / rms, 'spread_db': spread, 'squash': squash, 'rms': rms, 'peak': peak}


def _spectrum_shares(x: np.ndarray, sr: int) -> dict:
    freqs, mag = _stft_mag(x, sr)
    energy = mag.sum(axis=0)
    active = energy > np.percentile(energy, 35)
    if not np.any(active):
        active = np.ones(mag.shape[1], dtype=bool)
    spec = mag[:, active].mean(axis=1)
    total = float(spec.sum() + 1e-12)
    shares = {}
    for name, (lo, hi) in BANDS.items():
        shares[name] = float(spec[(freqs >= lo) & (freqs < hi)].sum() / total)
    # Brightness: 2–8 kHz over 80–1000 Hz, on active frames.
    lo = float(spec[(freqs >= 80) & (freqs < 1000)].sum() + 1e-12)
    hi = float(spec[(freqs >= 2000) & (freqs < 8000)].sum())
    shares['brightness'] = hi / lo
    centroid = float((freqs * spec).sum() / total)
    shares['centroid_hz'] = centroid
    return shares


def _gain_estimate(levels: dict, shares: dict) -> dict:
    """Clean / crunch / high-gain from compression and harmonic density.

    Crest is the strongest cue on GuitarSet re-amped through the in-repo pedalboard
    chains: clean takes sit well above 8, crunch around 4–6, high-gain around 2–3.
    Boundaries are deliberately wide so borderline audio comes back as not sure.
    """
    crest = levels['crest']
    squash = levels['squash']
    bright = shares['brightness']
    # Crest bands from GuitarSet re-amped with the in-repo pedalboard chains, with
    # wide gaps so borderline audio is not given a firm name.
    if crest >= 8.0:
        lean, conf = 'clean', _clamp01(0.62 + (crest - 8.0) / 12.0)
    elif crest <= 3.35 or squash > 0.04:
        lean, conf = 'high-gain', _clamp01(0.62 + (3.35 - min(crest, 3.35)) / 3.0)
    elif 4.3 <= crest <= 6.6:
        lean, conf = 'crunch', 0.64
    elif crest > 6.6:
        lean, conf = 'clean', 0.50  # between clean and crunch
    else:
        lean, conf = 'high-gain' if crest < 3.8 else 'crunch', 0.50
    if bright > 1.15 and crest < 5.0:
        lean = 'high-gain' if crest < 3.8 else lean
    scores = {
        'clean': _clamp01((crest - 5.5) / 5.0),
        'crunch': _clamp01(1.0 - abs(crest - 5.2) / 2.4),
        'high-gain': _clamp01((4.2 - crest) / 2.4),
    }
    label_out = lean if conf >= 0.60 else NOT_SURE
    if levels['rms'] < 1e-4:
        return {'label': NOT_SURE, 'lean': None, 'confidence': 0.0, 'crest': round(crest, 2),
                'spread_db': round(levels['spread_db'], 1), 'detail': 'Too quiet to judge gain.'}
    detail = {
        'clean': 'Peaks still stand above the body of the note, which is typical of a clean amp.',
        'crunch': 'The waveform is partly squashed, which is typical of light overdrive.',
        'high-gain': 'Peaks are flattened and the tone is dense, which is typical of high gain or fuzz.',
    }[lean]
    if label_out == NOT_SURE:
        detail = f'Not sure of the gain. Closest guess is {lean}. {detail}'
    return {
        'label': label_out,
        'lean': lean,
        'confidence': round(float(conf if label_out != NOT_SURE else min(conf, 0.54)), 3),
        'crest': round(float(crest), 2),
        'spread_db': round(float(levels['spread_db']), 1),
        'squash': round(float(squash), 4),
        'brightness': round(float(bright), 3),
        'detail': detail,
        'scores': {k: round(float(v), 3) for k, v in scores.items()},
    }


def _eq_estimate(shares: dict) -> dict:
    tendencies = []
    knobs = {}
    confs = []
    for band in ('bass', 'mid', 'treble'):
        ratio = shares[band] / (REF_SHARE[band] + 1e-9)
        # Convert ratio to a knob suggestion around 5.
        knob = int(np.clip(round(5 + 4 * np.log2(max(ratio, 0.25))), 1, 10))
        knobs[band] = knob
        if ratio >= 1.28:
            tendencies.append(f'more {band}')
            confs.append(_clamp01((ratio - 1.0) / 0.6))
        elif ratio <= 0.78:
            tendencies.append(f'less {band}')
            confs.append(_clamp01((1.0 - ratio) / 0.5))
        else:
            confs.append(0.35)
    pres_ratio = shares['presence'] / (REF_SHARE['presence'] + 1e-9)
    knobs['presence'] = int(np.clip(round(5 + 4 * np.log2(max(pres_ratio, 0.25))), 1, 10))
    if shares['mid'] < 0.34 and shares['bass'] > 0.16 and shares['treble'] > 0.16:
        tendencies.append('scooped mids')
    tilt = ', '.join(tendencies) if tendencies else 'fairly even'
    conf = float(np.mean(confs)) if tendencies else 0.4
    label = tilt if conf >= 0.5 and tendencies else (NOT_SURE if not tendencies else tilt)
    if not tendencies:
        label = 'fairly even'
        conf = 0.45
    return {
        'label': label,
        'tendencies': tendencies,
        'confidence': round(conf, 3),
        'shares': {k: round(float(shares[k]), 3) for k in ('bass', 'mid', 'treble', 'presence')},
        'centroid_hz': round(float(shares['centroid_hz']), 1),
        'knobs': knobs,
        'detail': f'EQ tilt: {label}. Shares bass/mid/treble '
                  f'{shares["bass"]:.2f}/{shares["mid"]:.2f}/{shares["treble"]:.2f}.',
    }


def _waveform_delay(x: np.ndarray, sr: int) -> dict:
    y, rate = _resample(x, sr, 8000)
    y = y - y.mean()
    y = np.append(y[0], y[1:] - 0.97 * y[:-1])
    n = min(len(y), rate * 10)
    y = y[:n]
    if n < rate:
        return {'peak': 0.0, 'lag_s': 0.0, 'peakiness': 0.0}
    ac = signal.correlate(y, y, mode='full', method='fft')[n - 1:]
    ac = ac / (ac[0] + 1e-12)
    lo, hi = int(0.07 * rate), min(len(ac) - 2, int(0.72 * rate))
    if hi <= lo:
        return {'peak': 0.0, 'lag_s': 0.0, 'peakiness': 0.0}
    k = lo + int(np.argmax(ac[lo:hi]))
    peak = float(ac[k])
    d1, d2 = int(0.02 * rate), int(0.045 * rate)
    shoulders = []
    if k - d2 > lo:
        shoulders.append(float(ac[k - d2:k - d1].mean()))
    if k + d2 < hi:
        shoulders.append(float(ac[k + d1:k + d2].mean()))
    shoulder = float(np.mean(shoulders)) if shoulders else 0.0
    return {'peak': peak, 'lag_s': k / rate, 'peakiness': peak - shoulder}


def _envelope_repeat(x: np.ndarray, sr: int) -> dict:
    hop = max(1, int(0.016 * sr))
    env = _frame_rms(x, win=max(32, int(0.032 * sr)), hop=hop)
    d = np.maximum(np.diff(np.log(env + 1e-8), prepend=0.0), 0.0)
    d = d - d.mean()
    if len(d) < 16:
        return {'peak': 0.0, 'lag_s': 0.0}
    ac = np.correlate(d, d, mode='full')[len(d) - 1:]
    ac = ac / (ac[0] + 1e-12)
    fps = sr / hop
    lo, hi = int(0.07 * fps), min(len(ac) - 1, int(0.72 * fps))
    if hi <= lo:
        return {'peak': 0.0, 'lag_s': 0.0}
    k = lo + int(np.argmax(ac[lo:hi]))
    return {'peak': float(ac[k]), 'lag_s': k / fps}


def _onset_samples(x: np.ndarray, sr: int) -> np.ndarray:
    hop = max(1, int(0.012 * sr))
    env = _frame_rms(x, win=max(32, int(0.024 * sr)), hop=hop)
    d = np.maximum(np.diff(env, prepend=env[0]), 0.0)
    if len(d) < 4:
        return np.array([], dtype=int)
    peaks, _ = signal.find_peaks(d, distance=max(1, int(0.08 * sr / hop)), height=np.percentile(d, 70))
    return peaks * hop


def _secondary_attacks(x: np.ndarray, sr: int, lag_s: float) -> float:
    """Share of onsets that have a quieter energy bump about lag_s later."""
    ons = _onset_samples(x, sr)
    if len(ons) < 3 or lag_s <= 0:
        return 0.0
    hop = max(1, int(0.01 * sr))
    env = _frame_rms(x, win=max(32, int(0.02 * sr)), hop=hop)
    hits = 0
    checked = 0
    lag_f = int(round(lag_s * sr / hop))
    win = max(1, int(0.03 * sr / hop))
    for o in ons[:30]:
        i = int(o / hop)
        j = i + lag_f
        if j + win >= len(env) or i + win >= len(env):
            continue
        checked += 1
        before = env[max(0, j - win):j].mean() if j > 0 else env[j]
        bump = env[j:j + win].max()
        orig = env[i:i + win].max() + 1e-12
        # A delay repeat is a new bump, quieter than the original attack.
        if bump > 1.25 * before and 0.12 * orig < bump < 0.95 * orig:
            hits += 1
    return hits / checked if checked else 0.0


def _tail_stats(x: np.ndarray, sr: int) -> dict:
    hop = max(1, int(0.023 * sr))
    env = _frame_rms(x, win=max(64, int(0.046 * sr)), hop=hop)
    if len(env) < 8:
        return {'harm': 0.0, 'flat': 0.0, 'level': 0.0, 'gap': 0.0, 'n': 0}
    peaks, _ = signal.find_peaks(env, distance=max(1, int(0.12 * sr / hop)), height=np.percentile(env, 60))
    harms, flats, levels, gaps = [], [], [], []
    for p in peaks[:24]:
        i_att = int(p * hop)
        att = x[i_att:i_att + int(0.06 * sr)]
        tail = x[i_att + int(0.26 * sr):i_att + int(0.56 * sr)]
        gap = x[i_att + int(0.10 * sr):i_att + int(0.22 * sr)]
        if len(tail) < 512 or len(att) < 128 or len(gap) < 128:
            continue
        bb = tail - tail.mean()
        ac = signal.correlate(bb, bb, mode='full', method='fft')[len(bb) - 1:]
        ac = ac / (ac[0] + 1e-12)
        lo, hi = int(sr / 900), min(len(ac) - 1, int(sr / 70))
        harms.append(float(np.max(ac[lo:hi])) if hi > lo else 0.0)
        spec = np.abs(np.fft.rfft(tail * np.hanning(len(tail)))) + 1e-12
        flats.append(float(np.exp(np.mean(np.log(spec))) / np.mean(spec)))
        levels.append(float(np.sqrt(np.mean(tail ** 2)) / (np.sqrt(np.mean(att ** 2)) + 1e-12)))
        gaps.append(float(np.sqrt(np.mean(gap ** 2)) / (np.sqrt(np.mean(att ** 2)) + 1e-12)))
    if not harms:
        return {'harm': 0.0, 'flat': 0.0, 'level': 0.0, 'gap': 0.0, 'n': 0}
    return {
        'harm': float(np.median(harms)),
        'flat': float(np.median(flats)),
        'level': float(np.median(levels)),
        'gap': float(np.median(gaps)),
        'n': len(harms),
    }


def _envelope_peak_motion(x: np.ndarray, sr: int) -> dict:
    """Wah cue: how far the mid envelope peak moves *inside* a held note.

    Across a whole solo the peak already jumps when the player changes note, so
    the range is measured only between onsets.
    """
    freqs, mag = _stft_mag(x, sr, n_fft=2048, hop=512)
    logm = np.log(mag)
    kernel = np.hanning(21)
    kernel = kernel / kernel.sum()
    band = (freqs >= 400) & (freqs <= 2000)
    hop = 512
    ons = _onset_samples(x, sr)
    ranges = []
    ends = list(ons[1:]) + [len(x)]
    for a, b in zip(ons, ends):
        if b - a < int(0.28 * sr):
            continue
        fa, fb = int(a / hop) + 1, min(mag.shape[1] - 1, int(b / hop) - 1)
        peaks = []
        for i in range(max(0, fa), max(0, fb)):
            env = np.convolve(logm[:, i], kernel, mode='same')
            peaks.append(float(freqs[band][np.argmax(env[band])]))
        if len(peaks) >= 6:
            sm = signal.medfilt(np.asarray(peaks), 5)
            ranges.append(float(np.percentile(sm, 90) - np.percentile(sm, 10)))
    if not ranges:
        return {'range_hz': 0.0, 'period': 0.0, 'notes': 0}
    return {'range_hz': float(np.median(ranges)), 'period': 0.0, 'notes': len(ranges)}


def _modulation_score(x: np.ndarray, sr: int) -> dict:
    """Chorus / flanger: moving comb notches, measured as notch-frequency travel."""
    freqs, mag = _stft_mag(x, sr, n_fft=4096, hop=512)
    band = np.where((freqs >= 500) & (freqs <= 2500))[0]
    if len(band) < 8:
        return {'travel_hz': 0.0, 'std_hz': 0.0}
    energy = mag.sum(axis=0)
    floor = np.percentile(energy, 50)
    notches = []
    for i in range(mag.shape[1]):
        if energy[i] < floor:
            continue
        col = mag[band, i]
        loc = col / (signal.medfilt(col, 9) + 1e-12)
        notches.append(float(freqs[band][int(np.argmin(loc))]))
    if len(notches) < 10:
        return {'travel_hz': 0.0, 'std_hz': 0.0}
    notches = np.asarray(notches)
    return {'travel_hz': float(np.median(np.abs(np.diff(notches)))), 'std_hz': float(np.std(notches))}


def _odd_even(x: np.ndarray, sr: int) -> float:
    freqs, mag = _stft_mag(x, sr)
    mean_mag = mag.mean(axis=1)
    fund = int(np.argmax(mean_mag[1:200]) + 1)
    odd = even = 0.0
    for h in range(1, 9):
        b = fund * h
        if b >= len(mean_mag):
            break
        e = float(mean_mag[max(0, b - 1):b + 2].sum())
        if h % 2:
            odd += e
        else:
            even += e
    return float(odd / (even + 1e-12))


def _effect_estimates(x: np.ndarray, sr: int, levels: dict, shares: dict) -> dict:
    delay_w = _waveform_delay(x, sr)
    delay_e = _envelope_repeat(x, sr)
    tails = _tail_stats(x, sr)
    wah_m = _envelope_peak_motion(x, sr)
    mod = _modulation_score(x, sr)
    odd_even = _odd_even(x, sr)

    # --- delay ---
    lag = delay_w['lag_s']
    repeats = _secondary_attacks(x, sr, lag)
    env_near = delay_e['peak'] if abs(delay_e['lag_s'] - lag) < 0.04 else 0.0
    sustain_like = tails['harm'] > 0.93 and tails['flat'] < 0.04 and repeats < 0.18 and env_near < 0.05
    delay_raw = _clamp01((delay_w['peak'] - 0.22) / 0.32)
    repeat_ok = repeats >= 0.18 or env_near >= 0.12
    if delay_w['peak'] >= 0.45 and repeat_ok:
        delay_raw = max(delay_raw, 0.7)
    elif delay_w['peak'] >= 0.40 and not repeat_ok:
        # Waveform correlation alone also fires on some miked-amp takes with no delay.
        delay_raw = min(max(delay_raw, 0.40), 0.55)
    if sustain_like:
        delay_raw *= 0.25
    if delay_w['peak'] < 0.28:
        delay_raw = min(delay_raw, 0.3)
    delay_conf = delay_raw
    delay = {
        'name': 'delay',
        'status': _verdict(delay_conf),
        'confidence': round(delay_conf, 3),
        'lag_s': round(float(lag), 3) if delay_conf >= 0.38 else None,
        'detail': (
            f'Repeats about {lag * 1000:.0f} ms later.' if delay_conf >= 0.62
            else 'Not sure there is a delay; a ringing note can look similar.' if delay_conf >= 0.38
            else 'No clear delayed copy of the attacks.'
        ),
    }

    # --- reverb ---
    # Diffuse tails: energy hanging in the gaps, lower harmonicity, higher flatness.
    # Drive and fuzz also fill the gaps, so a low crest weakens a reverb claim.
    rev = 0.0
    rev += 0.40 * _clamp01((tails['gap'] - 0.62) / 0.16)
    rev += 0.30 * _clamp01((tails['level'] - 0.55) / 0.22)
    rev += 0.15 * _clamp01((0.80 - tails['harm']) / 0.25)
    rev += 0.15 * _clamp01((tails['flat'] - 0.22) / 0.12)
    if tails['harm'] > 0.95 and tails['flat'] < 0.03:
        rev *= 0.35  # ringing harmonic sustain, not a room
    if levels['crest'] < 5.2:
        rev *= 0.55  # compressed drive looks wet even when it is dry
    if delay_conf >= 0.62:
        rev *= 0.75  # delay repeats can inflate gap energy
    # Clean GuitarSet already has some room. Added reverb often only reaches "not sure".
    if levels['crest'] >= 7.0 and tails['gap'] >= 0.64 and tails['level'] >= 0.45:
        rev = max(rev, 0.40)
    if levels['crest'] >= 7.0 and tails['gap'] >= 0.71 and tails['level'] >= 0.68:
        rev = max(rev, 0.64)
    rev = _clamp01(rev)
    reverb = {
        'name': 'reverb',
        'status': _verdict(rev, present_at=0.60, absent_at=0.36),
        'confidence': round(rev, 3),
        'detail': (
            'Notes hang in a diffuse tail after the attack.' if rev >= 0.60
            else 'Not sure about reverb; sustain, drive and room tails overlap.' if rev >= 0.36
            else 'Tails drop like a dry or nearly dry guitar.'
        ),
    }

    # --- chorus / modulation ---
    # Conservative: GuitarSet + synthetic chorus barely moved the notch travel, so
    # this stays "not sure" unless the travel is clearly above the dry baseline.
    cho = _clamp01((mod['travel_hz'] - 640.0) / 160.0) * 0.55 + _clamp01((mod['std_hz'] - 610.0) / 80.0) * 0.45
    cho = _clamp01(cho)
    # Dry GuitarSet already sits near this travel, so chorus is rarely a firm yes.
    if cho < 0.72:
        cho = min(cho, 0.48)
    chorus = {
        'name': 'chorus',
        'status': _verdict(cho, present_at=0.70, absent_at=0.34),
        'confidence': round(cho, 3),
        'detail': (
            'Comb filtering moves over time, which chorus, flanger or phaser can do.' if cho >= 0.70
            else 'Not sure about chorus or other modulation.' if cho >= 0.34
            else 'No clear chorus or modulation.'
        ),
    }

    # --- wah ---
    # Bends and vibrato also move the peak, so a firm wah needs a wide within-note sweep.
    wah = _clamp01((wah_m['range_hz'] - 380.0) / 360.0)
    if wah_m.get('notes', 0) < 3:
        wah = min(wah, 0.45)
    if wah_m['range_hz'] < 400:
        wah = min(wah, 0.34)
    elif wah_m['range_hz'] < 700:
        wah = min(max(wah, 0.40), 0.55)  # not sure
    wah = _clamp01(wah)
    wah_out = {
        'name': 'wah',
        'status': _verdict(wah, present_at=0.64, absent_at=0.36),
        'confidence': round(wah, 3),
        'detail': (
            'The midrange peak sweeps over a wide range, like a wah.' if wah >= 0.64
            else 'Not sure about wah; changing notes also move the spectrum.' if wah >= 0.36
            else 'No wide wah-like sweep.'
        ),
    }

    # --- fuzz / distortion ---
    drive = _clamp01((8.5 - levels['crest']) / 6.5)
    fuzz_s = drive
    if levels['squash'] > 0.015:
        fuzz_s = max(fuzz_s, 0.7)
    if odd_even > 2.4 and levels['crest'] < 5:
        fuzz_s = max(fuzz_s, 0.66)
    if shares['brightness'] > 1.0 and levels['crest'] < 4.5:
        fuzz_s = max(fuzz_s, 0.72)
    fuzz_s = _clamp01(fuzz_s)
    fuzz = {
        'name': 'fuzz',
        'status': _verdict(fuzz_s, present_at=0.62, absent_at=0.36),
        'confidence': round(fuzz_s, 3),
        'detail': (
            'The wave is clipped or densely harmonic, like distortion or fuzz.' if fuzz_s >= 0.62
            else 'Not sure about distortion or fuzz.' if fuzz_s >= 0.36
            else 'No clear distortion or fuzz.'
        ),
    }

    return {e['name']: e for e in (reverb, delay, chorus, wah_out, fuzz)}


def _amp_settings(gain: dict, eq: dict, effects: dict) -> dict:
    lean = gain.get('lean') or 'clean'
    gain_knob = {'clean': 3, 'crunch': 6, 'high-gain': 8}.get(lean, 5)
    if gain['label'] == NOT_SURE:
        gain_knob = {'clean': 3, 'crunch': 5, 'high-gain': 7}.get(lean, 5)
    reverb_knob = 2
    if effects['reverb']['status'] == 'present':
        reverb_knob = 5 if effects['reverb']['confidence'] < 0.75 else 6
    elif effects['reverb']['status'] == NOT_SURE:
        reverb_knob = 3
    delay_knob = 0
    if effects['delay']['status'] == 'present':
        delay_knob = 4 if effects['delay']['confidence'] < 0.75 else 5
    elif effects['delay']['status'] == NOT_SURE:
        delay_knob = 1
    knobs = {
        'gain': gain_knob,
        'bass': eq['knobs']['bass'],
        'mid': eq['knobs']['mid'],
        'treble': eq['knobs']['treble'],
        'presence': eq['knobs']['presence'],
        'reverb': reverb_knob,
        'delay': delay_knob,
    }
    return {
        'knobs': knobs,
        'scale': '0-10 generic amp, a starting point to check by ear',
        'notes': [
            'These are starting positions on a generic amp, not a match to a named model.',
            'Set gain first, then EQ, then add reverb or delay if those effects were heard.',
        ],
    }


def _nam_suggestion(gain: dict, effects: dict) -> dict:
    lean = gain.get('lean') or 'clean'
    if effects['fuzz']['status'] == 'present' and lean != 'clean':
        category = 'high-gain or fuzz amp+cab'
        search = 'high-gain / modern metal amp capture, or a fuzz pedal capture into a closed-back cab'
    elif lean == 'high-gain':
        category = 'high-gain amp+cab'
        search = 'high-gain amp capture (Mesa, 5150, or similar) with a closed-back cab'
    elif lean == 'crunch':
        category = 'crunch / British amp+cab'
        search = 'crunch or plexi-style amp capture with a 2x12 or 4x12 cab'
    else:
        category = 'clean / edge-of-breakup amp+cab'
        search = 'clean amp capture (blackface, AC-style, or similar) with a cab IR'
    unsure = gain['label'] == NOT_SURE
    return {
        'category': category,
        'search': search,
        'uncertain': unsure,
        'licence_note': (
            'Look only for captures whose licence allows your use (for example CC BY or CC0). '
            'This app does not download or bundle NAM files.'
        ),
        'detail': (
            f'Not sure of the gain, so treat this as a guess: look for a {category} profile. {search}.'
            if unsure else
            f'Look for a {category} profile. {search}.'
        ),
    }


def analyze_tone(audio, sr: int) -> dict:
    """Estimate gain, EQ tilt, effects, amp knobs and a NAM category from guitar audio."""
    x = _mono(audio)
    sr = int(sr)
    if sr < 8000 or len(x) < int(0.4 * sr) or float(np.sqrt(np.mean(x ** 2))) < 1e-4:
        empty_fx = {name: {'name': name, 'status': NOT_SURE, 'confidence': 0.0,
                           'detail': 'Too short or quiet to judge.'} for name in EFFECT_LABELS}
        return {
            'gain': {'label': NOT_SURE, 'lean': None, 'confidence': 0.0, 'detail': 'Too short or quiet to judge.'},
            'eq': {'label': NOT_SURE, 'tendencies': [], 'confidence': 0.0, 'detail': 'Too short or quiet to judge.',
                   'knobs': {'bass': 5, 'mid': 5, 'treble': 5, 'presence': 5}},
            'effects': empty_fx,
            'settings': {'knobs': {'gain': 5, 'bass': 5, 'mid': 5, 'treble': 5, 'presence': 5, 'reverb': 2, 'delay': 0},
                         'scale': '0-10 generic amp, a starting point to check by ear',
                         'notes': ['Too short or quiet to suggest settings.']},
            'nam': {'category': None, 'uncertain': True,
                    'licence_note': 'Look only for captures whose licence allows your use. This app does not download NAM files.',
                    'detail': 'Not enough audio to recommend a profile category.'},
            'note': 'Tone match needs a clearer guitar stem.',
        }
    x = _clip_for_analysis(x, sr)
    work, work_sr = _resample(x, sr, 22050)
    levels = _crest_and_spread(work, work_sr)
    shares = _spectrum_shares(work, work_sr)
    gain = _gain_estimate(levels, shares)
    eq = _eq_estimate(shares)
    effects = _effect_estimates(work, work_sr, levels, shares)
    settings = _amp_settings(gain, eq, effects)
    nam = _nam_suggestion(gain, effects)
    return {
        'gain': gain,
        'eq': eq,
        'effects': effects,
        'settings': settings,
        'nam': nam,
        'note': (
            'These are estimates from the separated guitar, with not-sure when the evidence is weak. '
            'The older effect classifier is not used as a firm label here, because it confuses '
            'sustained notes with effects on real audio.'
        ),
    }


def _knob_delta(song_v: int, take_v: int, name: str, invert_words=False) -> str | None:
    d = int(song_v) - int(take_v)
    if abs(d) < 2:
        return None
    if d > 0:
        return f'more {name}'
    return f'less {name}'


def compare_tones(song: dict, take: dict) -> dict:
    """Say which generic amp knobs to move so the take sits closer to the song."""
    advice = []
    sg, tg = song.get('gain') or {}, take.get('gain') or {}
    song_lean, take_lean = sg.get('lean'), tg.get('lean')
    order = {'clean': 0, 'crunch': 1, 'high-gain': 2}
    if song_lean in order and take_lean in order and sg.get('label') != NOT_SURE and tg.get('label') != NOT_SURE:
        if order[take_lean] > order[song_lean]:
            advice.append('less gain')
        elif order[take_lean] < order[song_lean]:
            advice.append('more gain')
    elif song_lean in order and take_lean in order and order[take_lean] != order[song_lean]:
        advice.append('gain is not sure on one side; check it by ear')

    sk = (song.get('settings') or {}).get('knobs') or {}
    tk = (take.get('settings') or {}).get('knobs') or {}
    for key, word in (('bass', 'bass'), ('mid', 'mids'), ('treble', 'treble'), ('presence', 'presence'),
                      ('reverb', 'reverb'), ('delay', 'delay')):
        if key in sk and key in tk:
            move = _knob_delta(sk[key], tk[key], word)
            if move:
                advice.append(move)

    se, te = song.get('effects') or {}, take.get('effects') or {}
    for name, word in (('chorus', 'chorus'), ('wah', 'wah'), ('fuzz', 'gain')):
        ss, ts = (se.get(name) or {}).get('status'), (te.get(name) or {}).get('status')
        if ss == 'present' and ts == 'absent':
            advice.append(f'add {word}' if name != 'fuzz' else 'more gain')
        elif ss == 'absent' and ts == 'present':
            advice.append(f'less {word}' if name != 'fuzz' else 'less gain')

    # Deduplicate while keeping order.
    seen, ordered = set(), []
    for a in advice:
        if a not in seen:
            seen.add(a)
            ordered.append(a)
    if not ordered:
        summary = 'The takes are close on the cues we can measure; check by ear.'
    else:
        summary = 'Try: ' + ', '.join(ordered) + '.'
    return {
        'advice': ordered,
        'summary': summary,
        'song': song,
        'take': take,
        'note': 'Knob moves compare the two estimates. If either side is not sure, trust your ears.',
    }
