"""Score leave-one-item-out GOAT folds. Research only. Held-out test items stay unused.

Each fold's weights were trained without that item. The held-out item is then
transcribed from audio alone and checked against the aligned notes.

From ``guitar-lab/``::

    python -m training.eval_goat_loo --root benchmarks/goat/private --runs training/runs/goat-amp --mode adapter
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from training.eval_goat_amp import TRAIN_ITEMS, score  # noqa: E402


def main(argv=None):
    parser = argparse.ArgumentParser(description='Score GOAT LOO folds. Research only.')
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--runs', type=Path, required=True)
    parser.add_argument('--mode', choices=('adapter', 'heads'), default='adapter')
    parser.add_argument('--recover', choices=('0', '1', 'gated'))
    parser.add_argument('--out', type=Path)
    args = parser.parse_args(argv)
    rows = []
    folds = []
    for item in TRAIN_ITEMS:
        weights = args.runs / f'loo_hold_{item}' / ('adapter.pth' if args.mode == 'adapter' else 'heads.pth')
        if not weights.is_file():
            raise SystemExit(f'missing fold weights: {weights}')
        kwargs = {'items': (item,), 'recover': args.recover}
        if args.mode == 'adapter':
            kwargs['adapter'] = weights
        else:
            kwargs['checkpoint'] = weights
        fold_rows = score(args.root, **kwargs)
        rows.extend(fold_rows)
        folds.append({'held_out': item, 'weights': str(weights), 'rows': fold_rows})
        print(f'held-out item_{item}: {len(fold_rows)} signals', flush=True)
    summary = {'mode': args.mode, 'recover': args.recover, 'folds': folds, 'rows': rows}
    text = json.dumps(summary, indent=2)
    if args.out:
        args.out.write_text(text + '\n')
        print(f'wrote {args.out}')
    print(text)


if __name__ == '__main__':
    main()
