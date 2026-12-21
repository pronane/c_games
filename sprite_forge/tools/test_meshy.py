#!/usr/bin/env python3
"""v11.41: Meshy integration - client, Text to Motion -> library -> pack, the Meshy skeleton, the shipped clips.

    python tools/test_meshy.py

No network and no credits: a fake Meshy answers the API and serves a BVH made on Meshy's own 77-joint skeleton
(Spine1/Spine2/Chest/Neck1/Neck2, {S}Leg = thigh, {S}Shin = shin). The shipped motion_library_owned/ clips are
checked too, when they are there.
"""
from __future__ import annotations
import glob
import json
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))
from sforge import bonemap as BM, meshy as MZ, meshy_cli as MC, motionlib  # noqa: E402

passed = failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok: passed += 1; print("  PASS  " + name)
    else: failed += 1; print("  FAIL  " + name + ("  " + str(detail) if detail else ""))


MESHY_BONES = ("Root Hips Spine1 Spine2 Chest Neck1 Neck2 Head HeadEnd Jaw LeftEye RightEye LeftShoulder LeftArm "
               "LeftForeArm LeftHand LeftHandThumb1 LeftHandIndex1 RightShoulder RightArm RightForeArm RightHand "
               "RightHandThumb1 RightHandIndex1 LeftLeg LeftShin LeftFoot LeftToeBase LeftToeEnd RightLeg RightShin "
               "RightFoot RightToeBase RightToeEnd").split()

# -- 1-3: the Meshy skeleton ------------------------------------------------------------------------------------
conv, m, sc = BM.detect_convention(MESHY_BONES)
check("Meshy BVH skeleton detected as meshy", conv == "meshy", "%s %s" % (conv, sc))
check("{S}Leg is the thigh and {S}Shin the shin (Mixamo would read {S}Leg as the shin)",
      m.get("thigh_L") == "LeftLeg" and m.get("shin_L") == "LeftShin" and m.get("thigh_R") == "RightLeg", m)
MIXAMO = ["mixamorig:" + b for b in "Hips Spine Spine1 Spine2 Neck Head LeftShoulder LeftArm LeftForeArm LeftHand "
          "RightShoulder RightArm RightForeArm RightHand LeftUpLeg LeftLeg LeftFoot LeftToeBase RightUpLeg RightLeg "
          "RightFoot RightToeBase".split()]
mc, mm, _ = BM.detect_convention(MIXAMO)
check("a Mixamo rig (Meshy's rigging output with skeleton_template=mixamo) is still Mixamo", mc == "mixamo" and mm.get("shin_L") == "mixamorig:LeftLeg")


# -- a BVH on the Meshy skeleton: a figure standing, then swinging the right leg forward ---------------------------
def meshy_bvh(frames=60):
    import math
    off = {"Root": (0, 0, 0), "Hips": (0, 100, 0), "Spine1": (0, 5, 0), "Spine2": (0, 7, 0), "Chest": (0, 7.5, 0),
           "Neck1": (0, 26, 0), "Neck2": (0, 7.7, 0), "Head": (0, 6, 2), "HeadEnd": (0, 16, 0),
           "LeftShoulder": (2, 23, 5), "LeftArm": (15, 0, -5), "LeftForeArm": (28, 0, 0), "LeftHand": (27, 0, 0),
           "RightShoulder": (-2, 23, 5), "RightArm": (-15, 0, -5), "RightForeArm": (-28, 0, 0), "RightHand": (-27, 0, 0),
           "LeftLeg": (9, -5, 0), "LeftShin": (0, -45, 0), "LeftFoot": (0, -43, 0), "LeftToeBase": (0, -6, 12),
           "RightLeg": (-9, -5, 0), "RightShin": (0, -45, 0), "RightFoot": (0, -43, 0), "RightToeBase": (0, -6, 12)}
    tree = {"Root": ["Hips"], "Hips": ["Spine1", "LeftLeg", "RightLeg"], "Spine1": ["Spine2"], "Spine2": ["Chest"],
            "Chest": ["Neck1", "LeftShoulder", "RightShoulder"], "Neck1": ["Neck2"], "Neck2": ["Head"], "Head": ["HeadEnd"],
            "LeftShoulder": ["LeftArm"], "LeftArm": ["LeftForeArm"], "LeftForeArm": ["LeftHand"],
            "RightShoulder": ["RightArm"], "RightArm": ["RightForeArm"], "RightForeArm": ["RightHand"],
            "LeftLeg": ["LeftShin"], "LeftShin": ["LeftFoot"], "LeftFoot": ["LeftToeBase"],
            "RightLeg": ["RightShin"], "RightShin": ["RightFoot"], "RightFoot": ["RightToeBase"]}
    order, lines = [], ["HIERARCHY"]

    def emit(j, d):
        order.append(j)
        ind = "  " * d
        lines.append("%s%s %s" % (ind, "ROOT" if j == "Root" else "JOINT", j))
        lines.append(ind + "{")
        lines.append(ind + "  OFFSET %g %g %g" % off[j])
        six = j in ("Root", "Hips")
        lines.append(ind + "  CHANNELS %s" % ("6 Xposition Yposition Zposition Zrotation Yrotation Xrotation" if six
                                              else "3 Zrotation Yrotation Xrotation"))
        for c in tree.get(j, []):
            emit(c, d + 1)
        if not tree.get(j):
            lines.append(ind + "  End Site")
            lines.append(ind + "  {")
            lines.append(ind + "    OFFSET 0 -5 0")
            lines.append(ind + "  }")
        lines.append(ind + "}")
    emit("Root", 0)
    lines += ["MOTION", "Frames: %d" % frames, "Frame Time: 0.0333333"]
    for f in range(frames):
        ph = f / (frames - 1)
        swing = -70 * math.sin(math.pi * min(1, max(0, (ph - 0.3) / 0.4)))   # right thigh forward (rotation about X)
        vals = []
        for j in order:
            if j in ("Root", "Hips"):
                vals += [0, 0, 0, 0, 0, 0]
            elif j == "RightLeg":
                vals += [0, 0, swing]
            elif j == "LeftArm":
                vals += [-75, 0, 0]
            elif j == "RightArm":
                vals += [75, 0, 0]
            else:
                vals += [0, 0, 0]
        lines.append(" ".join("%.4f" % v for v in vals))
    return "\n".join(lines) + "\n"


