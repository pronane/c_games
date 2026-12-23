"""A/B Demucs htdemucs_6s against the MVSep Mega 53 guitar specialist, in front of Riley.

BabySlakh (CC BY 4.0) supplies the mixes, the true guitar stems and the exact notes.
Audio and weights stay off git. From guitar-lab/, with the dataset and checkpoints on disk:

    python -m benchmarks.separator_ab --slakh /path/to/babyslakh_16k --mega-dir /path/to/ckpts

The Mega checkpoint used here is the single-stem guitar model whose MVSEP guitar SDR is
8.25 dB (bs_mega_53stem_guitar_mvsep.ckpt). The open 53-stem multi-model reports 2.57 dB
on its guitar stem, below htdemucs_6s, so it is not the candidate.
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

SR = 16000
SEP_SR = 44100


def si_sdr(reference, estimate):
    ref = np.asarray(reference, dtype=np.float64)
    est = np.asarray(estimate, dtype=np.float64)
    n = min(len(ref), len(est))
    ref, est = ref[:n] - ref[:n].mean(), est[:n] - est[:n].mean()
    scale = np.dot(est, ref) / (np.dot(ref, ref) + 1e-12)
    proj = scale * ref
    noise = est - proj
    return float(10 * np.log10((np.dot(proj, proj) + 1e-12) / (np.dot(noise, noise) + 1e-12)))


def sdr(reference, estimate):
    """Global SDR: 10 log10(||ref||^2 / ||ref - est||^2), after matching length."""
    ref = np.asarray(reference, dtype=np.float64)
    est = np.asarray(estimate, dtype=np.float64)
    n = min(len(ref), len(est))
    ref, est = ref[:n], est[:n]
    return float(10 * np.log10((np.dot(ref, ref) + 1e-12) / (np.dot(ref - est, ref - est) + 1e-12)))


def _to_sep(mix, sr):
    import librosa
    if sr == SEP_SR:
        return mix.astype(np.float32)
    return np.stack([librosa.resample(mix[:, c], orig_sr=sr, target_sr=SEP_SR) for c in range(mix.shape[1])], axis=1)


def _mono16(audio, sr):
    import librosa
    y = np.asarray(audio, dtype=np.float32)
    if y.ndim == 2:
        y = y.mean(axis=1)
    if sr != SR:
        y = librosa.resample(y, orig_sr=sr, target_sr=SR)
    return y.astype(np.float32)


def riley_notes(audio16):
    from server import riley
    out = riley.posteriors(audio16, 'riley', device='cpu')
    notes, _ = riley.decode(out, audio=audio16, sr=SR)
    return notes


def score_pair(est, ref):
    from benchmarks.regression.metrics import score_notes
    a = score_notes(est, ref, onset_tol=0.05)
    b = score_notes(est, ref, onset_tol=0.10)
    return {
        'f1_50': round(a['note_f1'], 3),
        'f1_100': round(b['note_f1'], 3),
        'precision_50': round(a['note_precision'], 3),
        'recall_50': round(a['note_recall'], 3),
        'n_est': a['n_est'],
        'n_ref': a['n_ref'],
    }


def separate_demucs(mix44):
    from server import models
    t0 = time.perf_counter()
    stems, rate, _ = models.run_demucs(mix44, SEP_SR, 'cpu')
    elapsed = time.perf_counter() - t0
    return stems['guitar'], rate, elapsed


_MEGA = {}


def separate_mega(mix44, mega_dir):
    """Guitar stem from the Mega 53 guitar specialist, via the MIT MSST BS-RoFormer code."""
    import torch
    import soundfile as sf
    mega_dir = Path(mega_dir)
    if 'model' not in _MEGA:
        msst = Path('/tmp/msst')
        if not (msst / 'models/bs_roformer').is_dir():
            raise SystemExit('Clone ZFTurbo/Music-Source-Separation-Training to /tmp/msst for this eval.')
        sys.path.insert(0, str(msst))
        from utils.settings import get_model_from_config
        model, config = get_model_from_config('bs_roformer', str(mega_dir / 'bs_mega_53stem_guitar_mvsep_config.yaml'))
        state = torch.load(mega_dir / 'bs_mega_53stem_guitar_mvsep.ckpt', map_location='cpu', weights_only=False)
        if isinstance(state, dict) and 'state_dict' in state:
            state = state['state_dict']
        elif isinstance(state, dict) and 'state' in state:
            state = state['state']
        model.load_state_dict(state, strict=True)
        model.eval()
        _MEGA['model'] = model
        _MEGA['config'] = config
    from utils.model_utils import demix
    audio = mix44.T
    if audio.shape[0] == 1:
        audio = np.repeat(audio, 2, axis=0)
    t0 = time.perf_counter()
    with torch.inference_mode():
        out = demix(_MEGA['config'], _MEGA['model'], torch.tensor(audio), torch.device('cpu'), 'bs_roformer', pbar=False)
    elapsed = time.perf_counter() - t0
    guitar = np.asarray(out['guitar'], dtype=np.float32).T
    return guitar, SEP_SR, elapsed


def notes_in(notes, start, end):
    kept = []
    for n in notes:
        if start <= n['time'] < end:
            kept.append(dict(n, time=n['time'] - start))
    return kept


def evaluate(slakh, mega_dir, tracks, seconds, out_path):
    from training.slakh_data import load_track, tracks_in

    rows = []
    for track in tracks_in(slakh, 0):
        if tracks and len(rows) >= tracks:
            break
        got = load_track(track)
        if got is None:
            continue
        true, notes, mix, sr = got
        dur = min(seconds, len(mix) / sr, len(true) / SR)
        mix = mix[: int(dur * sr)]
        true = true[: int(dur * SR)]
        ref = notes_in(notes, 0.0, dur)
        mix44 = _to_sep(mix, sr)
        row = {'track': track.name, 'seconds': round(dur, 2), 'notes': len(ref)}

        guitar_d, rate_d, t_d = separate_demucs(mix44)
        guitar_m, rate_m, t_m = separate_mega(mix44, mega_dir)
        true_sep = true
        demucs16 = _mono16(guitar_d, rate_d)[: len(true)]
        mega16 = _mono16(guitar_m, rate_m)[: len(true)]
        mix16 = _mono16(mix, sr)[: len(true)]

        row['sdr'] = {
            'demucs': round(sdr(true_sep, demucs16), 2),
            'mega': round(sdr(true_sep, mega16), 2),
            'mix': round(sdr(true_sep, mix16), 2),
        }
        row['si_sdr'] = {
            'demucs': round(si_sdr(true_sep, demucs16), 2),
            'mega': round(si_sdr(true_sep, mega16), 2),
            'mix': round(si_sdr(true_sep, mix16), 2),
        }
        row['runtime_s'] = {'demucs': round(t_d, 2), 'mega': round(t_m, 2)}

        t0 = time.perf_counter()
        row['riley_true'] = score_pair(riley_notes(true), ref)
        row['riley_demucs'] = score_pair(riley_notes(demucs16), ref)
        row['riley_mega'] = score_pair(riley_notes(mega16), ref)
        row['riley_mix'] = score_pair(riley_notes(mix16), ref)
        row['riley_s'] = round(time.perf_counter() - t0, 2)
        rows.append(row)
        print(json.dumps(row), flush=True)
        if isinstance(tracks, int) and len(rows) >= tracks:
            break

    def mean(path):
        vals = []
        for r in rows:
            cur = r
            for key in path:
                cur = cur[key]
            vals.append(cur)
        return round(float(np.mean(vals)), 3) if vals else None

    summary = {
        'tracks': len(rows),
        'seconds_each': seconds,
        'device': 'cpu',
        'mean_f1_50': {k: mean(('riley_' + k, 'f1_50')) for k in ('true', 'demucs', 'mega', 'mix')},
        'mean_f1_100': {k: mean(('riley_' + k, 'f1_100')) for k in ('true', 'demucs', 'mega', 'mix')},
        'mean_sdr': {k: mean(('sdr', k)) for k in ('demucs', 'mega', 'mix')},
        'mean_si_sdr': {k: mean(('si_sdr', k)) for k in ('demucs', 'mega', 'mix')},
        'mean_runtime_s': {k: mean(('runtime_s', k)) for k in ('demucs', 'mega')},
        'rows': rows,
    }
    Path(out_path).write_text(json.dumps(summary, indent=2) + '\n')
    print('SUMMARY', json.dumps({k: summary[k] for k in summary if k != 'rows'}), flush=True)
    return summary


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--slakh', required=True)
    ap.add_argument('--mega-dir', required=True)
    ap.add_argument('--tracks', type=int, default=11)
    ap.add_argument('--seconds', type=float, default=60.0)
    ap.add_argument('--out', default='/tmp/guitar-eval/separator_ab.json')
    args = ap.parse_args()
    evaluate(args.slakh, args.mega_dir, args.tracks, args.seconds, args.out)


if __name__ == '__main__':
    main()
