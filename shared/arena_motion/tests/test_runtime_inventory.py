#!/usr/bin/env python3
"""Coverage gate regressions without modifying any shipped file."""
import hashlib
import json
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from runtime_inventory import DIRECTORIES, verify


def rejected(root, entries, text):
    try:
        verify(root, entries)
    except ValueError as error:
        assert text in str(error), error
    else:
        raise AssertionError(f'Expected {text}')


def unique_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f'duplicate JSON key: {key}')
        result[key] = value
    return result


if __name__ == '__main__':
    # A textual merge can retain both entries while json.loads silently keeps
    # the last one. Reject duplicates at every level, not just in assets.
    inventory = Path(__file__).resolve().parents[1] / 'runtime_inventory.json'
    json.loads(inventory.read_text(), object_pairs_hook=unique_keys)
    try:
        json.loads('{"assets":{"asset":{},"asset":{}}}', object_pairs_hook=unique_keys)
    except ValueError as error:
        assert 'duplicate JSON key' in str(error)
    else:
        raise AssertionError('duplicate inventory key was accepted')
    with TemporaryDirectory() as temp:
        root = Path(temp)
        asset = root / DIRECTORIES[0] / 'rig.glb'
        asset.parent.mkdir(parents=True)
        asset.write_bytes(b'fixture')
        entries = {asset.relative_to(root).as_posix(): {
            'sha256': hashlib.sha256(b'fixture').hexdigest(), 'status': 'unverified',
            'new_derived_use': 'blocked', 'role': 'test', 'licence_status': 'unknown',
        }}
        verify(root, entries)
        extra = asset.with_name('new.glb')
        extra.touch()
        rejected(root, entries, 'Unlisted assets')
        extra.unlink()
        asset.write_bytes(b'changed')
        rejected(root, entries, 'SHA-256 mismatch')
        asset.unlink()
        rejected(root, entries, 'missing assets')
    print('Runtime inventory mutation tests passed.')