# -- a fake Meshy ------------------------------------------------------------------------------------------------
class FakeMeshy:
    def __init__(self, balance=500):
        self.calls, self.bal, self.n = [], balance, 0

    def __call__(self, method, url, body, headers):
        self.calls.append((method, url, json.loads(body) if body else None, headers.get("Authorization")))
        if url.endswith("/openapi/v1/balance"):
            return 200, json.dumps({"balance": self.bal}).encode()
        if method == "POST" and url.endswith("/text-to-motion"):
            self.n += 1
            self.bal -= 3
            return 200, json.dumps({"result": "task-%d" % self.n}).encode()
        if method == "GET" and "/text-to-motion/task-" in url:
            return 200, json.dumps({"id": url.rsplit("/", 1)[1], "status": "SUCCEEDED", "progress": 100, "consumed_credits": 3,
                                    "result": {"motion_url": "https://assets.example/m.bvh", "motion_format": "bvh"}}).encode()
        if url == "https://assets.example/m.bvh":
            return 200, meshy_bvh().encode()
        return 404, b'{"message":"not found"}'


fake = FakeMeshy()
cl = MZ.Client(key="msy_test", transport=fake, sleep=lambda s: None)

SMPL = ("Pelvis L_Hip R_Hip Spine1 L_Knee R_Knee Spine2 L_Ankle R_Ankle Spine3 L_Foot R_Foot Neck L_Collar R_Collar "
        "Head L_Shoulder R_Shoulder L_Elbow R_Elbow L_Wrist R_Wrist").split()
sc_, sm_, _ = BM.detect_convention(SMPL)
check("Meshy prime's SMPL-H skeleton: L_Hip is the thigh, L_Knee the shin, L_Collar the shoulder",
      sc_ == "smpl" and sm_.get("thigh_L") == "L_Hip" and sm_.get("shin_L") == "L_Knee" and sm_.get("foot_L") == "L_Ankle"
      and sm_.get("upperarm_L") == "L_Shoulder" and sm_.get("shoulder_L") == "L_Collar", (sc_, sm_))
rec = json.load(open(os.path.join(motionlib.OWNED, "mz_soccer_long_throw.json"))) if os.path.isfile(
    os.path.join(motionlib.OWNED, "mz_soccer_long_throw.json")) else None
if rec:
    ev = MC.clip_events(rec, "Set piece", "long_throw")
    check("clip_events: an overhead throw releases with the hands above the head, not on the lift", 0.35 < ev["ball_contact"] < 0.65, ev)

# v11.43: prime takes - the root's ground travel is capped (the pose is kept); a failing prime take keeps the swift clip
fast = {"name": "x", "duration": 1.0, "keys": [[i / 10.0, {"pos": [0.0, 3.0 * i], "hips": [0, 0, 0]}] for i in range(11)]}
f = MC.cap_travel(fast)
v = (fast["keys"][1][1]["pos"][1] - fast["keys"][0][1]["pos"][1]) / 0.1
check("prime travel cap: a 30 m/s take is scaled to 8 m/s and the original is recorded",
      abs(v - 8.0) < 1e-6 and fast["meshy"]["travel"]["peak_ms"] == 30.0 and abs(f - 8 / 30) < 1e-6, (v, fast.get("meshy")))
slow = {"keys": [[0, {"pos": [0, 0]}], [1, {"pos": [0, 2]}]], "duration": 1.0}
check("prime travel cap: a take under 8 m/s is left alone", MC.cap_travel(slow) == 1.0 and slow["keys"][1][1]["pos"] == [0, 2])
jump = {"keys": [[i / 4.0, {"lift": l}] for i, l in enumerate((0.0, 0.5, 1.2, 0.4, 0.0))]}
f = MC.cap_lift(jump)
lifts = [k[1]["lift"] for k in jump["keys"]]
check("prime jump cap: a 1.2 m leap is scaled to 0.8 m, standing frames stay on the ground, a normal jump is left alone",
      abs(max(lifts) - 0.8) < 1e-9 and lifts[0] == 0.0 and lifts[-1] == 0.0
      and MC.cap_lift({"keys": [[0, {"lift": 0.0}], [1, {"lift": 0.6}]]}) == 1.0, lifts)
