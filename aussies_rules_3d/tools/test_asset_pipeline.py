#!/usr/bin/env python3
"""Unit and regression tests for owned-motion and LOD asset builds (#500)."""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(ROOT)
sys.path[:0] = [os.path.join(REPO, "sprite_forge"), HERE]

from sforge import glbpack, motionlib  # noqa: E402
from afl_clip_meta import CLIP_META, OWNED_META  # noqa: E402
import ab_report  # noqa: E402
import build_afl_lods  # noqa: E402
import install_owned_motions as iom  # noqa: E402


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _copy_owned_sources(dst_dir: str) -> None:
    os.makedirs(dst_dir, exist_ok=True)
    for name in OWNED_META:
        shutil.copyfile(os.path.join(motionlib.OWNED, name + ".json"), os.path.join(dst_dir, name + ".json"))


def _write_glb_mutated(src: str, dst: str, mutator) -> None:
    j, buf = glbpack.read_glb(src)
    mutator(j)
    js = json.dumps(j, separators=(",", ":")).encode("utf-8")
    while len(js) % 4:
        js += b" "
    bpad = bytearray(buf)
    while len(bpad) % 4:
        bpad.append(0)
    total = 12 + 8 + len(js) + 8 + len(bpad)
    with open(dst, "wb") as fh:
        fh.write(b"glTF" + struct.pack("<II", 2, total))
        fh.write(struct.pack("<II", len(js), 0x4E4F534A))
        fh.write(js)
        fh.write(struct.pack("<II", len(bpad), 0x004E4942))
        fh.write(bpad)


class OwnedMotionAndLodPipelineTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="afl_pipe_test_")
        self.base_glb = os.path.join(self.tmp, "base.glb")
        shutil.copyfile(iom.DEFAULT_BASE_GLB, self.base_glb)
        self.base_sha = _sha256(self.base_glb)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_shipped_provenance_and_hashes_check_passes(self):
        rep = iom.verify_shipped_provenance()
        self.assertEqual(rep["checked"], len(OWNED_META))
        self.assertEqual(rep["joints"], 52)
        self.assertEqual(rep["total_clips"], len(CLIP_META))

    def test_deterministic_rebuild_roundtrip_and_no_accidental_install(self):
        out1 = os.path.join(self.tmp, "out1", "owned.glb")
        prov1 = os.path.join(self.tmp, "out1", "prov.json")
        out2 = os.path.join(self.tmp, "out2", "owned.glb")
        prov2 = os.path.join(self.tmp, "out2", "prov.json")

        r1 = iom.build_owned_squad(
            base_glb=self.base_glb,
            source_dir=motionlib.OWNED,
            out_glb=out1,
            provenance_out=prov1,
            install=False,
            shipped_glb=self.base_glb,
            shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
        )
        r2 = iom.build_owned_squad(
            base_glb=self.base_glb,
            source_dir=motionlib.OWNED,
            out_glb=out2,
            provenance_out=prov2,
            install=False,
            shipped_glb=self.base_glb,
            shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
        )

        # Base GLB must remain byte-for-byte untouched without --install.
        self.assertEqual(_sha256(self.base_glb), self.base_sha)
        self.assertFalse(r1["installed"])
        self.assertEqual(_sha256(out1), _sha256(out2))
        self.assertEqual(_sha256(prov1), _sha256(prov2))
        self.assertEqual(r1["total_clips"], len(CLIP_META))

        prov_data = json.load(open(prov1, encoding="utf-8"))
        self.assertEqual(set(prov_data), set(OWNED_META))
        for name, entry in prov_data.items():
            self.assertRegex(entry["source_sha256"], r"^[0-9a-f]{64}$")
            self.assertEqual(entry["licence"]["redistribution"], "yes")
            self.assertEqual(entry["licence"]["spdx"], "LicenseRef-Owned-Meshy")
            if "meshy_source" in entry:
                self.assertRegex(entry["meshy_source_sha256"], r"^[0-9a-f]{64}$")

        # Round-trip check against built GLB + provenance.
        rt = iom.verify_shipped_provenance(glb_path=out1, provenance_path=prov1)
        self.assertEqual(rt["checked"], len(OWNED_META))

    def test_refuses_overwrite_shipped_path_without_install_flag(self):
        with self.assertRaisesRegex(ValueError, "--install"):
            iom.build_owned_squad(
                base_glb=self.base_glb,
                source_dir=motionlib.OWNED,
                out_glb=self.base_glb,
                provenance_out=os.path.join(self.tmp, "prov.json"),
                install=False,
                shipped_glb=self.base_glb,
                shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
            )
        self.assertEqual(_sha256(self.base_glb), self.base_sha)

    def test_missing_source_fails_cleanly_without_writing_output(self):
        src_dir = os.path.join(self.tmp, "owned_missing")
        _copy_owned_sources(src_dir)
        os.remove(os.path.join(src_dir, "mz_aussie_bounce.json"))

        out_glb = os.path.join(self.tmp, "cand.glb")
        prov_out = os.path.join(self.tmp, "prov.json")
        with self.assertRaises(FileNotFoundError):
            iom.build_owned_squad(
                base_glb=self.base_glb,
                source_dir=src_dir,
                out_glb=out_glb,
                provenance_out=prov_out,
                install=False,
                shipped_glb=self.base_glb,
                shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
            )
        self.assertFalse(os.path.exists(out_glb))
        self.assertFalse(os.path.exists(prov_out))

    def test_unverified_licence_and_nonfinite_keys_rejected(self):
        src_dir = os.path.join(self.tmp, "owned_bad_lic")
        _copy_owned_sources(src_dir)
        bad_path = os.path.join(src_dir, "mz_aussie_bounce.json")
        rec = json.load(open(bad_path, encoding="utf-8"))
        rec["licence"]["redistribution"] = "no"
        json.dump(rec, open(bad_path, "w", encoding="utf-8"))

        out_glb = os.path.join(self.tmp, "cand_lic.glb")
        with self.assertRaisesRegex(ValueError, "licence"):
            iom.build_owned_squad(
                base_glb=self.base_glb,
                source_dir=src_dir,
                out_glb=out_glb,
                provenance_out=os.path.join(self.tmp, "prov_lic.json"),
                install=False,
                shipped_glb=self.base_glb,
                shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
            )
        self.assertFalse(os.path.exists(out_glb))

        # Now restore redistribution and inject NaN into a keyframe.
        rec["licence"]["redistribution"] = "yes"
        rec["keys"][0][1]["pelvis"] = [float("nan"), 0.0, 0.0]
        with open(bad_path, "w", encoding="utf-8") as fh:
            fh.write(json.dumps(rec))  # allow_nan=True writes NaN JSON token
        with self.assertRaisesRegex(ValueError, "non-finite"):
            iom.build_owned_squad(
                base_glb=self.base_glb,
                source_dir=src_dir,
                out_glb=out_glb,
                provenance_out=os.path.join(self.tmp, "prov_nan.json"),
                install=False,
                shipped_glb=self.base_glb,
                shipped_prov=os.path.join(self.tmp, "shipped_prov.json"),
            )
        self.assertFalse(os.path.exists(out_glb))

    def test_lod_preserves_dynamic_runtime_clip_set_and_rejects_dropped_clip(self):
        lod_glb = os.path.join(self.tmp, "lod.glb")
        uvfix = os.path.join(self.tmp, "uvfix.glb")
        lod_rep = os.path.join(self.tmp, "lod_report.json")
        # Bake single look (v0_) so the regression test completes quickly while exercising
        # inject_uv -> skinlod -> replace_parts -> strip_untextured_uvs -> add_bufferview_targets -> verify_lod_clips.
        rep = build_afl_lods.bake_lods(
            glb_path=self.base_glb,
            out_path=lod_glb,
            manifest_path=iom.DEFAULT_MANIFEST,
            prefixes=["v0_"],
            report_path=lod_rep,
            uvfix_path=uvfix,
        )
        manifest = json.load(open(iom.DEFAULT_MANIFEST, encoding="utf-8"))
        self.assertEqual(rep["clips_count"], len(CLIP_META))
        self.assertEqual(rep["required_runtime_clips"], len(manifest["clips"]))
        self.assertTrue(rep["all_clips_finite"])

        ab_ok = ab_report.evaluate(self.base_glb, lod_glb, manifest_path=iom.DEFAULT_MANIFEST)
        self.assertEqual(ab_ok["failures"], [])

        # Refusing to overwrite shipped GLB in build_afl_lods.
        with self.assertRaisesRegex(ValueError, "overwrite"):
            build_afl_lods.bake_lods(glb_path=self.base_glb, out_path=self.base_glb, prefixes=["v0_"])

        # Dropping a required runtime clip must fail both verify_lod_clips and ab_report.
        dropped_glb = os.path.join(self.tmp, "lod_dropped_clip.glb")
        _write_glb_mutated(
            lod_glb,
            dropped_glb,
            lambda doc: doc.__setitem__(
                "animations", [a for a in doc["animations"] if a.get("name") != "mz_aussie_bounce"]
            ),
        )
        with self.assertRaises(AssertionError):
            build_afl_lods.verify_lod_clips(self.base_glb, dropped_glb, manifest_path=iom.DEFAULT_MANIFEST)
        ab_bad = ab_report.evaluate(self.base_glb, dropped_glb, manifest_path=iom.DEFAULT_MANIFEST)
        self.assertTrue(any("mz_aussie_bounce" in f for f in ab_bad["failures"]))

        # Dropping a base mesh part must fail ab_report.
        dropped_part_glb = os.path.join(self.tmp, "lod_dropped_part.glb")
        _write_glb_mutated(
            lod_glb,
            dropped_part_glb,
            lambda doc: doc.__setitem__(
                "nodes", [n for n in doc["nodes"] if n.get("name") != "v0_jersey"]
            ),
        )
        ab_part = ab_report.evaluate(self.base_glb, dropped_part_glb, manifest_path=iom.DEFAULT_MANIFEST)
        self.assertTrue(any("v0_jersey" in f for f in ab_part["failures"]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
