"""Fine-tune Riley and a small posterior adapter on local GOAT train segments.

Leave-one-item-out: each fold trains on three of items 4, 5, 46 and 101 and
scores the held-out item. A final model then trains on all four. CPU is
enough for the adapter and for a short head fine-tune. No GPU is required.

Weights go under ``training/runs/goat-amp/`` and are not committed.

From ``guitar-lab/``::

    python -m training.goat_amp_data --root benchmarks/goat/private --out training/data/goat-amp
    python -m training.train_goat_amp --data training/data/goat-amp --out training/runs/goat-amp --mode adapter
    python -m training.train_goat_amp --data training/data/goat-amp --out training/runs/goat-amp --mode heads --steps 80
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from collections import defaultdict
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from server import riley  # noqa: E402
from server.riley import config  # noqa: E402
from server.riley.adapter import _build  # noqa: E402
from training.finetune_riley import TRAINABLE, bce, set_mode, targets  # noqa: E402

FPS = config.frames_per_second
BEGIN = config.begin_note
K = config.classes_num


def _read_item(path):
    with np.load(path) as data:
        if 'item' in data.files:
            return int(data['item'])
        source = str(data['source']) if 'source' in data.files else ''
        for part in source.split(':'):
            if part.startswith('item_') and part[5:].isdigit():
                return int(part[5:])
    raise SystemExit(f'no item id in {path}')


def load_files(data: Path):
    files = sorted(data.glob('seg_*.npz'))
    if not files:
        raise SystemExit(f'no segments in {data}')
    by_item = defaultdict(list)
    for path in files:
        by_item[_read_item(path)].append(path)
    return files, by_item


class Segments(torch.utils.data.Dataset):
    def __init__(self, files):
        self.files = list(files)

    def __len__(self):
        return len(self.files)

    def __getitem__(self, i):
        d = np.load(self.files[i])
        audio = d['audio'].astype(np.float32) / 32767
        frames = int(len(audio) / config.sample_rate * FPS) + 1
        frame, onset, offset = targets(json.loads(str(d['notes'])), frames)
        return (
            torch.from_numpy(audio),
            torch.from_numpy(frame),
            torch.from_numpy(onset),
            torch.from_numpy(offset),
        )


class CachedMaps(torch.utils.data.Dataset):
    """Adapter training on frozen Riley posteriors. Avoids a second forward pass."""

    def __init__(self, files, cache_dir: Path):
        self.files = list(files)
        self.cache_dir = Path(cache_dir)

    def __len__(self):
        return len(self.files)

    def __getitem__(self, i):
        path = self.files[i]
        cached = np.load(self.cache_dir / (path.stem + '.npz'))
        frame, onset, offset = targets(json.loads(str(cached['notes'])), int(cached['frames']))
        return (
            torch.from_numpy(cached['reg_onset_output'].astype(np.float32)),
            torch.from_numpy(cached['reg_offset_output'].astype(np.float32)),
            torch.from_numpy(cached['frame_output'].astype(np.float32)),
            torch.from_numpy(frame),
            torch.from_numpy(onset),
            torch.from_numpy(offset),
        )


def cache_posteriors(files, cache_dir: Path, device):
    """Write frozen Riley maps for each segment. Safe to resume."""
    cache_dir.mkdir(parents=True, exist_ok=True)
    model = riley.load('riley', str(device))
    model.eval()
    written = 0
    for path in files:
        dest = cache_dir / (path.stem + '.npz')
        if dest.is_file():
            continue
        data = np.load(path)
        audio = data['audio'].astype(np.float32) / 32767
        frames = int(len(audio) / config.sample_rate * FPS) + 1
        with torch.no_grad():
            out = model(torch.from_numpy(audio)[None].to(device))
        np.savez_compressed(
            dest,
            reg_onset_output=out['reg_onset_output'][0].cpu().numpy().astype(np.float16),
            reg_offset_output=out['reg_offset_output'][0].cpu().numpy().astype(np.float16),
            frame_output=out['frame_output'][0].cpu().numpy().astype(np.float16),
            notes=data['notes'],
            frames=np.int32(frames),
            item=data['item'] if 'item' in data.files else np.int32(_read_item(path)),
        )
        written += 1
        if written % 20 == 0:
            print(f'cached {written} new posterior maps', flush=True)
    print(f'posterior cache ready in {cache_dir} ({written} new)', flush=True)
    return cache_dir


def _device(name):
    if name == 'auto':
        return torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    return torch.device(name)


def _align(pred, target):
    n = min(pred.shape[1], target.shape[1])
    return pred[:, :n], target[:, :n]


def train_adapter(train_files, val_files, out: Path, steps: int, batch: int, lr: float, device, cache_dir: Path):
    adapter = _build().to(device)
    opt = torch.optim.Adam(adapter.parameters(), lr=lr)
    loader = torch.utils.data.DataLoader(
        CachedMaps(train_files, cache_dir), batch_size=batch, shuffle=True, drop_last=len(train_files) >= batch)
    if len(loader) == 0:
        raise SystemExit('adapter training loader is empty')
    step = 0
    t0 = time.time()
    adapter.train()
    while step < steps:
        for base_on, base_off, base_fr, frame, onset, offset in loader:
            pred_on, pred_off, pred_fr = adapter(
                base_on.to(device), base_off.to(device), base_fr.to(device))
            pred_on, onset_t = _align(pred_on, onset.to(device))
            pred_off, offset_t = _align(pred_off, offset.to(device))
            pred_fr, frame_t = _align(pred_fr, frame.to(device))
            loss = bce(pred_on, onset_t) + bce(pred_off, offset_t) + bce(pred_fr, frame_t)
            opt.zero_grad()
            loss.backward()
            torch.nn.utils.clip_grad_norm_(adapter.parameters(), 3.0)
            opt.step()
            step += 1
            if step % 20 == 0 or step == 1:
                print(f'adapter step {step} loss {loss.item():.4f} ({(time.time()-t0)/step:.2f} s/step)', flush=True)
            if step >= steps:
                break
    val = _adapter_val(adapter, val_files, device, batch, cache_dir)
    out.parent.mkdir(parents=True, exist_ok=True)
    torch.save({'model': {k: v.detach().cpu() for k, v in adapter.state_dict().items()}, 'val': val}, out)
    print(f'wrote {out} val {val}', flush=True)
    return val


def _adapter_val(adapter, files, device, batch, cache_dir: Path):
    if not files:
        return None
    adapter.eval()
    losses = []
    loader = torch.utils.data.DataLoader(CachedMaps(files, cache_dir), batch_size=batch)
    with torch.no_grad():
        for base_on, base_off, base_fr, frame, onset, offset in loader:
            pred_on, pred_off, pred_fr = adapter(
                base_on.to(device), base_off.to(device), base_fr.to(device))
            pred_on, onset_t = _align(pred_on, onset.to(device))
            pred_off, offset_t = _align(pred_off, offset.to(device))
            pred_fr, frame_t = _align(pred_fr, frame.to(device))
            losses.append(float((bce(pred_on, onset_t) + bce(pred_off, offset_t) + bce(pred_fr, frame_t)).item()))
    adapter.train()
    return None if not losses else round(float(np.mean(losses)), 4)


def train_heads(train_files, val_files, out: Path, steps: int, batch: int, lr: float, device):
    model = riley.load('riley', str(device))
    # load() caches eval mode; clone weights into a fresh train copy.
    from server.riley.models import Regress_onset_offset_frame_velocity_CRNN
    trained = Regress_onset_offset_frame_velocity_CRNN(
        frames_per_second=config.frames_per_second, classes_num=config.classes_num)
    trained.load_state_dict(model.state_dict())
    for name, param in trained.named_parameters():
        param.requires_grad = any(name.startswith(t + '.') or name == t for t in TRAINABLE)
    trained.to(device)
    params = [p for p in trained.parameters() if p.requires_grad]
    print(f'heads: {sum(p.numel() for p in params)/1e6:.2f}M trainable on {len(train_files)} segments', flush=True)
    opt = torch.optim.Adam(params, lr=lr)
    loader = torch.utils.data.DataLoader(Segments(train_files), batch_size=batch, shuffle=True, drop_last=len(train_files) >= batch)
    if len(loader) == 0:
        raise SystemExit('head training loader is empty')
    step = 0
    t0 = time.time()
    set_mode(trained)
    while step < steps:
        for audio, frame, onset, offset in loader:
            set_mode(trained)
            audio = audio.to(device)
            out_m = trained(audio)
            pred_on, onset_t = _align(out_m['reg_onset_output'], onset.to(device))
            pred_off, offset_t = _align(out_m['reg_offset_output'], offset.to(device))
            pred_fr, frame_t = _align(out_m['frame_output'], frame.to(device))
            loss = bce(pred_on, onset_t) + bce(pred_off, offset_t) + bce(pred_fr, frame_t)
            opt.zero_grad()
            loss.backward()
            torch.nn.utils.clip_grad_norm_(params, 3.0)
            opt.step()
            step += 1
            if step % 10 == 0 or step == 1:
                print(f'heads step {step} loss {loss.item():.4f} ({(time.time()-t0)/step:.2f} s/step)', flush=True)
            if step >= steps:
                break
    val = _heads_val(trained, val_files, device, batch)
    out.parent.mkdir(parents=True, exist_ok=True)
    torch.save({'model': {k: v.detach().cpu() for k, v in trained.state_dict().items()}, 'val': val}, out)
    print(f'wrote {out} val {val}', flush=True)
    # Restore cached released model to eval.
    model.eval()
    return val


def _heads_val(model, files, device, batch):
    if not files:
        return None
    model.eval()
    losses = []
    loader = torch.utils.data.DataLoader(Segments(files), batch_size=batch)
    with torch.no_grad():
        for audio, frame, onset, offset in loader:
            out_m = model(audio.to(device))
            pred_on, onset_t = _align(out_m['reg_onset_output'], onset.to(device))
            pred_off, offset_t = _align(out_m['reg_offset_output'], offset.to(device))
            pred_fr, frame_t = _align(out_m['frame_output'], frame.to(device))
            losses.append(float((bce(pred_on, onset_t) + bce(pred_off, offset_t) + bce(pred_fr, frame_t)).item()))
    return None if not losses else round(float(np.mean(losses)), 4)


def run_loo(by_item, out: Path, mode: str, steps: int, batch: int, lr: float, device, cache_dir: Path | None = None):
    items = sorted(by_item)
    report = {'mode': mode, 'steps': steps, 'device': str(device), 'folds': []}
    if mode == 'adapter':
        cache_dir = cache_posteriors([p for files in by_item.values() for p in files], cache_dir or (out / 'posterior-cache'), device)
    for held in items:
        train = [p for item, files in by_item.items() if item != held for p in files]
        val = list(by_item[held])
        fold_out = out / f'loo_hold_{held}' / ('adapter.pth' if mode == 'adapter' else 'heads.pth')
        print(f'LOO hold out item_{held}: train {len(train)} val {len(val)}', flush=True)
        if mode == 'adapter':
            val_loss = train_adapter(train, val, fold_out, steps, batch, lr, device, cache_dir)
        else:
            val_loss = train_heads(train, val, fold_out, steps, batch, lr, device)
        report['folds'].append({'held_out': held, 'train_segments': len(train), 'val_segments': len(val), 'val_loss': val_loss, 'weights': str(fold_out)})
    all_files = [p for files in by_item.values() for p in files]
    final_out = out / ('adapter.pth' if mode == 'adapter' else 'heads.pth')
    print(f'final train on {len(all_files)} segments', flush=True)
    if mode == 'adapter':
        val_loss = train_adapter(all_files, [], final_out, steps, batch, lr, device, cache_dir)
    else:
        val_loss = train_heads(all_files, [], final_out, steps, batch, lr, device)
    report['final'] = {'segments': len(all_files), 'weights': str(final_out), 'val_loss': val_loss}
    (out / f'{mode}_loo.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description='Train a GOAT amp adapter or Riley heads. Research only.')
    parser.add_argument('--data', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--mode', choices=('adapter', 'heads'), default='adapter')
    parser.add_argument('--steps', type=int, default=200)
    parser.add_argument('--batch', type=int, default=2)
    parser.add_argument('--lr', type=float, default=1e-3)
    parser.add_argument('--device', default='auto')
    parser.add_argument('--no-loo', action='store_true')
    parser.add_argument('--cache', type=Path, default=None, help='frozen Riley posterior cache for adapter training')
    args = parser.parse_args(argv)
    torch.manual_seed(0)
    device = _device(args.device)
    print('device', device, 'cuda', torch.cuda.is_available(), flush=True)
    files, by_item = load_files(args.data)
    args.out.mkdir(parents=True, exist_ok=True)
    cache_dir = args.cache or (args.out / 'posterior-cache')
    if args.no_loo:
        dest = args.out / ('adapter.pth' if args.mode == 'adapter' else 'heads.pth')
        if args.mode == 'adapter':
            cache_posteriors(files, cache_dir, device)
            train_adapter(files, [], dest, args.steps, args.batch, args.lr, device, cache_dir)
        else:
            train_heads(files, [], dest, args.steps, args.batch, args.lr or 1e-4, device)
        return
    lr = args.lr if args.mode == 'adapter' else min(args.lr, 1e-4)
    run_loo(by_item, args.out, args.mode, args.steps, args.batch, lr, device, cache_dir=cache_dir)


if __name__ == '__main__':
    main()