from sforge import librarybuild as LB
import numpy as np
class _R:
    nb, meta, bind = 2, {"hips_index": 0}, np.array([np.eye(4), np.eye(4)])
_ctx = LB.LibContext.__new__(LB.LibContext)
if _ctx is not None:
    _ctx.rig = _R(); _ctx.rig.bind[1, 1, 3] = 1.7
    Ws = [np.array([np.eye(4), np.eye(4)]) for _ in range(3)]
    for i, W in enumerate(Ws):
        W[:, 2, 3] += 2.0 * i
    out = _ctx.in_place(Ws)
    short = _ctx.in_place([np.array([np.eye(4)] * 2), np.array([np.eye(4)] * 2)])
    check("library rigs draw a travelling move in place (hips over the anchor), like the mannequin",
          all(abs(W[0, 2, 3]) < 1e-9 for W in out), [W[0, 2, 3] for W in out])
tmpd = tempfile.mkdtemp(prefix="meshy_prime_")
json.dump({"name": "mz_t_x", "keys": [], "keep": True}, open(os.path.join(tmpd, "mz_t_x.json"), "w"))
bad_src = os.path.join(tmpd, "broken.fbx"); open(bad_src, "wb").write(b"not an fbx")
r_, b_ = MC.import_prime_safely(bad_src, "mz_t_x", {"prompt": "p"}, tmpd, "t", "x")
check("a prime take that does not import leaves the existing clip untouched",
      r_ is None and b_ and json.load(open(os.path.join(tmpd, "mz_t_x.json"))).get("keep") is True, (r_, b_))
shutil.rmtree(tmpd, ignore_errors=True)

# -- 4-5: client ---------------------------------------------------------------------------------------------------
check("balance is read with the bearer key", cl.balance()["balance"] == 500 and fake.calls[-1][3] == "Bearer msy_test")
errs = []
for bad in ((5, "x" * 401), (1.5, "ok"), (10.5, "ok"), (2.25, "ok")):
    try:
        cl.text_to_motion(bad[1], bad[0]); errs.append(False)
    except MZ.MeshyError:
        errs.append(True)
check("bad durations and over-long prompts are refused before any credit is spent",
      all(errs) and not any(c[0] == "POST" for c in fake.calls), errs)

