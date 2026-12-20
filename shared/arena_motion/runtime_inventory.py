#!/usr/bin/env python3
"""Check coverage and pinned bytes of the scoped shipped model directories."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DIRECTORIES = ('Gaelic_Football_3d/assets/models', 'aussies_rules_3d/public/assets',
               'shared/arena_motion/models', 'shared/sports_core/models')
SUFFIXES = {'.glb', '.gltf', '.json', '.parts', '.gfmotion', '.amlm', '.aai'}


def verify(root, entries):
    actual = {path.relative_to(root).as_posix() for directory in DIRECTORIES
              for path in (root / directory).rglob('*') if path.is_file() and path.suffix.lower() in SUFFIXES}
    if actual != entries.keys():
        raise ValueError(f"Unlisted assets: {sorted(actual - entries.keys())}; missing assets: {sorted(entries.keys() - actual)}")
    for relative, entry in entries.items():
        with (root / relative).open('rb') as source:
            digest = hashlib.file_digest(source, 'sha256').hexdigest()
        if entry.get('sha256') != digest:
            raise ValueError(f'{relative}: SHA-256 mismatch')
        if entry.get('status') not in ('unverified', 'evidence-recorded', 'non-motion') or entry.get('new_derived_use') != 'blocked':
            raise ValueError(f'{relative}: missing inventory disposition')
        if not entry.get('role') or not entry.get('licence_status'):
            raise ValueError(f'{relative}: missing role or licence status')
        for evidence in entry.get('evidence', []):
            path = (root / evidence).resolve()
            if not path.is_relative_to(root.resolve()) or not path.is_file():
                raise ValueError(f'{relative}: missing evidence {evidence}')


if __name__ == '__main__':
    data = json.loads(Path(__file__).with_name('runtime_inventory.json').read_text())
    if data.get('version') != 1:
        raise SystemExit('Unsupported runtime inventory version')
    verify(ROOT, data['assets'])
    print(f"Shipped motion inventory: {len(data['assets'])} scoped files verified")
