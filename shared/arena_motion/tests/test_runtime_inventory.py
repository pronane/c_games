#!/usr/bin/env python3
"""Coverage gate regressions without modifying any shipped file."""
import hashlib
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


if __name__ == '__main__':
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