# -- 6-10: motion -> owned library -> pack -------------------------------------------------------------------------
tmp = tempfile.mkdtemp(prefix="meshy_test_")
try:
    pdir, gdir, out = os.path.join(tmp, "prompts"), os.path.join(tmp, "packs"), os.path.join(tmp, "owned")
    os.makedirs(pdir); os.makedirs(gdir)
    json.dump({"pack": "testpack", "mode": "swift", "clip_prefix": "mz_test_", "moves": {
        "shoot_point": {"duration": 2.0, "loop": False, "prompt": "a player kicks the ball high over the bar"},
        "hand_pass": {"duration": 2.0, "loop": False, "prompt": "a player punches the ball off the open palm"}}},
        open(os.path.join(pdir, "testpack.json"), "w"))
    json.dump({"name": "testpack", "moves": [{"name": "shoot_point", "library": "kick", "prefer": ["old_kick"]},
                                             {"name": "hand_pass", "library": "pass"}, {"name": "idle", "library": "idle"}]},
              open(os.path.join(gdir, "testpack.json"), "w"))
    base = ["motion", "--pack", "testpack", "--prompts", pdir, "--packs-dir", gdir, "--out", out]
    logs = []
    MC.main(base + ["--dry-run"], client=MZ.Client(key="x", transport=fake, sleep=lambda s: None))
    check("--dry-run spends nothing", not any(c[0] == "POST" for c in fake.calls))
    try:
        MC.main(base + ["--max-credits", "5"], client=cl); over = False
    except SystemExit:
        over = True
    check("--max-credits stops a run that would cost more (2 moves x 3 > 5)", over and not any(c[0] == "POST" for c in fake.calls))
    MC.main(base, client=cl)
    recs = sorted(glob.glob(os.path.join(out, "mz_test_*.json")))
    src = sorted(glob.glob(os.path.join(out, "src", "meshy", "testpack", "*.bvh")))
    check("each move is generated, its BVH kept and imported as mz_test_<move>", len(recs) == 2 and len(src) == 2,
          (recs, src))
    rec = json.load(open(os.path.join(out, "mz_test_shoot_point.json")))
    lic = rec.get("licence", {})
    check("clips carry the owned-Meshy licence (redistributable, not CC0) and the prompt",
          lic.get("spdx") == "LicenseRef-Owned-Meshy" and lic.get("redistribution") == "yes" and "over the bar" in rec["meshy"]["prompt"], lic)
    from sforge import rig
    import numpy as np
    w0 = rig.evaluate(rec["keys"][0][1]).world
    knees = [w0["shin_L"][1, 3], w0["shin_R"][1, 3]]
    hips_y = w0["hips"][1, 3]
    check("imported legs are the right way up: knees half-way between hips and feet",
          all(0.3 * hips_y < k < 0.75 * hips_y for k in knees), (hips_y, knees))
    pk = json.load(open(os.path.join(gdir, "testpack.json")))
    pref = {mv["name"]: mv.get("prefer") for mv in pk["moves"]}
    check("the pack prefers the new clips after its existing (human-derived) preferences",
          pref["shoot_point"] == ["old_kick", "mz_test_shoot_point"] and pref["hand_pass"] == ["mz_test_hand_pass"]
          and pref["idle"] is None, pref)
    n_posts = sum(c[0] == "POST" for c in fake.calls)
    MC.main(base, client=cl)
    check("a second run skips moves that already have a clip (no credits)", sum(c[0] == "POST" for c in fake.calls) == n_posts)
    MC.main(["import", "--pack", "testpack", "--prompts", pdir, "--packs-dir", gdir, "--out", out])
    check("meshy import re-imports from the saved BVH without the API", os.path.isfile(os.path.join(out, "mz_test_hand_pass.json"))
          and sum(c[0] == "POST" for c in fake.calls) == n_posts)
    spec = json.load(open(os.path.join(pdir, "testpack.json")))
    spec["moves"]["idle"] = {"reuse": "mz_test_hand_pass"}
    spec["moves"]["walk"] = {"reuse": "mz_missing_clip"}
    json.dump(spec, open(os.path.join(pdir, "testpack.json"), "w"))
    n_posts = sum(c[0] == "POST" for c in fake.calls)
    MC.main(base, client=cl)
    pref = {mv["name"]: mv.get("prefer") for mv in json.load(open(os.path.join(gdir, "testpack.json")))["moves"]}
    check("a {\"reuse\": CLIP} move is wired with no credits; a missing reuse clip is left out",
          pref["idle"] == ["mz_test_hand_pass"] and sum(c[0] == "POST" for c in fake.calls) == n_posts, pref)
    # -- a full catalogue: base pack + catalogue, also_packs wiring, coverage --------------------------------------
    json.dump({"pack": "testpack_full", "base": "testpack", "also_packs": ["testpack"], "mode": "swift",
               "clip_prefix": "mz_test_", "moves": {
                   "hand_pass": {"category": "Passing", "duration": 2.0, "loop": False, "library": "pass", "prompt": "x"},
                   "rabona": {"category": "Shooting", "duration": 2.5, "loop": False, "library": "kick",
                              "prompt": "a player strikes the ball with the right leg wrapped behind the left"},
                   "jockey": {"category": "Locomotion", "duration": 3.0, "loop": True, "library": "walk", "prompt": "a player shuffles"}}},
              open(os.path.join(pdir, "testpack_full.json"), "w"))
    MC.main(["pack", "--pack", "testpack_full", "--prompts", pdir, "--packs-dir", gdir])
    full = json.load(open(os.path.join(gdir, "testpack_full.json")))
    names = [mv["name"] for mv in full["moves"]]
    check("meshy pack: the base pack's moves first, then the catalogue's new ones by category (Locomotion before Shooting)",
          names[:3] == ["shoot_point", "hand_pass", "idle"] and names[3:] == ["jockey", "rabona"]
          and full["moves"][3]["loop"] and full["moves"][4]["events"]["ball_contact"] == 5, names)
    n_posts = sum(c[0] == "POST" for c in fake.calls)
    MC.main(["motion", "--pack", "testpack_full", "--prompts", pdir, "--packs-dir", gdir, "--out", out], client=cl)
    full = {mv["name"]: mv.get("prefer") for mv in json.load(open(os.path.join(gdir, "testpack_full.json")))["moves"]}
    core = {mv["name"]: mv.get("prefer") for mv in json.load(open(os.path.join(gdir, "testpack.json")))["moves"]}
    check("a catalogue generates only what is missing and wires the full pack and its also_packs",
          sum(c[0] == "POST" for c in fake.calls) == n_posts + 2 and full["rabona"] == ["mz_test_rabona"]
          and full["jockey"] == ["mz_test_jockey"] and "mz_test_hand_pass" in full["hand_pass"]
          and core.get("rabona") is None, (full, core))
    cov = MC.coverage(json.load(open(os.path.join(pdir, "testpack_full.json"))), gdir, out)
    check("meshy catalogue counts, per category, the moves with a Meshy clip",
          cov["Shooting"] == [1, 1, []] and cov["Locomotion"] == [1, 1, []] and cov["Game"][0] == 3, cov)
finally:
    shutil.rmtree(tmp, ignore_errors=True)

# -- 17-22: Retexture (#546) - our mesh and UVs in, PBR maps out, owned and licensed ----------------------------------
import base64, io
from PIL import Image as _Img


class FakeRetexture(FakeMeshy):
    def __call__(self, method, url, body, headers):
        if method == "POST" and url.endswith("/openapi/v1/retexture"):
            self.calls.append((method, url, json.loads(body), headers.get("Authorization")))
            self.bal -= 10
            return 200, json.dumps({"result": "rt-1"}).encode()
        if method == "GET" and url.endswith("/openapi/v1/retexture/rt-1"):
            self.calls.append((method, url, None, None))
            return 200, json.dumps({"id": "rt-1", "status": "SUCCEEDED", "progress": 100, "consumed_credits": 10,
                                    "texture_urls": [{m: "https://assets.example/%s.png" % m for m in MC.MAPS}]}).encode()
        if url.startswith("https://assets.example/") and url.endswith(".png"):
            b = io.BytesIO(); _Img.new("RGB", (64, 64), (128, 128, 255)).save(b, "PNG")
            return 200, b.getvalue()
        return super().__call__(method, url, body, headers)


