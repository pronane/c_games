"""Score GOAT train items with optional local amp weights. Research only.

Does not score official test items. Tab alignment is the reference check
after audio-only transcription.

From ``guitar-lab/``::

    python -m training.eval_goat_amp --root benchmarks/goat/private --out /tmp/goat.json
    FRETWORK_RILEY_AMP_ADAPTER=1 python -m training.eval_goat_amp --root benchmarks/goat/private
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from benchmarks.goat.score import mean_primary, score_item  # noqa: E402
from benchmarks.goat.split import require_development  # noqa: E402
from benchmarks.goat.score import discover  # noqa: E402
from server import riley  # noqa: E402

TRAIN_ITEMS = (4, 5, 46, 101)


def score(root: Path, items=TRAIN_ITEMS, checkpoint=None, adapter=None, recover=None):
    require_development(items)
    previous = {
        'ckpt': os.environ.get('FRETWORK_RILEY_CHECKPOINT'),
        'adapter': os.environ.get('FRETWORK_RILEY_AMP_ADAPTER'),
        'adapter_path': os.environ.get('FRETWORK_RILEY_AMP_ADAPTER_PATH'),
        'recover': os.environ.get('FRETWORK_RILEY_AMP_RECOVER'),
    }
    try:
        if checkpoint:
            os.environ['FRETWORK_RILEY_CHECKPOINT'] = str(checkpoint)
        if adapter:
            os.environ['FRETWORK_RILEY_AMP_ADAPTER'] = '1'
            os.environ['FRETWORK_RILEY_AMP_ADAPTER_PATH'] = str(adapter)
        if recover is not None:
            os.environ['FRETWORK_RILEY_AMP_RECOVER'] = recover
        riley.clear_cache()
        wanted = {int(i) for i in items}
        rows = []
        for item, folder, midi in discover(root):
            if item not in wanted:
                continue
            rows.extend(score_item(item, folder, midi, frame_join=False))
        return rows
    finally:
        for key, env in (
            ('ckpt', 'FRETWORK_RILEY_CHECKPOINT'),
            ('adapter', 'FRETWORK_RILEY_AMP_ADAPTER'),
            ('adapter_path', 'FRETWORK_RILEY_AMP_ADAPTER_PATH'),
            ('recover', 'FRETWORK_RILEY_AMP_RECOVER'),
        ):
            if previous[key] is None:
                os.environ.pop(env, None)
            else:
                os.environ[env] = previous[key]
        riley.clear_cache()


def main(argv=None):
    parser = argparse.ArgumentParser(description='Score local GOAT train items. Research only.')
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--items', type=int, nargs='+', default=list(TRAIN_ITEMS))
    parser.add_argument('--checkpoint', type=Path)
    parser.add_argument('--adapter', type=Path)
    parser.add_argument('--recover', choices=('0', '1', 'gated'))
    parser.add_argument('--out', type=Path)
    args = parser.parse_args(argv)
    rows = score(args.root, items=tuple(args.items), checkpoint=args.checkpoint,
                 adapter=args.adapter, recover=args.recover)
    summary = {'primary': mean_primary(rows), 'rows': rows}
    text = json.dumps(summary, indent=2)
    if args.out:
        args.out.write_text(text + '\n')
        print(f'wrote {args.out}')
    print(text)


if __name__ == '__main__':
    main()
