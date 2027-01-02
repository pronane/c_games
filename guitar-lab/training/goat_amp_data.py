"""Build Riley training segments from local GOAT train items.

Reads DI, the five amplifier renders, and simulated effect chains on the DI.
Labels are the fine-aligned MIDI. Official test items are refused. Audio,
tabs and MIDI stay outside git. GOAT is CC BY-NC 4.0, research only.

From ``guitar-lab/``::

    python -m training.goat_amp_data --root benchmarks/goat/private --out training/data/goat-amp
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from benchmarks.goat.score import _audio, discover, reference_notes  # noqa: E402
from benchmarks.goat.split import require_development  # noqa: E402
from training.goat_fx import STYLES, render  # noqa: E402

SR = 16000
SEG = 10.0
TRAIN_ITEMS = (4, 5, 46, 101)


def _load_mono(path: Path):
    import librosa
    y, sr = sf.read(path, always_2d=False, dtype='float32')
    if getattr(y, 'ndim', 1) == 2:
        y = y.mean(axis=1)
    if sr != SR:
        y = librosa.resample(y, orig_sr=sr, target_sr=SR)
    return np.asarray(y, dtype=np.float32)


def _save(out: Path, k: int, audio: np.ndarray, notes: list, source: str, item: int):
    np.savez_compressed(
        out / f'seg_{k:05d}.npz',
        audio=(np.clip(audio, -1, 1) * 32767).astype(np.int16),
        notes=json.dumps([[n['time'], n['duration'], n['midi']] for n in notes]),
        source=source,
        item=np.int32(item),
    )


def windows(y, notes, hop=5.0):
    """Fixed 10 s windows, hop 5 s, last window padded. Notes clipped to the window."""
    total = len(y) / SR
    start = 0.0
    while start < total - 0.5:
        end = min(total, start + SEG)
        seg = y[int(start * SR):int(end * SR)]
        if len(seg) < int(SEG * SR):
            seg = np.pad(seg, (0, int(SEG * SR) - len(seg)))
        inside = []
        for note in notes:
            onset = float(note['time'])
            offset = onset + float(note['duration'])
            if onset >= end or offset <= start:
                continue
            clipped_start = max(onset, start)
            clipped_end = min(offset, end)
            dur = clipped_end - clipped_start
            if dur > 0.01:
                inside.append({'time': clipped_start - start, 'duration': dur, 'midi': int(note['midi'])})
        yield seg.astype(np.float32), inside
        if end >= total:
            break
        start += hop


def build(root: Path, out: Path, items=TRAIN_ITEMS, styles=STYLES, seed=7, hop=5.0):
    require_development(items)
    out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(seed)
    wanted = {int(i) for i in items}
    found = {item: (folder, midi) for item, folder, midi in discover(root) if item in wanted}
    missing = sorted(wanted - set(found))
    if missing:
        raise SystemExit('GOAT train items missing under ' + str(root) + ': ' + ', '.join(f'item_{i}' for i in missing))
    k = 0
    index = []
    for item in items:
        folder, midi = found[int(item)]
        di_path = _audio(folder, f'item_{item}')
        if di_path is None:
            raise SystemExit(f'item_{item} has no DI audio')
        di = _load_mono(di_path)
        notes = reference_notes(midi, len(di) / SR)
        renders = [('di', di)]
        for amp_i in range(1, 6):
            path = _audio(folder, f'item_{item}_amp_{amp_i}')
            if path is not None:
                renders.append((f'amp_{amp_i}', _load_mono(path)))
        for style in styles:
            renders.append((f'fx_{style}', render(di, SR, rng, style)))
        for name, audio in renders:
            source = f'goat:item_{item}:{name}'
            for seg, ns in windows(audio, notes, hop=hop):
                _save(out, k, seg, ns, source, int(item))
                index.append({'file': f'seg_{k:05d}.npz', 'item': int(item), 'source': source, 'n_notes': len(ns)})
                k += 1
    (out / 'index.json').write_text(json.dumps({'items': list(items), 'segments': index}, indent=2) + '\n')
    return k


def main(argv=None):
    parser = argparse.ArgumentParser(description='Build GOAT amp/effect segments. Research only.')
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--items', type=int, nargs='+', default=list(TRAIN_ITEMS))
    parser.add_argument('--seed', type=int, default=7)
    args = parser.parse_args(argv)
    n = build(args.root, args.out, items=tuple(args.items), seed=args.seed)
    print(n, 'segments')


if __name__ == '__main__':
    main()
