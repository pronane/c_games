"""Tell two guitar parts apart from the sound, not only from stereo pan.

Pan still splits a hard-left / hard-right pair: that cue is kept when it is
really there. Digitised uploads (mono, AAC, MP3, a 6 kHz ceiling, hiss) often
lose it. Then each onset is described by cues that survive that path:

- timbre and the per-window effect guess (clean / reverb / overdrive / heavy)
- register
- rhythm versus lead, from chord versus single-note texture and note density
- continuity, by tracking two voices with Viterbi

The two streams are rebuilt with a soft mask. A single guitar is left as one
part: the split runs only when the two voices stay distinct.
"""
from __future__ import annotations

import os

import numpy as np

from .song_analysis import mono, pan_parts, tone_estimate

# Off by default. Condition means beat or tied the pan split, but a single
# guitar can still be split, so the pan split stays the default.
# FRETWORK_SOUND_GUITAR_SPLIT=1 turns the sound split on.
ENV_FLAG = 'FRETWORK_SOUND_GUITAR_SPLIT'


def sound_split_enabled() -> bool:
    return os.environ.get(ENV_FLAG, '0') == '1'


def split_guitar_parts(stem, sr, method='auto'):
    """Return ``[(name, audio, share), ...]`` like ``pan_parts``.

    ``method`` is ``pan``, ``sound``, or ``auto``. Auto uses pan when left and
    right are both present, otherwise the sound split when it is enabled.
    ``sound`` always tries the sound split when pan does not separate the parts.
    """
    stem = np.asarray(stem, dtype=np.float32)
    force = method == 'sound'
    if method == 'auto':
        method = 'sound' if sound_split_enabled() else 'pan'
    panned = pan_parts(stem, sr)
    if method == 'pan':
        return panned
    if _pan_separates(panned):
        return panned
    sounded = sound_parts(stem, sr, force=force)
    if sounded is not None:
        return sounded
    return panned


def pan_parts_only(stem, sr):
    return pan_parts(stem, sr)


def _pan_separates(parts) -> bool:
    names = {p[0] for p in parts}
    return 'left' in names and 'right' in names


def _as_stereo(y):
    y = np.asarray(y, dtype=np.float32)
    if y.ndim == 1:
        return np.stack([y, y], axis=1)
    if y.shape[1] == 1:
        return np.repeat(y, 2, axis=1)
    return y


def _effect_vector(family: str):
    order = ('clean', 'reverb', 'overdrive', 'heavy')
    vec = np.zeros(len(order), dtype=np.float64)
    if family in order:
        vec[order.index(family)] = 1.0
    else:
        vec[0] = 0.5
    return vec