V = [[0, 0, 0], [1, 0, 0], [0, 1, 0]]
uri, glb = MZ.glb_data_uri(V, [[0, 1, 2]], [[0, 0], [1, 0], [0, 1]], name="t")
raw = base64.b64decode(uri.split(",", 1)[1])
check("glb_data_uri: a data URI holding a valid GLB (magic, version 2, one mesh with TEXCOORD_0)",
      uri.startswith("data:application/octet-stream;base64,") and raw == glb and raw[:4] == b"glTF"
      and json.loads(raw[20:20 + int.from_bytes(raw[12:16], "little")])["meshes"][0]["primitives"][0]["attributes"].get("TEXCOORD_0") is not None)
body = MZ.retexture_body(uri, "plain woven polyester", "2k")
check("retexture body keeps our UVs, asks for PBR, never sends a style image",
      body["enable_original_uv"] is True and body["enable_pbr"] is True and body["texture_resolution"] == "2k"
      and "image_style_url" not in body and body["text_style_prompt"] == "plain woven polyester", body.keys())
check("retexture cost: 10 credits at 2k/4k, 15 at 8k", MZ.retexture_cost("2k") == 10 and MZ.retexture_cost("4k") == 10
      and MZ.retexture_cost("8k") == 15)
spec = MC.load_texture_prompts(MC.TEXTURE_PROMPTS) if hasattr(MC, "TEXTURE_PROMPTS") else \
    MC.load_texture_prompts(os.path.join(HERE, "game_packs", "meshy", "textures_soccer.json"))
bad_spec = json.loads(json.dumps(spec)); bad_spec["parts"]["jersey"]["prompt"] += " with the Adidas stripes"
def _refused(d):
    try:
        MC.check_texture_prompts(d)
        return ""
    except SystemExit as e:
        return str(e)
style_spec = json.loads(json.dumps(spec)); style_spec["parts"]["shorts"]["image_style_url"] = "https://example/fc25.png"
check("the prompt file passes its own rules; a real brand or a style image is refused",
      not _refused(spec) and "adidas" in _refused(bad_spec) and "image style" in _refused(style_spec))
