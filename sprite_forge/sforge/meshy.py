"""Meshy API client (v11.41): text / image to 3D, rigging, animation and Text to Motion.

The same calls the Meshy MCP server (`@meshy-ai/meshy-mcp-server`) makes, without needing that server: Sprite Forge
talks to https://api.meshy.ai directly, so it works from the CLI, the Studio and a cloud session alike.

Key: the MESHY_API_KEY environment variable, or the first line of ~/.config/meshy/key (chmod 600). Never put the key
in the repo, a pack or a build folder.

Credits (Meshy's pricing page, Nov 2026): Text to Motion 3 (swift, BVH) or 10 (prime, FBX); rigging 5; animation 3
per action; text / image to 3D 20 mesh-only, 30 textured; refine 10. Status checks, the animation library and the
balance are free. Results are kept by Meshy for 3 days: download them straight away (this module does).

Ownership: paid-plan output belongs to the account holder; free-plan output is CC BY 4.0 (see LIBRARY_LICENSING.md).
"""
from __future__ import annotations

import json
import os
import time
import urllib.error
import urllib.request

BASE = "https://api.meshy.ai"
DONE = ("SUCCEEDED", "FAILED", "CANCELED")
COST = {"motion_swift": 3, "motion_prime": 10, "rig": 5, "animate": 3, "mesh": 20, "textured": 30, "refine": 10,
        "retexture": 10, "retexture_8k": 15}
KEY_FILE = os.path.join(os.path.expanduser("~"), ".config", "meshy", "key")


class MeshyError(RuntimeError):
    pass


def api_key(required=True):
    k = os.environ.get("MESHY_API_KEY", "").strip()
    if not k and os.path.isfile(KEY_FILE):
        with open(KEY_FILE, encoding="utf-8") as f:
            k = f.readline().strip()
    if not k and required:
        raise MeshyError("no Meshy API key: set MESHY_API_KEY or write it to %s" % KEY_FILE)
    return k


