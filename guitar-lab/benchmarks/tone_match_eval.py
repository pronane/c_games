"""Measure tone-match accuracy and calibration on labelled audio we are allowed to use.

IDMT-SMT-Audio-Effects is CC BY-NC-ND and GOAT is CC BY-NC, so neither is used.
GuitarSet excerpts in this tree are CC BY 4.0. Extra labelled clips are synthetic:
Karplus–Strong phrases and GuitarSet audio through the in-repo renderers / pedalboard.

From guitar-lab/:

    python -m benchmarks.tone_match_eval
"""
from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import soundfile as sf

from server.fx.renderers import apply_effect
from server.tone_match import NOT_SURE, analyze_tone, compare_tones
from training.amp import reamp
from training.riffs import pluck

ROOT = Path(__file__).resolve().parents[1]
GUITARSET = ROOT / 'benchmarks' / 'regression' / 'data' / 'guitarset'
SR = 22050


def _phrase(seconds=6.0, kind='lead', seed=0):
    rng = np.random.default_rng(seed)
    out = np.zeros(int(seconds * SR))
    t = 0.05
    notes = [52, 55, 57, 59, 64, 62, 59, 55, 52, 57]
    i = 0
    while t < seconds - 0.45:
        dur = 1.6 if kind == 'sustain' else (0.18 if kind == 'chug' else 0.32)
        y = pluck(notes[i % len(notes)], dur, rng, palm=(kind == 'chug'), sr=SR)
        a = int(t * SR)
        out[a:a + len(y)] += y[:len(out) - a]
        t += 1.85 if kind == 'sustain' else (0.22 if kind == 'chug' else 0.38)
        i += 1
    peak = np.max(np.abs(out)) + 1e-9
    return (out / peak * 0.55).astype(np.float32)


def _eq(y, sr, kind):
    spec = np.fft.rfft(y)
    freqs = np.fft.rfftfreq(len(y), 1 / sr)
    if kind == 'bass':
        spec[freqs < 250] *= 3.0
    elif kind == 'treble':
        spec[freqs > 2500] *= 3.0
    elif kind == 'scoop':
        spec[(freqs > 400) & (freqs < 1200)] *= 0.3
    out = np.fft.irfft(spec, n=len(y)).astype(np.float32)
    peak = np.max(np.abs(out)) + 1e-9
    return out / peak * float(np.max(np.abs(y)))


def _ece(pairs, bins=5):
    """pairs: (confidence, correct 0/1). Empty → None."""
    if not pairs:
        return None
    conf = np.array([p[0] for p in pairs], dtype=np.float64)
    hit = np.array([p[1] for p in pairs], dtype=np.float64)
    edges = np.linspace(0, 1, bins + 1)
    total = 0.0
    for i in range(bins):
        sel = (conf >= edges[i]) & (conf < edges[i + 1] if i < bins - 1 else conf <= edges[i + 1])
        if not np.any(sel):
            continue
        total += abs(hit[sel].mean() - conf[sel].mean()) * sel.mean()
    return round(float(total), 3)


def _gain_row(true, pred):
    label = pred['gain']['label']
    lean = pred['gain']['lean']
    decided = label != NOT_SURE
    return {
        'true': true,
        'label': label,
        'lean': lean,
        'confidence': pred['gain']['confidence'],
        'correct_lean': lean == true,
        'correct_label': decided and label == true,
        'abstain': not decided,
    }


def _effect_row(true_present, effect):
    status = effect['status']
    claimed = status == 'present'
    return {
        'true': bool(true_present),
        'status': status,
        'confidence': effect['confidence'],
        'claimed': claimed,
        'hit': claimed == bool(true_present) if status != NOT_SURE else None,
        'false_present': claimed and not true_present,
        'miss': (not claimed) and true_present and status != NOT_SURE,
        'abstain': status == NOT_SURE,
    }