PLAYER = os.path.join(HERE, "..", "arena-fc", "Data", "models", "soccer_player.glb")
if os.path.isfile(PLAYER):
    tmp = tempfile.mkdtemp(prefix="meshy_rt_")
    try:
        fr = FakeRetexture(balance=100)
        rc = MZ.Client(key="msy_test", transport=fr, sleep=lambda s: None)
        base = ["retexture", "--part", "jersey,socks", "--glb", PLAYER, "--out", tmp]
        logs = []
        MC.main(base + ["--dry-run"], client=rc, log=logs.append) if "log" in MC.main.__code__.co_varnames else MC.main(base + ["--dry-run"], client=rc)
        check("retexture --dry-run prices the run and spends nothing", not any(c[0] == "POST" for c in fr.calls))
        over = False
        try:
            MC.main(base + ["--max-credits", "15"], client=rc)
        except SystemExit as e:
            over = "max-credits" in str(e)
        check("retexture --max-credits stops a run that would cost more (2 x 10 > 15)", over and not any(c[0] == "POST" for c in fr.calls))
        MC.main(base, client=rc)
        prov = json.load(open(os.path.join(tmp, "jersey", "provenance.json")))
        sent = [c[2] for c in fr.calls if c[0] == "POST"]
        check("retexture sends our own jersey mesh with its UVs and saves every map",
              len(sent) == 2 and sent[0]["enable_original_uv"] and sent[0]["model_url"].startswith("data:")
              and all(os.path.isfile(os.path.join(tmp, "jersey", m + ".png")) for m in MC.MAPS), [c[1] for c in fr.calls])
        check("retexture provenance: owned licence, task, credits, prompt and the mesh hash",
              prov["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and prov["task_id"] == "rt-1" and prov["consumed_credits"] == 10
              and len(prov["mesh_sha256"]) == 64 and prov["prompt"] == spec["parts"]["jersey"]["prompt"] and prov["triangles"] > 100)
        n = sum(c[0] == "POST" for c in fr.calls)
        MC.main(base, client=rc)
        check("a second retexture run skips parts that already have maps (no credits)", sum(c[0] == "POST" for c in fr.calls) == n)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
shipped = sorted(glob.glob(os.path.join(MC.TEXTURES, "*", "provenance.json")) + glob.glob(os.path.join(MC.TEXTURES, "*", "*", "provenance.json")))
check("every shipped Meshy texture set is licensed LicenseRef-Owned-Meshy (%d sets)" % len(shipped),
      all(json.load(open(p))["licence"]["spdx"] == "LicenseRef-Owned-Meshy" for p in shipped))

# -- 23-25: props from Text to 3D (#546) -----------------------------------------------------------------------------
class FakeProp(FakeMeshy):
    def __call__(self, method, url, body, headers):
        if url.endswith("/openapi/v2/text-to-3d") and method == "POST":
            b = json.loads(body)
            self.calls.append((method, url, b, headers.get("Authorization")))
            self.bal -= 20 if b["mode"] == "preview" else 10
            return 200, json.dumps({"result": "pv-1" if b["mode"] == "preview" else "rf-1"}).encode()
        if "/openapi/v2/text-to-3d/" in url:
            tid = url.rsplit("/", 1)[1]
            done = {"id": tid, "status": "SUCCEEDED", "progress": 100, "consumed_credits": 20 if tid == "pv-1" else 10}
            if tid == "rf-1":
                done.update(model_urls={"glb": "https://assets.example/boot.glb"},
                            texture_urls=[{m: "https://assets.example/%s.png" % m for m in MC.MAPS}])
            return 200, json.dumps(done).encode()
        if url == "https://assets.example/boot.glb":
            return 200, MZ.glb_data_uri([[0, 0, 0], [1, 0, 0], [0, 1, 0]], [[0, 1, 2]], [[0, 0], [1, 0], [0, 1]])[1]
        if url.startswith("https://assets.example/") and url.endswith(".png"):
            b = io.BytesIO(); _Img.new("RGB", (8, 8), (200, 200, 200)).save(b, "PNG")
            return 200, b.getvalue()
        return super().__call__(method, url, body, headers)


tmp = tempfile.mkdtemp(prefix="meshy_prop_")
try:
    fp = FakeProp(balance=100)
    pc = MZ.Client(key="msy_test", transport=fp, sleep=lambda s: None)
    base = ["prop", "--name", "boot", "--out", tmp]
    MC.main(base + ["--dry-run"], client=pc)
    over = False
    try:
        MC.main(base + ["--max-credits", "20"], client=pc)
    except SystemExit as e:
        over = "max-credits" in str(e)
    check("prop: --dry-run and --max-credits spend nothing (preview 20 + refine 10 > 20)",
          over and not any(c[0] == "POST" for c in fp.calls))
    MC.main(base, client=pc)
    posts = [c[2] for c in fp.calls if c[0] == "POST"]
    pv = json.load(open(os.path.join(tmp, "boot", "provenance.json")))
    check("prop: no pose for a prop, remeshed to the polycount, PBR refine; provenance counts both stages",
          len(posts) == 2 and "pose_mode" not in posts[0] and posts[0]["should_remesh"] and posts[0]["target_polycount"] == 2200
          and posts[1]["enable_pbr"] and pv["consumed_credits"] == 30 and pv["licence"]["spdx"] == "LicenseRef-Owned-Meshy"
          and os.path.isfile(os.path.join(tmp, "boot", "model.glb")), (posts[0].keys(), pv.get("consumed_credits")))
finally:
    shutil.rmtree(tmp, ignore_errors=True)
pspec = json.load(open(os.path.join(HERE, "game_packs", "meshy", "props_soccer.json")))
shipped_props = glob.glob(os.path.join(MC.PROPS, "*", "provenance.json"))
check("the prop prompts pass the rules; every shipped prop is licensed and records its credits (%d)" % len(shipped_props),
      not _refused({"rules": pspec["rules"], "parts": {k: {"prompt": v["prompt"] + " " + v["texture_prompt"]} for k, v in pspec["props"].items()}})
      and all(json.load(open(p))["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and json.load(open(p))["consumed_credits"] > 0
              for p in shipped_props))


# -- heroes from Text to 3D + rigging (#830) --------------------------------------------------------------------------
class FakeHero(FakeProp):
    def __call__(self, method, url, body, headers):
        if url.endswith("/openapi/v1/rigging") and method == "POST":
            self.calls.append((method, url, json.loads(body), headers.get("Authorization")))
            self.bal -= 5
            return 200, json.dumps({"result": "rig-1"}).encode()
        if "/openapi/v1/rigging/" in url:
            return 200, json.dumps({"id": "rig-1", "status": "SUCCEEDED", "progress": 100, "consumed_credits": 5,
                                    "result": {"rigged_character_glb_url": "https://assets.example/boot.glb",
                                               "rigged_character_fbx_url": "https://assets.example/rig.fbx",
                                               "basic_animations": None}}).encode()
        if url == "https://assets.example/rig.fbx":
            return 200, b"Kaydara FBX Binary"
        return super().__call__(method, url, body, headers)


hspec = json.load(open(os.path.join(HERE, "game_packs", "meshy", "hero_hurling.json")))
check("hero prompts: every identity fits Meshy's 800 characters and the issue #830 prompt is kept verbatim",
      all(len(x) <= 800 for i in hspec["identities"] for x in MC.hero_prompts(hspec, i))
      and hspec["issue_prompt"].startswith("One full-body, original fictional adult Hurling player")
      and "does not resemble any real person" in MC.hero_prompts(hspec, "v0")[0])
gspec = json.load(open(os.path.join(HERE, "game_packs", "meshy", "hero_gaelic.json")))
check("gaelic hero prompts fit Meshy's 800 characters; the white jersey is flag-only in kit-clean (eye whites share it)",
      all(len(x) <= 800 for i in gspec["identities"] for x in MC.hero_prompts(gspec, i))
      and gspec["settings"]["kit_clean"]["jersey_white"]["inpaint"] is False)
tmp = tempfile.mkdtemp(prefix="meshy_hero_")
try:
    fh = FakeHero(balance=100)
    hc = MZ.Client(key="msy_test", transport=fh, sleep=lambda s: None)
    base = ["hero", "--sport", "hurling", "--identity", "v0", "--out", tmp]
    MC.main(base + ["--dry-run"], client=hc)
    refused = []
    for extra in (["--max-credits", "20", "--plan", "Pro"], []):
        try:
            MC.main(base + extra, client=hc)
        except SystemExit as e:
            refused.append(str(e))
    check("hero: --dry-run, --max-credits and a missing --plan spend nothing",
          len(refused) == 2 and "max-credits" in refused[0] and "--plan" in refused[1] and not any(c[0] == "POST" for c in fh.calls), refused)
    MC.main(base + ["--plan", "Pro"], client=hc)
    posts = [c[2] for c in fh.calls if c[0] == "POST"]
    pv = json.load(open(os.path.join(tmp, "v0", "provenance.json")))
    check("hero: A-pose quad 4k preview, 4k PBR refine, rig (no fingers on quads); provenance has task ids, prompts, settings, plan, files",
          len(posts) == 3 and posts[0]["pose_mode"] == "a-pose" and posts[0]["topology"] == "quad"
          and posts[0]["geometry_resolution"] == "4k" and posts[1]["texture_resolution"] == "4k" and posts[1]["enable_pbr"]
          and len(posts[1]["texture_prompt"]) <= 800 and posts[2]["input_task_id"] == "rf-1" and "include_fingers" not in posts[2]
          and pv["task_id"] == "rf-1" and pv["preview_task_id"] == "pv-1" and pv["rig_task_id"] == "rig-1"
          and pv["rig_status"] == "needs_inspection" and pv["consumed_credits"] == 35 and pv["licence"]["meshy_plan"] == "Pro"
          and pv["issue_prompt"] == hspec["issue_prompt"] and pv["no_real_likeness"]
          and {"model.glb", "rigged.glb", "rigged.fbx", "base_color.png", "normal.png", "roughness.png"} <= set(pv["files"])
          and os.path.isfile(os.path.join(tmp, "v0", "prompts.json")), (posts and posts[0], sorted(pv.get("files", {}))))
finally:
    shutil.rmtree(tmp, ignore_errors=True)
# kit clean: a mark inside the jersey colour is painted out; a mark in a report-only colour and an island at a seam stay
import cv2 as _cv2  # noqa: E402
from sforge import kit_clean as KC  # noqa: E402
tmp = tempfile.mkdtemp(prefix="meshy_kit_")
try:
    teal, cream, skin = (65, 51, 9), (200, 208, 206), (120, 150, 200)
    img = np.zeros((1024, 1024, 3), np.uint8); img[:] = skin
    img[100:600, 100:600] = teal; img[650:950, 100:600] = cream
    _cv2.ellipse(img, (350, 350), (40, 12), 30, 0, 360, (235, 235, 235), -1)      # a light mark on the jersey
    _cv2.circle(img, (350, 800), 25, (40, 140, 30), -1)                          # a dark mark on the cream
    img[300:360, 560:640] = (235, 235, 235)                                      # an island across the jersey's edge
    _cv2.imwrite(os.path.join(tmp, "base_color.png"), img)
    _cv2.imwrite(os.path.join(tmp, "normal.png"), np.full((1024, 1024, 3), (255, 128, 128), np.uint8))
    cols = hspec["settings"]["kit_clean"]
    rec = KC.clean_dir(tmp, cols)
    out = _cv2.imread(os.path.join(tmp, "base_color.png"))
    check("kit clean: the jersey mark is painted out; the cream mark is flagged only; the seam island is untouched",
          len(rec["marks"]) == 2 and rec["inpainted"] == 1 and np.abs(out[350, 350].astype(int) - teal).max() < 20
          and tuple(out[800, 350]) == (40, 140, 30) and tuple(out[330, 600]) == (235, 235, 235)
          and os.path.isfile(os.path.join(tmp, "kit_clean_qa.png")) and "normal.png" in rec["after_sha256"],
          (rec["marks"], out[350, 350], out[800, 350]))
    KC.clean_dir(tmp, cols, approve=[tuple(m["box"][:2]) for m in rec["marks"] if not m["inpaint"]])
    out2 = _cv2.imread(os.path.join(tmp, "base_color.png"))
    check("kit clean: a flagged mark a reviewer approves is painted out on the next pass",
          np.abs(out2[800, 350].astype(int) - cream).max() < 20, out2[800, 350])
    img3 = _cv2.imread(os.path.join(tmp, "base_color.png")); _cv2.circle(img3, (200, 750), 12, (20, 20, 20), -1)
    _cv2.imwrite(os.path.join(tmp, "base_color.png"), img3)
    KC.clean_dir(tmp, cols, boxes_in=[("cream_trim_and_shorts", 180, 730, 40, 40)])
    out3 = _cv2.imread(os.path.join(tmp, "base_color.png"))
    check("kit clean: a reviewer box paints out the off-kit pixels inside it",
          np.abs(out3[750, 200].astype(int) - cream).max() < 20, out3[750, 200])
finally:
    shutil.rmtree(tmp, ignore_errors=True)
shipped_heroes = glob.glob(os.path.join(MC.HEROES, "*", "*", "provenance.json"))
check("every shipped hero is licensed, AI-generated, no real likeness, with task ids and a plan (%d)" % len(shipped_heroes),
      all((lambda d: d["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and d["licence"].get("meshy_plan") and d["task_id"]
           and d["no_real_likeness"] and d["ai_generated_not_scan"])(json.load(open(p))) for p in shipped_heroes))

# -- 14-16: the shipped clips ----------------------------------------------------------------------------------------
owned = sorted(glob.glob(os.path.join(motionlib.OWNED, "mz_*.json")))
lib = motionlib.open_library(tempfile.mkdtemp(prefix="meshy_lib_"))
check("motion_library_owned/ is searched after your library and before the CC0 starter",
      not os.path.isdir(motionlib.OWNED) or lib.dirs.index(os.path.abspath(motionlib.OWNED)) == len(lib.dirs) - 2, lib.dirs)
starter_lic = json.load(open(os.path.join(motionlib.BUILTIN, "licence.json")))
check("the starter stays CC0 with no Meshy clips in it", starter_lic.get("spdx") == "CC0-1.0"
      and not glob.glob(os.path.join(motionlib.BUILTIN, "mz_*.json")))
if owned:
    import check_motion as CM
    gp = json.load(open(os.path.join(HERE, "game_packs", "gaelic.json")))
    names = {os.path.splitext(os.path.basename(p))[0] for p in owned}
    missing = [(pk, c) for pk in ("gaelic", "aussie_rules", "hurling", "rugby")
               for mv in json.load(open(os.path.join(HERE, "game_packs", pk + ".json")))["moves"]
               for c in (mv.get("prefer") or []) if c.startswith("mz_") and c not in names]
    bad = []
    for p in owned:
        r = json.load(open(p))
        res = [x for x in CM.check_clip(r, r.get("meshy", {}).get("move") or r["name"]) if x[1] is False]
        if res or r.get("licence", {}).get("spdx") != "LicenseRef-Owned-Meshy":
            bad.append((r["name"], res))
    check("every shipped Meshy clip passes check_motion and is licensed (%d clips)" % len(owned), not bad, bad)
    check("every mz_ clip a pack prefers is shipped", not missing, missing)

# -- 17: upper-torso chain accumulation when target has chest + neck without upperchest (#646) -----------------------
from sforge import retarget as RT, rigrec as RR  # noqa: E402
import math  # noqa: E402
bvh_lines = meshy_bvh(frames=6).splitlines()
idx_motion = bvh_lines.index("MOTION")
# Inject backward Spine1/Spine2 (-12, -14 deg X) compensated forward by Chest (+20 deg X)
bvh_hdr = bvh_lines[:idx_motion + 3]
# Count channels per joint from HIERARCHY to place Spine1, Spine2, Chest Xrot cleanly
_order, _ch_offsets, _off = [], {}, 0
for ln in bvh_hdr:
    s = ln.strip().split()
    if len(s) >= 2 and s[0] in ("ROOT", "JOINT"):
        _order.append(s[1])
    elif len(s) >= 2 and s[0] == "CHANNELS":
        _ch_offsets[_order[-1]] = (_off, int(s[1]))
        _off += int(s[1])
comp_rows = []
for f in range(6):
    row = [0.0] * _off
    # Zrot, Yrot, Xrot order in meshy_bvh: Xrot is last channel
    row[_ch_offsets["Spine1"][0] + 2] = -12.0
    row[_ch_offsets["Spine2"][0] + 2] = -14.0
    row[_ch_offsets["Chest"][0] + 2] = 20.0
    comp_rows.append(" ".join("%.4f" % v for v in row))
tmp_comp = tempfile.NamedTemporaryFile("w", suffix=".bvh", delete=False)
try:
    tmp_comp.write("\n".join(bvh_hdr + comp_rows) + "\n")
    tmp_comp.close()
    _src, _srec = motionlib.load_bvh(tmp_comp.name)
    _man = RR.from_mannequin(clips=[])
    _mrec = BM.detect(_man)
    _cl, _rep = RT.retarget(_src, _srec, next(iter(_src.clips)), _man, _mrec, name="upperchest_comp")
    _ims = BM.index_map(_src, _srec)
    _imt = BM.index_map(_man, _mrec)
    _Ws = _src.clip_worlds(next(iter(_src.clips.values())))
    _Wt = _man.clip_worlds(_cl)
    _ds = _Ws[0, _ims["neck"], :3, 3] - _Ws[0, _ims["chest"], :3, 3]
    _dt = _Wt[0, _imt["neck"], :3, 3] - _Wt[0, _imt["chest"], :3, 3]
    _sag_s = math.degrees(math.atan2(_ds[2], _ds[1]))
    _sag_t = math.degrees(math.atan2(_dt[2], _dt[1]))
    check("upper-torso chain accumulation preserves Chest (upperchest) compensation on mannequin (#646)",
          _rep["max_dir_err_deg"] is not None and _rep["max_dir_err_deg"] < 3.0 and abs(_sag_s - _sag_t) < 2.0,
          (_rep, round(_sag_s, 2), round(_sag_t, 2)))
finally:
    if os.path.exists(tmp_comp.name):
        os.unlink(tmp_comp.name)

print("RESULT: %d passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