class Client:
    """Thin REST client. `transport(method, url, body, headers) -> (status, bytes)` can be swapped for tests."""

    def __init__(self, key=None, base=BASE, transport=None, poll_s=5.0, sleep=time.sleep):
        self.key = key if key is not None else api_key()
        self.base = base.rstrip("/")
        self.transport = transport or _urllib_transport
        self.poll_s = poll_s
        self.sleep = sleep

    # -- plumbing ---------------------------------------------------------------------------------------
    def call(self, method, path, body=None):
        hdr = {"Authorization": "Bearer " + self.key, "Content-Type": "application/json"}
        status, data = self.transport(method, self.base + path, json.dumps(body).encode() if body is not None else None, hdr)
        if status >= 400:
            msg = data.decode("utf-8", "replace")[:300]
            hint = {401: "the API key is wrong", 402: "not enough credits, or a free plan", 429: "rate limited - try later"}.get(status, "")
            raise MeshyError("Meshy %s %s -> %d %s %s" % (method, path, status, hint, msg))
        return json.loads(data or b"{}")

    def wait(self, kind, task_id, log=None, timeout_s=1800):
        t0 = time.time()
        last = None
        while True:
            t = self.call("GET", "%s/%s" % (kind, task_id))
            if log and (t.get("status"), t.get("progress")) != last:
                last = (t.get("status"), t.get("progress"))
                log("  %s %s %s%%" % (task_id[:8], t.get("status"), t.get("progress")))
            if t.get("status") in DONE:
                if t["status"] != "SUCCEEDED":
                    raise MeshyError("task %s %s: %s" % (task_id, t["status"], t.get("task_error")))
                return t
            if time.time() - t0 > timeout_s:
                raise MeshyError("task %s still %s after %ds" % (task_id, t.get("status"), timeout_s))
            self.sleep(self.poll_s)

    def download(self, url, dst):
        status, data = self.transport("GET", url, None, {})
        if status >= 400:
            raise MeshyError("download %d: %s" % (status, url[:80]))
        os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(data)
        return dst

    # -- free -------------------------------------------------------------------------------------------
    def balance(self):
        return self.call("GET", "/openapi/v1/balance")

    def animation_library(self, search=None, page_size=100):
        out, page = [], 1
        while True:
            q = "?page_size=%d&page_num=%d" % (page_size, page) + ("&search=" + urllib.request.quote(search) if search else "")
            items = self.call("GET", "/openapi/v1/animations/library" + q)
            if isinstance(items, dict):
                items = items.get("result") or items.get("data") or []
            out += items
            if len(items) < page_size:
                return out
            page += 1

    # -- paid -------------------------------------------------------------------------------------------
    def text_to_motion(self, prompt, duration, mode="swift", log=None):
        if not 2 <= duration <= 10 or abs(duration * 2 - round(duration * 2)) > 1e-6:
            raise MeshyError("duration must be 2-10 s in 0.5 s steps, got %s" % duration)
        if len(prompt) > 400:
            raise MeshyError("motion prompt is %d characters; Meshy allows 400" % len(prompt))
        tid = self.call("POST", "/openapi/v1/text-to-motion", {"prompt": prompt, "mode": mode, "duration": duration})["result"]
        return self.wait("/openapi/v1/text-to-motion", tid, log)

    def text_to_3d(self, prompt, texture_prompt=None, pose_mode="t-pose", log=None, refine_extra=None, **extra):
        p = "/openapi/v2/text-to-3d"
        pre = dict(dict(mode="preview", prompt=prompt, ai_model="latest", target_formats=["glb", "fbx"]), **extra)
        if pose_mode:                                   # a prop (a boot) has no pose: the key is left out
            pre["pose_mode"] = pose_mode
        pid = self.call("POST", p, pre)["result"]
        prev = self.wait(p, pid, log)
        ref = dict(dict(mode="refine", preview_task_id=pid, enable_pbr=True, target_formats=["glb", "fbx"]), **(refine_extra or {}))
        if texture_prompt:
            ref["texture_prompt"] = texture_prompt
        rid = self.call("POST", p, ref)["result"]
        t = self.wait(p, rid, log)
        t["preview"] = prev                             # its credits count too (preview 20 + refine 10)
        return t

    def image_to_3d(self, image_url, pose_mode="t-pose", log=None, **extra):
        p = "/openapi/v1/image-to-3d"
        body = dict(image_url=image_url, pose_mode=pose_mode, should_texture=True, enable_pbr=True,
                    target_formats=["glb", "fbx"], **extra)
        return self.wait(p, self.call("POST", p, body)["result"], log)

    def rig(self, input_task_id=None, model_url=None, height_m=1.8, skeleton="mixamo", log=None, fingers=False):
        body = dict(height_meters=height_m, skeleton_template=skeleton, animation_type="biped")
        if fingers:
            body["include_fingers"] = True
        body["input_task_id" if input_task_id else "model_url"] = input_task_id or model_url
        p = "/openapi/v1/rigging"
        return self.wait(p, self.call("POST", p, body)["result"], log)

    def retexture(self, body, log=None):
        """POST /openapi/v1/retexture with a body from retexture_body(); waits; returns the task (texture_urls)."""
        p = "/openapi/v1/retexture"
        return self.wait(p, self.call("POST", p, body)["result"], log)

    def animate(self, rig_task_id, action_id=None, motion_task_id=None, fps=30, log=None):
        body = dict(rig_task_id=rig_task_id, post_process=dict(operation_type="change_fps", fps=fps))
        if motion_task_id:
            body["motion_task_id"] = motion_task_id
        else:
            body["action_id"] = int(action_id)
        p = "/openapi/v1/animations"
        return self.wait(p, self.call("POST", p, body)["result"], log)


