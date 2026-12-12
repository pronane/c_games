#!/usr/bin/env python3
"""Rewrite an LMM1 file's JSON header (weights untouched): adds feature_norm from a dataset npz.

    python3 Tools/lmm/set_header.py Data/models/lmm_v2.bin --data /tmp/lmm_data.npz
"""
import argparse, json, struct
import numpy as np

ap = argparse.ArgumentParser(); ap.add_argument("bin"); ap.add_argument("--data", default="/tmp/lmm_data.npz")
a = ap.parse_args()
b = open(a.bin, "rb").read()
assert b[:4] == b"LMM1"
hl = struct.unpack("<I", b[4:8])[0]
h = json.loads(b[8:8 + hl]); w = b[8 + hl:]
D = np.load(a.data)
h["feature_norm"] = {"mean": D["feat_mean"].tolist(), "std": D["feat_std"].tolist(), "scale": D["feat_w"].tolist()}
nh = json.dumps(h, separators=(",", ":")).encode()
open(a.bin, "wb").write(b"LMM1" + struct.pack("<I", len(nh)) + nh + w)
print("header", hl, "->", len(nh), "bytes")
