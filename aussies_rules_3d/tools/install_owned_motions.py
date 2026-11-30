#!/usr/bin/env python3
"""Retarget the 17 owned Aussie clips, preserving original squad geometry/clips.
Run from repo root: .venv/bin/python aussies_rules_3d/tools/install_owned_motions.py
"""
import json
import os
import sys
import shutil
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(os.path.dirname(ROOT), 'sprite_forge'), HERE]
from sforge import gltfread, motionlib, glbpack
from build_afl_motion_clips import append_clips
from afl_clip_meta import OWNED_META


def main():
    target = os.path.join(ROOT, 'public/assets/gaelic_player.glb')
    out = os.path.join(HERE, 'out/owned-squad.glb')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    rig = gltfread.load(target)
    before, _ = glbpack.read_glb(target)
    clips, provenance = {}, {}
    for name in OWNED_META:
        source = os.path.join(motionlib.OWNED, name + '.json')
        record = json.load(open(source))
        assert record['licence']['redistribution'] == 'yes', name
        # Explicit source directory prevents a local user library shadowing these assets.
        _, clip, report = motionlib.retarget_motion(name, rig, path=motionlib.OWNED,
            root_motion='inplace', plant=False)
        assert np.all(np.isfinite(clip.R)) and np.all(np.isfinite(clip.T)), name
        clips[name] = clip
        provenance[name] = {'source': 'sprite_forge/motion_library_owned/' + name + '.json',
                            'licence': record['licence'], 'retarget': report}
        print(name, clip.frames, 'frames')
    append_clips(target, out, rig, clips)
    check = gltfread.load(out)
    after, _ = glbpack.read_glb(out)
    for key in ('nodes', 'materials', 'textures', 'samplers'):
        assert before.get(key) == after.get(key), 'changed ' + key
    assert len(after['skins'][0]['joints']) == 52
    for name in clips:
        assert name in check.clips and np.all(np.isfinite(check.clip_worlds(name))), name
    assert {a['name'] for a in before['animations']} <= set(check.clips)
    shutil.copyfile(out, target)
    with open(os.path.join(ROOT, 'public/assets/afl_owned_motion_sources.json'), 'w') as f:
        json.dump(provenance, f, indent=1)
    print('Installed', len(clips), 'owned clips;', len(check.clips), 'total; original geometry and clips preserved')


if __name__ == '__main__':
    main()
