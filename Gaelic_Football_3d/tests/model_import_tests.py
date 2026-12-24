#!/usr/bin/env python3
"""Check the installed squad GLB, parts mapping and imported clip manifest."""
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
model = ROOT / 'assets/models/gaelic_player.glb'
data = model.read_bytes()
if len(data) < 28:
    raise ValueError('truncated GLB')
magic, version, length = struct.unpack_from('<4sII', data)
if magic != b'glTF' or version != 2 or length != len(data):
    raise ValueError('invalid GLB header')
size, kind = struct.unpack_from('<II', data, 12)
if kind != 0x4e4f534a or size > len(data) - 28:
    raise ValueError('invalid GLB JSON chunk')
doc = json.loads(data[20:20+size])
manifest = json.loads((model.parent / 'meshy_clips.json').read_text(encoding="utf-8"))
clips = manifest['clips']
animations = doc['animations']
names = [a['name'] for a in animations]
assert len(names) == len(set(names)), 'animation names must be unique'
assert len(doc['skins']) == 1 and len(doc['skins'][0]['joints']) == 52
assert set(clips) == {name for name in names if name.startswith('mz_')}
assert len(clips) == 65 and manifest['licence'] == 'LicenseRef-Owned-Meshy'
assert {'idle', 'jog', 'run', 'run_ball', 'hand_pass', 'solo', 'catch'} <= set(names)
for a in animations:
    for channel in a['channels']:
        assert 0 <= channel['sampler'] < len(a['samplers'])
        assert 0 <= channel['target']['node'] < len(doc['nodes'])
    for sampler in a['samplers']:
        assert 0 <= sampler['input'] < len(doc['accessors'])
        assert 0 <= sampler['output'] < len(doc['accessors'])
rows = [line.split() for line in (model.parent / 'gaelic_player.parts').read_text(encoding="utf-8").splitlines()
        if line.strip() and not line.lstrip().startswith('#')]
assert len(rows) == len(doc['meshes'])
assert [int(row[0]) for row in rows] == list(range(len(doc['meshes'])))
assert {int(row[1]) for row in rows} == set(range(13))
print(f'squad model import passed: {len(rows)} meshes, 52 joints, {len(names)} clips ({len(clips)} imported)')
