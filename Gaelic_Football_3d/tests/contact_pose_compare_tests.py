#!/usr/bin/env python3
"""Bounded sanity checks for the offline contact-pose comparison."""
import sys
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'tools'))
from contact_pose_compare import compare, JOINTS
from inspect_shorts_skin import load_glb


class ContactPoseCompareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.doc, cls.blob = load_glb(GAME / 'assets/models/gaelic_player.glb')

    def test_same_sample_is_zero_and_reversal_is_symmetric(self):
        for name in ('mz_hand_pass', 'mz_low_kick_pass', 'mz_high_kick_pass',
                     'mz_shoot_point', 'mz_shoot_goal', 'mz_catch_ground',
                     'mz_catch_aerial', 'mz_fist_pass', 'mz_fist_shoot'):
            with self.subTest(name=name):
                same = compare(self.doc, self.blob, name, .3, .3)
                forward = compare(self.doc, self.blob, name, .3, .7)
                reverse = compare(self.doc, self.blob, name, .7, .3)
                for joint in JOINTS:
                    self.assertEqual(same['pelvis_relative_joint_displacement_m'][joint], 0)
                    self.assertAlmostEqual(forward['pelvis_relative_joint_displacement_m'][joint],
                                           reverse['pelvis_relative_joint_displacement_m'][joint])
                self.assertGreater(max(forward['pelvis_relative_joint_displacement_m'].values()), .001)

    def test_missing_clip_fails(self):
        with self.assertRaises(ValueError):
            compare(self.doc, self.blob, 'no-such-clip', .2, .8)


if __name__ == '__main__':
    unittest.main(verbosity=2)
