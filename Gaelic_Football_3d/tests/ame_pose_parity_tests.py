#!/usr/bin/env python3
"""Fixed C/Python selection and Gaelic raylib 5.5 vs GLB pose comparison.

Uses one selected run-clip sample from the shipped model. This is not a
renderer, a visual acceptance test, or a claim about other clips/platforms.
"""
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

if len(sys.argv) != 3:
    raise SystemExit('usage: ame_pose_parity_tests.py MOTION_HEADLESS MODEL.glb')
GAME = Path(__file__).resolve().parents[1]
ROOT = GAME.parent
sys.path.insert(0, str(GAME / 'tools'))
sys.path.insert(0, str(ROOT / 'shared/arena_motion/bindings/python'))
from arena_motion import Engine, build_library
from inspect_shorts_skin import load_glb, accessor
from inspect_shorts_motion import sample, trs, mul

tool, model = map(lambda x: Path(x).resolve(), sys.argv[1:])
# Compare model-space 3x4 transform elements; quaternion signs are equivalent.
EPSILON = 5e-4
class _TmpDir(tempfile.TemporaryDirectory):
    """#827: Windows keeps loaded DLLs locked; never fail the test on teardown."""
    def cleanup(self):
        try:
            super().cleanup()
        except PermissionError:
            pass

with _TmpDir(prefix='ame-pose-parity-') as td:
    td = Path(td)
    subprocess.run([str(tool), '--export-contract-pose', str(model), str(td/'pose.json')], check=True)
    c_pose = json.loads((td/'pose.json').read_text(encoding="utf-8"))
    engine = Engine(build_library(td/'ame.so'))
    db = engine.database()
    zero = [0.0] * 24
    # Gaelic clip enum: run=0, idle=3. This is client-owned, not a shared ABI.
    db.add(zero, clip=3, time=.25)
    row = zero.copy(); row[9] = 3.0
    db.add(row, clip=0, time=.5)
    db.finalize()
    query = zero.copy(); query[9] = 2.8
    selected = db.search(query)
    assert selected == c_pose['row'] == 1
    assert db._db.rows[selected].clip == 0 and c_pose['clip'] == 'run'
    assert abs(db._db.rows[selected].time - c_pose['time']) < 1e-6

    doc, blob = load_glb(model)
    joints = doc['skins'][0]['joints']; nodes = doc['nodes']
    names = [nodes[i].get('name', '') for i in joints]
    assert len(names) == len(set(names)) == len(c_pose['bones'])
    assert names == c_pose['bones'] and len(c_pose['pose']) == len(names)
    assert c_pose['format'] == 1 and len(names) > 1
    jointset = set(joints)
    parents = {child: parent for parent, node in enumerate(nodes)
               for child in node.get('children', []) if child in jointset and parent in jointset}
    anims = [a for a in doc['animations'] if a.get('name') == c_pose['clip']]
    assert len(anims) == 1
    channels = {}
    for channel in anims[0]['channels']:
        target = channel['target']; path = target['path']
        if target['node'] not in jointset or path not in ('translation', 'rotation', 'scale'):
            continue
        sampler = anims[0]['samplers'][channel['sampler']]
        mode = sampler.get('interpolation', 'LINEAR')
        if mode not in ('LINEAR', 'STEP'):
            raise ValueError(f'unsupported GLB interpolation {mode}')
        times = [v[0] for v in accessor(doc, blob, sampler['input'])]
        values = accessor(doc, blob, sampler['output'])
        if len(times) != len(values) or len(times) < 2 or any(a >= b for a, b in zip(times, times[1:])):
            raise ValueError('invalid animation channel')
        if (target['node'], path) in channels: raise ValueError('duplicate animation channel')
        channels[(target['node'], path)] = times, values, mode
    if not channels: raise ValueError('no joint animation channels')

    # raylib 5.5 bakes GLTF frames at 17 ms, while sampleClip indexes at
    # 60 Hz. The fixture chooses exactly frame 30, so compare at 30 * 17 ms,
    # not 0.5 s directly. Non-frame-aligned frontend interpolation is outside
    # this test's scope.
    frame = c_pose['time'] * 60
    assert abs(frame - round(frame)) < 1e-6
    gltf_time = round(frame) * .017
    cache = {}
    def world(i):
        if i not in cache:
            n = nodes[i]; values = []
            for path, default in [('translation', (0,0,0)), ('rotation', (0,0,0,1)), ('scale', (1,1,1))]:
                channel = channels.get((i, path))
                values.append(sample(*channel, path, gltf_time) if channel else n.get(path, default))
            local = trs(*values)
            cache[i] = mul(world(parents[i]), local) if i in parents else local
        return cache[i]

    worst, worst_joint = 0.0, ''
    for index, joint in enumerate(joints):
        values = c_pose['pose'][index]
        if len(values) != 10 or any(not math.isfinite(x) for x in values):
            raise ValueError('invalid C pose')
        actual = trs(values[:3], values[3:7], values[7:])
        expected = world(joint)
        if any(not math.isfinite(matrix[r][c]) for matrix in (actual, expected)
               for r in range(3) for c in range(4)):
            raise ValueError('non-finite pose matrix')
        error = max(abs(actual[r][c] - expected[r][c]) for r in range(3) for c in range(4))
        if error > worst: worst, worst_joint = error, names[index]
    assert worst <= EPSILON, f'pose mismatch {worst_joint}: {worst:.7g} > {EPSILON}'
    print(f'AME Gaelic selected-pose parity joints={len(names)} row={selected} '
          f'clip={c_pose["clip"]} time={c_pose["time"]} max_matrix_error={worst:.7g} tolerance={EPSILON}')
    del engine
    import gc
    gc.collect()
