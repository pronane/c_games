#!/usr/bin/env python3
"""Mutation regressions for the shipped squad binding gate."""
import copy
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from rig_audit import LEGS, RIGS, ROOT, read_glb_json, verify_rig


def rejects(model, message):
    try:
        verify_rig(model, LEGS, expected_count=52)
    except ValueError as error:
        assert message in str(error), error
    else:
        raise AssertionError(f"Expected rejection: {message}")


if __name__ == "__main__":
    model = read_glb_json(ROOT / next(iter(RIGS)))
    verify_rig(model, LEGS, expected_count=52)
    foot = next(i for i, node in enumerate(model['nodes']) if node.get('name') == 'foot_l')
    calf = next(i for i, node in enumerate(model['nodes']) if node.get('name') == 'calf_l')
    altered = copy.deepcopy(model)
    altered['nodes'][foot]['name'] = 'unmapped'
    rejects(altered, 'missing required joint foot_l')
    altered = copy.deepcopy(model)
    altered['nodes'][calf]['children'].remove(foot)
    rejects(altered, 'invalid joint chain calf_l -> foot_l')
    altered = copy.deepcopy(model)
    altered['nodes'][foot]['translation'] = [0, float('nan'), 0]
    rejects(altered, 'invalid translation')
    altered = copy.deepcopy(model)
    altered['accessors'][model['skins'][0]['inverseBindMatrices']]['count'] -= 1
    rejects(altered, 'inverse bind accessor')
    print('Squad rig audit mutation tests passed.')