def build_cases():
    cases = []
    # Held-out synthetic phrases (seeds 20–27). Thresholds were inspected on GuitarSet
    # and seeds 0–3, so these seeds are the synthetic test split.
    for seed in range(20, 28):
        for kind in ('lead', 'chug', 'sustain'):
            dry = _phrase(kind=kind, seed=seed)
            cases.append(('synth', f'ks-{kind}-{seed}-clean', dry, SR, 'clean', set(), None))
            cases.append(('synth', f'ks-{kind}-{seed}-crunch', np.tanh(4.5 * dry).astype(np.float32) * 0.55, SR,
                          'crunch', {'fuzz'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-high', np.tanh(18 * dry).astype(np.float32) * 0.5, SR,
                          'high-gain', {'fuzz'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-delay',
                          apply_effect('delay', dry, sr=SR, delay_ms=310, feedback=0.42, mix=0.42), SR,
                          'clean', {'delay'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-reverb',
                          apply_effect('reverb', dry, sr=SR, rt60=1.5, mix=0.5), SR,
                          'clean', {'reverb'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-chorus', apply_effect('chorus', dry, sr=SR), SR,
                          'clean', {'chorus'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-wah',
                          apply_effect('wah', dry, sr=SR, rate_hz=0.9), SR, 'clean', {'wah'}, None))
            cases.append(('synth', f'ks-{kind}-{seed}-fuzz', apply_effect('fuzz', dry, sr=SR), SR,
                          'high-gain', {'fuzz'}, None))

    for path in sorted(GUITARSET.glob('*_mic.wav')):
        y, sr = sf.read(path, dtype='float32')
        if y.ndim > 1:
            y = y.mean(axis=1)
        tag = path.name.split('_')[1][:8]
        cases.append(('guitarset', f'{tag}-dry', y, sr, 'clean', set(), None))
        cases.append(('guitarset', f'{tag}-crunch', reamp(y, sr, np.random.default_rng(1), 'crunch'), sr,
                      'crunch', {'fuzz'}, None))
        cases.append(('guitarset', f'{tag}-high', reamp(y, sr, np.random.default_rng(2), 'high_gain'), sr,
                      'high-gain', {'fuzz'}, None))
        cases.append(('guitarset', f'{tag}-delay',
                      apply_effect('delay', y, sr=sr, delay_ms=310, feedback=0.42, mix=0.42), sr,
                      'clean', {'delay'}, None))
        cases.append(('guitarset', f'{tag}-reverb',
                      apply_effect('reverb', y, sr=sr, rt60=1.5, mix=0.5), sr, 'clean', {'reverb'}, None))
        cases.append(('guitarset', f'{tag}-chorus', apply_effect('chorus', y, sr=sr), sr,
                      'clean', {'chorus'}, None))
        cases.append(('guitarset', f'{tag}-wah', apply_effect('wah', y, sr=sr, rate_hz=0.9), sr,
                      'clean', {'wah'}, None))
        cases.append(('guitarset', f'{tag}-fuzz', apply_effect('fuzz', y, sr=sr), sr,
                      'high-gain', {'fuzz'}, None))
        cases.append(('guitarset', f'{tag}-bass', _eq(y, sr, 'bass'), sr, 'clean', set(), 'bass'))
        cases.append(('guitarset', f'{tag}-treble', _eq(y, sr, 'treble'), sr, 'clean', set(), 'treble'))
        cases.append(('guitarset', f'{tag}-scoop', _eq(y, sr, 'scoop'), sr, 'clean', set(), 'scoop'))
    return cases


def score(cases):
    gain_rows = []
    effect_rows = {k: [] for k in ('reverb', 'delay', 'chorus', 'wah', 'fuzz')}
    eq_rows = []
    sustain_delay_fp = []
    compare_rows = []
    by_split = {}

    cache = {}
    for split, name, audio, sr, gain, effects, eq in cases:
        pred = analyze_tone(audio, sr)
        cache[name] = pred
        g = _gain_row(gain, pred)
        g['split'] = split
        g['name'] = name
        gain_rows.append(g)
        for fx in effect_rows:
            row = _effect_row(fx in effects, pred['effects'][fx])
            row['split'] = split
            row['name'] = name
            effect_rows[fx].append(row)
        if 'sustain' in name and 'delay' not in name:
            sustain_delay_fp.append(pred['effects']['delay']['status'] == 'present')
        if eq:
            tendencies = pred['eq']['tendencies']
            if eq == 'bass':
                ok = any('more bass' in t or t == 'more bass' for t in tendencies) or 'more bass' in pred['eq']['label']
            elif eq == 'treble':
                ok = 'more treble' in pred['eq']['label']
            else:
                ok = 'less mid' in pred['eq']['label'] or 'scooped' in pred['eq']['label']
            eq_rows.append({'name': name, 'eq': eq, 'label': pred['eq']['label'], 'ok': ok,
                            'confidence': pred['eq']['confidence']})

    # Take comparison: clean song vs clipped take should ask for less gain.
    dry = _phrase(kind='lead', seed=99)
    song = analyze_tone(dry, SR)
    take = analyze_tone(np.tanh(18 * dry).astype(np.float32) * 0.5, SR)
    cmp = compare_tones(song, take)
    compare_rows.append({'case': 'clean song vs clipped take', 'summary': cmp['summary'],
                         'less_gain': any('less gain' in a for a in cmp['advice'])})

    def summarise_gain(rows):
        n = len(rows)
        decided = [r for r in rows if not r['abstain']]
        return {
            'n': n,
            'lean_accuracy': round(sum(r['correct_lean'] for r in rows) / n, 3) if n else None,
            'label_accuracy_when_decided': round(sum(r['correct_label'] for r in decided) / len(decided), 3) if decided else None,
            'abstain_rate': round(sum(r['abstain'] for r in rows) / n, 3) if n else None,
            'ece_lean': _ece([(r['confidence'], float(r['correct_lean'])) for r in rows]),
        }

    def summarise_fx(rows):
        n = len(rows)
        claimed = [r for r in rows if r['claimed']]
        positives = [r for r in rows if r['true']]
        decided = [r for r in rows if not r['abstain']]
        tp = sum(r['claimed'] and r['true'] for r in rows)
        return {
            'n': n,
            'present_precision': round(tp / len(claimed), 3) if claimed else None,
            'present_recall': round(tp / len(positives), 3) if positives else None,
            'false_present_rate': round(sum(r['false_present'] for r in rows) / max(1, sum(not r['true'] for r in rows)), 3),
            'abstain_rate': round(sum(r['abstain'] for r in rows) / n, 3) if n else None,
            'decided_accuracy': round(sum(bool(r['hit']) for r in decided) / len(decided), 3) if decided else None,
            'ece_present': _ece([(r['confidence'], float(r['true'])) for r in rows]),
        }

    report = {
        'licence_note': (
            'No IDMT or GOAT audio. GuitarSet excerpts are CC BY 4.0. '
            'Other clips are synthetic renders generated for this measurement.'
        ),
        'gain': {
            'all': summarise_gain(gain_rows),
            'synth': summarise_gain([r for r in gain_rows if r['split'] == 'synth']),
            'guitarset': summarise_gain([r for r in gain_rows if r['split'] == 'guitarset']),
        },
        'effects': {k: {
            'all': summarise_fx(v),
            'synth': summarise_fx([r for r in v if r['split'] == 'synth']),
            'guitarset': summarise_fx([r for r in v if r['split'] == 'guitarset']),
        } for k, v in effect_rows.items()},
        'eq': {
            'n': len(eq_rows),
            'accuracy': round(sum(r['ok'] for r in eq_rows) / len(eq_rows), 3) if eq_rows else None,
            'rows': eq_rows,
        },
        'sustain_delay_false_present': {
            'n': len(sustain_delay_fp),
            'rate': round(sum(sustain_delay_fp) / len(sustain_delay_fp), 3) if sustain_delay_fp else None,
        },
        'compare': compare_rows,
    }
    return report


def main():
    report = score(build_cases())
    print(json.dumps({k: v for k, v in report.items() if k != 'eq'}, indent=2))
    print('EQ rows:')
    for row in report['eq']['rows']:
        print(f"  {row['name']}: {row['label']} ok={row['ok']}")
    print('EQ accuracy', report['eq']['accuracy'])
    return report


if __name__ == '__main__':
    main()