def _window_effect(y, sr, time, cache):
    """Per-window effect guess, reused from the Riley decoder when it is present."""
    key = int(time // 2.0)
    if key in cache:
        return cache[key]
    start = max(0.0, time - 0.4)
    end = time + 1.2
    piece = y[int(start * sr):int(end * sr)]
    family = 'clean'
    try:
        from .riley.effects import classify_window
        family = classify_window(piece, sr).get('family') or 'clean'
    except Exception:
        guess = tone_estimate(piece, sr) if len(piece) > sr // 4 else {'tone': 'uncertain'}
        tone = guess.get('tone')
        family = {'distorted': 'heavy', 'crunch': 'overdrive', 'clean': 'clean'}.get(tone, 'clean')
    cache[key] = family
    return family


def _kmeans2(X, iters=40, seed=0):
    X = np.asarray(X, dtype=np.float64)
    if len(X) < 2:
        return np.zeros(len(X), dtype=int), X[:1], X[:1]
    rng = np.random.default_rng(seed)
    # Farthest-point seeds on the standardised rows.
    i0 = 0
    d = np.linalg.norm(X - X[i0], axis=1)
    i1 = int(np.argmax(d))
    centres = np.stack([X[i0], X[i1]])
    labels = np.zeros(len(X), dtype=int)
    for _ in range(iters):
        d0 = np.linalg.norm(X - centres[0], axis=1)
        d1 = np.linalg.norm(X - centres[1], axis=1)
        labels = (d1 < d0).astype(int)
        if labels.min() == labels.max():
            # Degenerate: split on the leading coordinate.
            labels = (X[:, 0] > np.median(X[:, 0])).astype(int)
        for k in (0, 1):
            if np.any(labels == k):
                centres[k] = X[labels == k].mean(axis=0)
            else:
                centres[k] = X[int(rng.integers(0, len(X)))]
    return labels, centres[0], centres[1]


def _nmf(V, rank, iters=60, seed=0):
    rng = np.random.default_rng(seed)
    V = np.maximum(np.asarray(V, dtype=np.float64), 1e-9)
    W = rng.random((V.shape[0], rank)) + 0.1
    H = rng.random((rank, V.shape[1])) + 0.1
    for _ in range(iters):
        H *= (W.T @ V) / (W.T @ W @ H + 1e-9)
        W *= (V @ H.T) / (W @ H @ H.T + 1e-9)
    return W, H


def _viterbi_labels(cost, stay=1.4):
    """Two-state Viterbi. ``cost`` is (frames, 2) emission cost."""
    n = len(cost)
    dp = np.zeros((n, 2), dtype=np.float64)
    bp = np.zeros((n, 2), dtype=int)
    dp[0] = cost[0]
    for t in range(1, n):
        for k in (0, 1):
            stay_c = dp[t - 1, k]
            switch_c = dp[t - 1, 1 - k] + stay
            if stay_c <= switch_c:
                dp[t, k] = stay_c + cost[t, k]
                bp[t, k] = k
            else:
                dp[t, k] = switch_c + cost[t, k]
                bp[t, k] = 1 - k
    path = np.zeros(n, dtype=int)
    path[-1] = int(np.argmin(dp[-1]))
    for t in range(n - 2, -1, -1):
        path[t] = bp[t + 1, path[t + 1]]
    return path


def onset_features(y, sr):
    """Onset times and a feature row per onset."""
    import librosa

    y = np.asarray(y, dtype=np.float32)
    hop = 256
    if len(y) < sr // 2:
        return np.zeros(0), np.zeros((0, 8))
    oenv = librosa.onset.onset_strength(y=y, sr=sr, hop_length=hop)
    frames = librosa.onset.onset_detect(onset_envelope=oenv, sr=sr, hop_length=hop, units='frames')
    if len(frames) == 0:
        return np.zeros(0), np.zeros((0, 8))
    C = np.abs(librosa.cqt(y, sr=sr, hop_length=hop, n_bins=72, bins_per_octave=12,
                           fmin=librosa.note_to_hz('C2')))
    S = np.abs(librosa.stft(y, n_fft=2048, hop_length=hop))
    freqs = librosa.fft_frequencies(sr=sr, n_fft=2048)
    cache = {}
    times, rows = [], []
    n_frames = min(C.shape[1], S.shape[1])
    for i, frame in enumerate(frames):
        f = int(frame)
        if f >= n_frames:
            continue
        f2 = min(n_frames, f + 4)
        spec = C[:, f:f2].mean(axis=1)
        weight = spec ** 2
        register = float((np.arange(len(spec)) * weight).sum() / (weight.sum() + 1e-9))
        mag = S[:, min(f + 1, S.shape[1] - 1)]
        lo = float(mag[(freqs >= 80) & (freqs < 1500)].sum())
        hi = float(mag[freqs >= 1500].sum())
        bright = hi / (lo + 1e-9)
        flat = float(np.exp(np.mean(np.log(mag + 1e-9))) / (np.mean(mag) + 1e-9))
        # Chord versus single note. Harmonics of one pitch do not count as extra notes.
        peaks = _pitch_peaks(spec)
        t = float(frame * hop / sr)
        # Density: onsets in a one-second window around this one.
        nearby = sum(1 for g in frames if abs(int(g) - f) * hop / sr <= 0.5)
        family = _window_effect(y, sr, t, cache)
        effect = _effect_vector(family)
        # Lead versus rhythm: sparse single notes lean lead; chords lean rhythm.
        chordal = 1.0 if peaks >= 3 else 0.0
        rows.append([
            register / 72.0,
            np.log1p(bright),
            flat,
            chordal,
            peaks / 6.0,
            nearby / 8.0,
            *effect.tolist(),
        ])
        times.append(t)
    return np.asarray(times, dtype=np.float64), np.asarray(rows, dtype=np.float64)


def _pitch_peaks(spec):
    """Count CQT peaks that are not harmonics of a stronger lower peak."""
    spec = np.asarray(spec, dtype=np.float64)
    if spec.max() <= 0:
        return 1
    cand = []
    for i in range(1, len(spec) - 1):
        if spec[i] >= spec[i - 1] and spec[i] >= spec[i + 1] and spec[i] > 0.35 * spec.max():
            cand.append(i)
    kept = []
    for i in cand:
        harmonic = False
        for j in kept:
            ratio = (i - j)  # bins are semitones
            if ratio in (12, 19, 24, 28, 31, 36):
                harmonic = True
                break
        if not harmonic:
            kept.append(i)
    return max(1, len(kept))


def _standardise(X):
    X = np.asarray(X, dtype=np.float64)
    mu = X.mean(axis=0)
    sd = X.std(axis=0)
    # Constant cues (one effect family for the whole clip) must not move the distance.
    sd = np.where(sd < 1e-4, 1.0, sd)
    Z = (X - mu) / sd
    return np.clip(Z, -4.0, 4.0)


def _cluster_features(features):
    """Register, brightness, flatness, density and effect. Drop unused columns."""
    features = np.asarray(features, dtype=np.float64)
    cols = [0, 1, 2, 3, 5]
    if features.shape[1] > 6:
        cols.extend(range(6, min(features.shape[1], 10)))
    if features.shape[1] > 10:
        cols.append(10)  # pan, when the note row carries it
    return features[:, cols]


def voices_differ(features, labels) -> bool:
    """True when the two onset groups differ in register, timbre, effect or role."""
    features = np.asarray(features, dtype=np.float64)
    labels = np.asarray(labels)
    if min(np.sum(labels == 0), np.sum(labels == 1)) < 3:
        return False
    a, b = features[labels == 0], features[labels == 1]
    d_reg = abs(float(np.median(a[:, 0]) - np.median(b[:, 0])))
    d_bri = abs(float(np.median(a[:, 1]) - np.median(b[:, 1])))
    d_role = abs(float(np.median(a[:, 3]) - np.median(b[:, 3]))) if features.shape[1] > 3 else 0.0
    d_eff = 0.0
    if features.shape[1] > 6:
        end = 10 if features.shape[1] >= 10 else features.shape[1]
        d_eff = float(np.linalg.norm(np.median(a[:, 6:end], axis=0) - np.median(b[:, 6:end], axis=0)))
    d_pan = 0.0
    if features.shape[1] > 10:
        d_pan = abs(float(np.median(a[:, 10]) - np.median(b[:, 10])))
    return d_reg >= 0.07 or d_bri >= 0.16 or d_role >= 0.34 or d_eff >= 0.45 or d_pan >= 0.25


def track_two_voices(times, features):
    """Cluster onsets, then keep each voice continuous with Viterbi.

    Simultaneous notes may still take opposite labels: the stay cost is finite,
    so a clearly different onset can switch voice.
    """
    if len(features) < 6:
        return None
    Z = _standardise(_cluster_features(features))
    labels, c0, c1 = _kmeans2(Z)
    share = min(np.mean(labels == 0), np.mean(labels == 1))
    gap = float(np.linalg.norm(c0 - c1))
    if share < 0.12 or gap < 1.2 or not voices_differ(features, labels):
        return None
    # Emission cost is distance to each voice. Continuity prefers staying,
    # unless the other voice is a clearly better match.
    cost = np.stack([
        np.linalg.norm(Z - c0, axis=1),
        np.linalg.norm(Z - c1, axis=1),
    ], axis=1)
    path = _viterbi_labels(cost, stay=0.85)
    # Recompute gap after tracking.
    if min(np.mean(path == 0), np.mean(path == 1)) < 0.10 or not voices_differ(features, path):
        return None
    return path


def _nmf_streams(y, sr, rank=8):
    import librosa

    hop = 512
    D = librosa.stft(y, n_fft=2048, hop_length=hop)
    mag = np.abs(D) + 1e-9
    W, H = _nmf(mag, rank)
    freqs = librosa.fft_frequencies(sr=sr, n_fft=2048)
    feats = []
    for i in range(rank):
        w = W[:, i]
        wn = w / (w.sum() + 1e-9)
        bright = float(wn[freqs >= 1500].sum() / (wn[(freqs >= 80) & (freqs < 1500)].sum() + 1e-9))
        centroid = float((freqs * wn).sum())
        flat = float(np.exp(np.mean(np.log(wn + 1e-12))) / (np.mean(wn) + 1e-12))
        feats.append(np.concatenate([wn[::8], [bright, np.log1p(centroid) / 10.0, flat]]))
    feats = _standardise(np.asarray(feats))
    labels, _, _ = _kmeans2(feats)
    if labels.min() == labels.max():
        return None
    mags = [np.zeros_like(mag), np.zeros_like(mag)]
    for i, lab in enumerate(labels):
        mags[int(lab)] += np.outer(W[:, i], H[i])
    total = mags[0] + mags[1] + 1e-9
    streams = []
    for i in (0, 1):
        mask = mags[i] / total
        streams.append(librosa.istft(D * mask, hop_length=hop, length=len(y)).astype(np.float32))
    return streams


def _onset_streams(y, sr, times, labels):
    import librosa

    hop = 512
    D = librosa.stft(y, n_fft=2048, hop_length=hop)
    n = D.shape[1]
    frame_lab = np.zeros(n, dtype=int)
    if len(times) == 0:
        return None
    onset_frames = np.clip(np.round(times * sr / hop).astype(int), 0, n - 1)
    # Hold each onset label until the next onset, then Viterbi-smooth.
    cursor = 0
    raw = np.zeros(n, dtype=int)
    for f in range(n):
        while cursor + 1 < len(onset_frames) and onset_frames[cursor + 1] <= f:
            cursor += 1
        raw[f] = int(labels[cursor])
    cost = np.stack([(raw != 0).astype(float), (raw != 1).astype(float)], axis=1)
    frame_lab = _viterbi_labels(cost, stay=1.8)
    masks = []
    for k in (0, 1):
        m = (frame_lab == k).astype(np.float64)
        kernel = np.ones(7) / 7.0
        m = np.convolve(m, kernel, mode='same')
        masks.append(m)
    total = masks[0] + masks[1] + 1e-9
    streams = []
    for k in (0, 1):
        streams.append(librosa.istft(D * (masks[k] / total), hop_length=hop, length=len(y)).astype(np.float32))
    return streams


def _energy(y):
    return float(np.mean(np.asarray(y, dtype=np.float64) ** 2))


def _distinct(a, b, sr) -> bool:
    """False when the two streams are the same guitar split in half."""
    from .song_analysis import chroma_similarity
    if _energy(a) < 1e-6 or _energy(b) < 1e-6:
        return False
    rms_a = float(np.sqrt(_energy(a)))
    rms_b = float(np.sqrt(_energy(b)))
    share = min(rms_a, rms_b) / (rms_a + rms_b + 1e-12)
    if share < 0.12:
        return False
    sim = chroma_similarity(_as_stereo(a), _as_stereo(b), sr)
    # Two different parts can still share harmony. Only reject near-copies.
    return sim < 0.97


def _tone_stats(y, sr):
    y = np.asarray(y, dtype=np.float32)
    if len(y) < 32 or float(np.max(np.abs(y))) < 1e-5:
        return 0.0, 0.0
    spec = np.abs(np.fft.rfft(y[: min(len(y), sr * 4)]))
    freqs = np.fft.rfftfreq(min(len(y), sr * 4), 1.0 / sr)
    lo = float(spec[(freqs >= 80) & (freqs < 1500)].sum())
    hi = float(spec[freqs >= 1500].sum())
    bright = hi / (lo + 1e-9)
    centroid = float((freqs * spec).sum() / (spec.sum() + 1e-9))
    return bright, centroid


def _streams_differ_in_tone(a, b, sr) -> bool:
    ba, ca = _tone_stats(a, sr)
    bb, cb = _tone_stats(b, sr)
    return abs(np.log1p(ba) - np.log1p(bb)) >= 0.16 or abs(ca - cb) >= 250


def _likely_two_guitars(times, feats, labels) -> bool:
    """Conservative check used by the app. Evaluation can force the split."""
    if labels is None or len(feats) < 8:
        return False
    share = min(float(np.mean(labels == 0)), float(np.mean(labels == 1)))
    if share < 0.18:
        return False
    a, b = feats[labels == 0], feats[labels == 1]
    d_reg = abs(float(np.median(a[:, 0]) - np.median(b[:, 0])))
    # Brightness alone splits one guitar's attacks from its ringing notes.
    # Two guitars have to sit in different registers before the app names two parts.
    return d_reg >= 0.10


def sound_parts(stem, sr, force=False):
    """Split a mixed guitar stem into two sound-based parts, or None."""
    y = mono(stem).astype(np.float32)
    if len(y) < sr:
        return None
    times, feats = onset_features(y, sr)
    labels = track_two_voices(times, feats) if len(feats) else None
    if not force and not _likely_two_guitars(times, feats, labels):
        return None
    candidates = []
    if labels is not None:
        streams = _onset_streams(y, sr, times, labels)
        if streams is not None:
            candidates.append(streams)
    nmf = _nmf_streams(y, sr)
    if nmf is not None:
        candidates.append(nmf)
    if force and not candidates:
        return None
    best = None
    best_score = -1.0
    for streams in candidates:
        a, b = streams
        if not _distinct(a, b, sr):
            continue
        # Prefer the split whose streams are less alike and more balanced.
        from .song_analysis import chroma_similarity
        sim = chroma_similarity(_as_stereo(a), _as_stereo(b), sr)
        balance = min(_energy(a), _energy(b)) / (_energy(a) + _energy(b) + 1e-12)
        score = (1.0 - sim) + 0.5 * balance
        if score > best_score:
            best_score = score
            best = streams
    if best is None:
        return None
    stereo = _as_stereo(stem)
    out = []
    total = _energy(best[0]) + _energy(best[1]) + 1e-12
    import librosa
    hop = 512
    mono_stft = librosa.stft(y, n_fft=2048, hop_length=hop)
    mag = np.abs(mono_stft) + 1e-9
    masks = []
    for stream in best:
        sm = np.abs(librosa.stft(stream, n_fft=2048, hop_length=hop))
        n = min(mag.shape[1], sm.shape[1])
        mask = np.zeros_like(mag)
        mask[:, :n] = sm[:, :n] / mag[:, :n]
        masks.append(np.clip(mask, 0.0, 1.0))
    total_mask = masks[0] + masks[1] + 1e-9
    masks = [m / total_mask for m in masks]
    for name, stream, mask in (('one', best[0], masks[0]), ('two', best[1], masks[1])):
        channels = []
        for c in range(stereo.shape[1]):
            spec = librosa.stft(stereo[:, c], n_fft=2048, hop_length=hop)
            n = min(spec.shape[1], mask.shape[1])
            rebuilt = librosa.istft(spec[:, :n] * mask[:, :n], hop_length=hop, length=len(y))
            channels.append(rebuilt.astype(np.float32))
        audio = np.stack(channels, axis=1)
        share = _energy(stream) / total
        out.append((name, audio, float(share)))
    return out


def note_features(notes, audio, sr):
    """Feature row per transcribed note, using the same cues as the onset split."""
    y = mono(audio).astype(np.float32)
    cache = {}
    rows = []
    ordered = sorted(notes, key=lambda n: (float(n['time']), int(n['midi'])))
    times = [float(n['time']) for n in ordered]
    for i, note in enumerate(ordered):
        t = float(note['time'])
        midi = int(note['midi'])
        a = max(0, int((t - 0.02) * sr))
        b = min(len(y), int((t + 0.12) * sr))
        piece = y[a:b] if b > a else y[:1]
        spec = np.abs(np.fft.rfft(piece * np.hanning(len(piece)))) if len(piece) > 8 else np.ones(8)
        freqs = np.fft.rfftfreq(max(len(piece), 8), 1.0 / sr) if len(piece) > 8 else np.linspace(0, sr / 2, 8)
        lo = float(spec[(freqs >= 80) & (freqs < 1500)].sum()) if len(spec) else 0.0
        hi = float(spec[freqs >= 1500].sum()) if len(spec) else 0.0
        bright = hi / (lo + 1e-9)
        flat = float(np.exp(np.mean(np.log(spec + 1e-9))) / (np.mean(spec) + 1e-9))
        simul = sum(1 for u in times if abs(u - t) <= 0.04)
        nearby = sum(1 for u in times if abs(u - t) <= 0.5)
        family = _window_effect(y, sr, t, cache)
        effect = _effect_vector(family)
        pan = 0.0
        stereo = np.asarray(audio)
        if stereo.ndim == 2 and stereo.shape[1] >= 2 and b > a:
            left = float(np.sqrt(np.mean(stereo[a:b, 0] ** 2)) + 1e-9)
            right = float(np.sqrt(np.mean(stereo[a:b, 1] ** 2)) + 1e-9)
            pan = (right - left) / (right + left)
        chordal = 1.0 if simul >= 3 else 0.0
        rows.append([
            midi / 84.0,
            np.log1p(bright),
            flat,
            chordal,
            simul / 6.0,
            nearby / 8.0,
            *effect.tolist(),
            pan,
        ])
    return ordered, np.asarray(rows, dtype=np.float64)


def assign_notes(notes, audio, sr, force=False):
    """Give each note to guitar 1 or guitar 2. Returns two note lists.

    Register is the first cue: two parts that sit in different ranges separate
    even after a mono or band-limited upload. Timbre, effect, chord texture and
    pan break ties. Viterbi keeps each voice from flickering note to note.
    """
    if len(notes) < 6:
        return notes, []
    ordered, feats = note_features(notes, audio, sr)
    midi = np.asarray([[float(n['midi'])] for n in ordered], dtype=np.float64)
    labels, _c0, _c1 = _kmeans2(_standardise(midi))
    reg_gap = abs(float(np.median(midi[labels == 0]) - np.median(midi[labels == 1]))) if labels.min() != labels.max() else 0.0
    share = min(float(np.mean(labels == 0)), float(np.mean(labels == 1)))
    # A split has to put a real share of the notes on each guitar. A handful of
    # outliers is one guitar, and forcing that split drops note F1.
    if not (reg_gap >= 5.0 and share >= 0.08):
        # Register did not separate two guitars. Timbre alone was splitting one
        # guitar's loud and quiet notes, which dropped note F1, so leave one part.
        return notes, []
    # Continuity: a note stays with its guitar unless the other register is closer.
    centres = []
    for k in (0, 1):
        centres.append(float(np.median(midi[labels == k])) if np.any(labels == k) else float(np.median(midi)))
    cost = np.stack([np.abs(midi[:, 0] - centres[0]), np.abs(midi[:, 0] - centres[1])], axis=1)
    labels = _viterbi_labels(cost, stay=2.5)
    if labels is None or min(np.sum(labels == 0), np.sum(labels == 1)) < 2:
        return notes, []
    if min(float(np.mean(labels == 0)), float(np.mean(labels == 1))) < 0.08:
        return notes, []
    left, right = [], []
    for note, lab in zip(ordered, labels):
        (left if int(lab) == 0 else right).append(dict(note))
    # Stable order: the lower median register is guitar 1.
    def med(group):
        return float(np.median([n['midi'] for n in group])) if group else 0.0
    if med(right) < med(left):
        left, right = right, left
    return left, right
