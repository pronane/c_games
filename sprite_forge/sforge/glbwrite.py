"""A small GLB writer for skinned game meshes (numpy only)."""
from __future__ import annotations

import json
import struct

import numpy as np


def pack_weights(W):
    top = np.argsort(-W, 1, kind="stable")[:, :4]
    w = np.take_along_axis(W, top, 1)
    w /= np.maximum(w.sum(1, keepdims=True), 1e-9)
    q = np.floor(w * 255).astype(int)
    q[:, 0] += 255 - q.sum(1)
    top[q == 0] = 0
    return top.astype(np.uint8), q.astype(np.uint8)


class Glb:
    """A small GLB writer: buffers, accessors and one skinned primitive per call."""

    def __init__(self):
        self.bin, self.views, self.acc = bytearray(), [], []

    def view(self, raw, target=None):
        self.bin += b"\0" * (-len(self.bin) % 4)
        v = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(raw)}
        if target:
            v["target"] = target
        self.bin += raw
        self.views.append(v)
        return len(self.views) - 1

    def add(self, a, kind, target=None, norm=False, bounds=False):
        ct = {"float32": 5126, "uint8": 5121, "uint16": 5123}[a.dtype.name]
        o = {"bufferView": self.view(a.tobytes(), target), "componentType": ct, "count": len(a), "type": kind}
        if norm:
            o["normalized"] = True
        if bounds:
            o["min"], o["max"] = np.atleast_2d(a.min(0)).ravel().tolist(), np.atleast_2d(a.max(0)).ravel().tolist()
        self.acc.append(o)
        return len(self.acc) - 1

    def prim(self, p, mat, shade=None):
        assert len(p.V) < 65536
        J, Q = pack_weights(p.W)
        at = {"POSITION": self.add(p.V.astype(np.float32), "VEC3", 34962, bounds=True), "NORMAL": self.add(p.N.astype(np.float32), "VEC3", 34962),
              "TEXCOORD_0": self.add(p.UV.astype(np.float32), "VEC2", 34962), "JOINTS_0": self.add(J, "VEC4", 34962),
              "WEIGHTS_0": self.add(Q, "VEC4", 34962, norm=True)}
        if shade is not None:                                 # fold shading, a linear multiplier
            rgba = np.c_[np.repeat(np.clip(shade, 0, 1)[:, None], 3, 1), np.ones(len(shade))]
            at["COLOR_0"] = self.add((rgba * 255).round().astype(np.uint8), "VEC4", 34962, norm=True)
        return {"attributes": at, "indices": self.add(p.F.astype(np.uint16).ravel(), "SCALAR", 34963), "material": mat}

    def save(self, path, doc):
        self.bin += b"\0" * (-len(self.bin) % 4)
        doc = dict(doc, accessors=self.acc, bufferViews=self.views, buffers=[{"byteLength": len(self.bin)}])
        js = json.dumps(doc, separators=(",", ":")).encode()
        js += b" " * (-len(js) % 4)
        blob = struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(self.bin)) + struct.pack("<II", len(js), 0x4E4F534A) + js \
            + struct.pack("<II", len(self.bin), 0x004E4942) + bytes(self.bin)
        with open(path, "wb") as f:
            f.write(blob)
        return blob