def retexture_cost(resolution):
    """Meshy's price for one Retexture request: 10 credits at 2k / 4k, 15 at 8k (pricing page, Nov 2026)."""
    return COST["retexture_8k"] if str(resolution).lower() == "8k" else COST["retexture"]


def retexture_body(model_url, prompt, resolution="2k", ai_model="latest", original_uv=True, pbr=True):
    """The request #546 specifies: our own mesh and UVs in, PBR maps out (base colour, metallic, roughness, normal)."""
    if resolution not in ("2k", "4k", "8k"):
        raise MeshyError("texture resolution must be 2k, 4k or 8k, got %r" % resolution)
    if not prompt or len(prompt) > 800:
        raise MeshyError("text_style_prompt must be 1-800 characters, got %d" % len(prompt or ""))
    body = {"model_url": model_url, "text_style_prompt": prompt, "enable_original_uv": bool(original_uv),
            "enable_pbr": bool(pbr), "texture_resolution": resolution, "ai_model": ai_model, "target_formats": ["glb"]}
    if ai_model == "meshy-6":
        body["remove_lighting"] = True                      # only honoured by meshy-6 at 2k / 4k
    return body


def glb_data_uri(V, F, UV, N=None, name="part"):
    """A static mesh as a GLB data URI (positions, normals, UV0, triangles; one plain material) - what Retexture
    needs, at most 100 MB as a data URI."""
    import base64
    import struct
    import numpy as np
    V = np.asarray(V, np.float32); UV = np.asarray(UV, np.float32); F = np.asarray(F, np.uint32)
    if N is None:
        N = np.zeros_like(V)
        tri = V[F]
        fn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
        for k in range(3):
            np.add.at(N, F[:, k], fn)
        N /= np.maximum(1e-12, np.linalg.norm(N, axis=1, keepdims=True))
    N = np.asarray(N, np.float32)
    blobs = [V.tobytes(), N.tobytes(), UV.tobytes(), F.tobytes()]
    views, off = [], 0
    bin_ = b""
    for b, tgt in zip(blobs, (34962, 34962, 34962, 34963)):
        pad = (-len(bin_)) % 4
        bin_ += b"\0" * pad
        views.append({"buffer": 0, "byteOffset": len(bin_), "byteLength": len(b), "target": tgt})
        bin_ += b
    bin_ += b"\0" * ((-len(bin_)) % 4)
    j = {"asset": {"version": "2.0", "generator": "sprite_forge meshy retexture"},
         "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": name}],
         "materials": [{"name": name, "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.8, 1], "metallicFactor": 0,
                                                               "roughnessFactor": 0.8}}],
         "meshes": [{"name": name, "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                                   "indices": 3, "material": 0}]}],
         "buffers": [{"byteLength": len(bin_)}], "bufferViews": views,
         "accessors": [
             {"bufferView": 0, "componentType": 5126, "count": len(V), "type": "VEC3",
              "min": V.min(0).tolist(), "max": V.max(0).tolist()},
             {"bufferView": 1, "componentType": 5126, "count": len(N), "type": "VEC3"},
             {"bufferView": 2, "componentType": 5126, "count": len(UV), "type": "VEC2"},
             {"bufferView": 3, "componentType": 5125, "count": int(F.size), "type": "SCALAR"}]}
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * ((-len(js)) % 4)
    glb = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bin_))
    glb += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(bin_), 0x004E4942) + bin_
    if len(glb) > 100 * 1024 * 1024 * 3 // 4:
        raise MeshyError("part is %.1f MB; a data URI allows 100 MB (base64)" % (len(glb) / 1e6))
    return "data:application/octet-stream;base64," + base64.b64encode(glb).decode(), glb


def _urllib_transport(method, url, body, headers):
    r = urllib.request.Request(url, method=method, data=body, headers=headers)
    try:
        with urllib.request.urlopen(r, timeout=120) as f:
            return f.status, f.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()
