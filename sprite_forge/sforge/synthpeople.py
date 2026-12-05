"""Synthetic people for game characters (v11.49): AI-generated faces and bodies, licence-clean, no real likeness.

Real scans need real people (consent, likeness rights, travel).  A text-to-image model can make as many
believable adults as a squad needs, none of whom exist.  This module holds everything but the GPU part:

  sample(n, seed)        -> people: age, build, skin tone, hair, facial hair, eye colour, height (a squad's spread)
  prompts(person)        -> two prompts per person: a front head-and-shoulders portrait (the face fit and face
                            texture) and a front full-body photo in a relaxed A-pose on a plain studio backdrop
                            (`forge.py capture PHOTO`: body shape and the body / kit-free skin texture)
  provenance(person,...) -> the licence record each image carries into the library

and `generate(people, out_dir)` runs the model (diffusers; needs a CUDA GPU - tools/gen_synthpeople.py on a pod).

Rules (owner, 5 Dec 2026):
  * no names, no "looks like", no team / club / nationality-team words in a prompt - the people are invented,
    so no real player's likeness can be asked for; `check_prompt` refuses a prompt that breaks this
  * adults only (20-35)
  * the model must allow commercial use and be downloadable without a personal token: MODEL below is Stability
    AI's SDXL base 1.0 (CreativeML Open RAIL++-M: royalty-free use and distribution, the licensor claims no rights
    in the outputs; its use restrictions - harm, harassment, deception - don't touch game faces).  FLUX.1-schnell
    (Apache-2.0) is better at skin but gated behind a Hugging Face login, so it is not the default.
  * the images are synthetic and ours: `ml_training: yes`, `redistribution: yes` in the record

Downstream: the portrait goes through sforge.capture_face's landmark fit onto MakeHuman's face sliders, and its
pixels are projected into the head's UV atlas; the full-body photo through `forge.py capture PHOTO`.  The squad
identities that come out are tailored and shaded like the others (tailor, skinshade, haircards).
"""
from __future__ import annotations

import hashlib
import json
import os
import random
import re

MODEL = "stabilityai/stable-diffusion-xl-base-1.0"
MODEL_LICENCE = "CreativeML Open RAIL++-M"
MODEL_URL = "https://huggingface.co/stabilityai/stable-diffusion-xl-base-1.0"

# Fitzpatrick-like spread of skin tones, described plainly (the model follows tone words better than scales)
SKIN = ["very fair", "fair", "light olive", "olive", "light brown", "brown", "dark brown", "deep dark brown"]
HAIR_STYLE = ["short crop", "buzz cut", "short textured", "skin fade with short top", "curly short", "afro",
              "slicked back short", "tied back long", "cornrows", "shaved head"]
HAIR_COLOUR = ["black", "dark brown", "brown", "light brown", "dark blond", "blond", "auburn", "red"]
FACIAL_HAIR = ["clean shaven", "clean shaven", "light stubble", "stubble", "short beard", "trimmed moustache"]
EYES = ["brown", "dark brown", "hazel", "green", "blue", "grey"]
BUILD = ["lean", "athletic", "muscular", "stocky", "tall and slim"]

# words a prompt may never carry: a real person / team / brand could be asked for through them
_BANNED = re.compile(r"\b(look(s|ing)? like|resembl\w*|lookalike|celebrit\w*|famous|ronaldo|messi|mbapp\w*|haaland|"
                     r"real madrid|barcelona|bayern|united|city|fc\b|fifa|ea sports|nike|adidas|puma|premier league|"
                     r"national team|portrait of [A-Z])", re.I)

NEGATIVE = ("cartoon, painting, illustration, 3d render, cgi, anime, deformed, extra fingers, text, watermark, logo, "
            "jewellery, glasses, hat, sunglasses, makeup, child, teenager, blurry, harsh shadows, tilted head")


def sample(n, seed=0):
    """n invented adults with a squad-like spread (heights 1.70-1.95 m, every skin tone represented)."""
    rnd = random.Random(seed)
    people = []
    for i in range(n):
        skin = SKIN[i % len(SKIN)] if n >= len(SKIN) else rnd.choice(SKIN)
        dark = SKIN.index(skin) >= 4
        style = rnd.choice(HAIR_STYLE)
        colour = "black" if dark and rnd.random() < .85 else rnd.choice(HAIR_COLOUR)
        people.append({
            "id": "sp%03d" % i, "seed": rnd.randrange(1 << 31),
            "age": rnd.randint(20, 35), "skin": skin, "build": rnd.choice(BUILD),
            "hair": "shaved head" if style == "shaved head" else "%s %s hair" % (colour, style),
            "facial_hair": rnd.choice(FACIAL_HAIR),
            "eyes": rnd.choice(EYES[:3]) if dark else rnd.choice(EYES),
            "height_m": round(rnd.uniform(1.70, 1.95), 2),
        })
    return people


def check_prompt(p):
    """Raise if a prompt could ask for a real person, a team or a brand."""
    m = _BANNED.search(p)
    if m:
        raise ValueError("synthpeople: prompt names something real (%r): %s" % (m.group(0), p))
    return p


def prompts(person):
    """{'portrait': ..., 'body': ...} for one invented person."""
    who = ("a %d year old man, %s skin, %s, %s, %s eyes, %s build" %
           (person["age"], person["skin"], person["hair"], person["facial_hair"], person["eyes"], person["build"]))
    # SDXL's text encoders read 77 tokens: the face-critical words come first, the styling last (the first batch
    # lost "85mm lens, high detail" off the end)
    portrait = ("front view head and shoulders photo of %s, looking straight at the camera, neutral expression, "
                "mouth closed, natural skin texture, soft even studio light, plain grey background" % who)
    body = ("full body studio photograph of %s, standing upright facing the camera, arms slightly away from the body, "
            "feet shoulder width apart, plain fitted dark t-shirt and shorts, barefoot, plain light grey background, "
            "even soft lighting, whole body in frame from head to feet, sharp focus" % who)
    return {"portrait": check_prompt(portrait), "body": check_prompt(body)}


def provenance(person, kind, prompt, width, height, steps, guidance, sha256=None):
    """The library licence record of one generated image."""
    return {
        "source": "synthetic", "generator": MODEL, "generator_licence": MODEL_LICENCE, "generator_url": MODEL_URL,
        "person": person["id"], "kind": kind, "seed": person["seed"], "prompt": prompt, "negative": NEGATIVE,
        "size": [width, height], "steps": steps, "guidance": guidance, "sha256": sha256,
        "likeness": "none - an invented adult; the prompt names no real person, team or brand",
        "commercial": "yes", "redistribution": "yes", "ml_training": "yes",
    }


def generate(people, out_dir, steps=40, guidance=6.0, kinds=("portrait", "body"), log=print):
    """Run SDXL on a CUDA GPU: out_dir/<id>_<kind>.png plus <id>_<kind>.json (provenance). Needs torch + diffusers."""
    import torch
    from diffusers import StableDiffusionXLPipeline

    pipe = StableDiffusionXLPipeline.from_pretrained(MODEL, torch_dtype=torch.float16, variant="fp16",
                                                     use_safetensors=True).to("cuda")
    os.makedirs(out_dir, exist_ok=True)
    size = {"portrait": (896, 1152), "body": (768, 1344)}
    for p in people:
        pr = prompts(p)
        for k in kinds:
            w, h = size[k]
            g = torch.Generator("cuda").manual_seed(p["seed"] + (0 if k == "portrait" else 1))
            img = pipe(pr[k], negative_prompt=NEGATIVE, width=w, height=h, num_inference_steps=steps,
                       guidance_scale=guidance, generator=g).images[0]
            path = os.path.join(out_dir, "%s_%s.png" % (p["id"], k))
            img.save(path)
            sha = hashlib.sha256(open(path, "rb").read()).hexdigest()
            with open(path[:-4] + ".json", "w") as f:
                json.dump(provenance(p, k, pr[k], w, h, steps, guidance, sha), f, indent=1)
            log("  %s %s" % (p["id"], k))
    with open(os.path.join(out_dir, "people.json"), "w") as f:
        json.dump(people, f, indent=1)
    return out_dir


# ------------------------------------------------------------------------------------------------ QA
# A generated image is used only if it is fit for the fitting step.  Portrait: one face, square to the camera
# (the landmark fit and the texture projection both assume a front view), mouth closed, big enough.  Body: the
# whole person in frame and the arms away from the body (crossed arms, hands in pockets and cropped feet were a
# quarter of the first batch, 5 Dec 2026).
PORTRAIT_MAX_YAW = .12       # nose-tip offset from the eye midline, in inter-ocular distances (~7 degrees)
PORTRAIT_MIN_FACE = .22      # face height (forehead to chin) as a share of the image height
MOUTH_OPEN_MAX = .06         # inner-lip gap / face height


def qa_portrait(path):
    """-> (ok, reasons, numbers) for a generated portrait (MediaPipe Face Landmarker)."""
    import mediapipe as mp
    import numpy as np
    from PIL import Image
    from .capture_face import _landmarker
    img = np.ascontiguousarray(np.asarray(Image.open(path).convert("RGB")))
    h, w = img.shape[:2]
    res = _landmarker().detect(mp.Image(image_format=mp.ImageFormat.SRGB, data=img))
    if not res.face_landmarks:
        return False, ["no face found"], {}
    P = np.array([[q.x * w, q.y * h] for q in res.face_landmarks[0]])
    eye_l, eye_r = P[[33, 133]].mean(0), P[[362, 263]].mean(0)
    io = float(np.linalg.norm(eye_r - eye_l))
    mid = (eye_l + eye_r) / 2
    yaw = float((P[1][0] - mid[0]) / max(io, 1e-6))                      # landmark 1: nose tip
    face_h = float(P[152][1] - P[10][1])                                  # chin - forehead
    mouth = float(abs(P[14][1] - P[13][1]) / max(face_h, 1e-6))           # inner lips
    roll = float(np.degrees(np.arctan2(eye_r[1] - eye_l[1], eye_r[0] - eye_l[0])))
    n = {"yaw": round(yaw, 3), "roll_deg": round(roll, 1), "face_frac": round(face_h / h, 3), "mouth": round(mouth, 3),
         "centre_x": round(float(mid[0] / w), 3)}
    why = []
    if abs(yaw) > PORTRAIT_MAX_YAW:
        why.append("head turned (yaw %.2f)" % yaw)
    if abs(roll) > 6:
        why.append("head tilted (%.0f deg)" % roll)
    if face_h / h < PORTRAIT_MIN_FACE:
        why.append("face too small (%.2f of the image)" % (face_h / h))
    if mouth > MOUTH_OPEN_MAX:
        why.append("mouth open")
    if not .3 < mid[0] / w < .7:
        why.append("face off centre")
    return not why, why, n


def qa_body(path):
    """-> (ok, reasons, numbers) for a generated full-body photo (MediaPipe Pose Landmarker)."""
    import mediapipe as mp
    import numpy as np
    from PIL import Image
    from mediapipe.tasks import python as mpt
    from mediapipe.tasks.python import vision
    from .capture_track import model, L_SH, R_SH, L_WR, R_WR, L_HIP, R_HIP, L_AN, R_AN, NOSE, L_EL, R_EL
    img = np.ascontiguousarray(np.asarray(Image.open(path).convert("RGB")))
    h, w = img.shape[:2]
    o = vision.PoseLandmarkerOptions(base_options=mpt.BaseOptions(model_asset_path=model("pose_landmarker_heavy.task")),
                                     running_mode=vision.RunningMode.IMAGE, num_poses=1)
    res = vision.PoseLandmarker.create_from_options(o).detect(mp.Image(image_format=mp.ImageFormat.SRGB, data=img))
    if not res.pose_landmarks:
        return False, ["no person found"], {}
    L = res.pose_landmarks[0]
    P = np.array([[q.x * w, q.y * h] for q in L])
    vis = np.array([getattr(q, "visibility", 1.0) or 0.0 for q in L])
    inside = np.array([(q.x > .01) and (q.x < .99) and (q.y > .005) and (q.y < .995) for q in L])
    key = [NOSE, L_SH, R_SH, L_EL, R_EL, L_WR, R_WR, L_HIP, R_HIP, L_AN, R_AN]
    sh_w = float(abs(P[L_SH][0] - P[R_SH][0]))
    torso_l, torso_r = min(P[L_SH][0], P[R_SH][0], P[L_HIP][0], P[R_HIP][0]), max(P[L_SH][0], P[R_SH][0], P[L_HIP][0], P[R_HIP][0])
    # a wrist on its own side, clear of the torso; crossed arms put a wrist across the midline
    mid_x = (P[L_SH][0] + P[R_SH][0]) / 2
    side_l, side_r = np.sign(P[L_SH][0] - mid_x), np.sign(P[R_SH][0] - mid_x)
    crossed = np.sign(P[L_WR][0] - mid_x) != side_l or np.sign(P[R_WR][0] - mid_x) != side_r
    clear = min(abs(P[L_WR][0] - (torso_r if side_l > 0 else torso_l)) * (1 if (P[L_WR][0] - mid_x) * side_l > abs(torso_r - mid_x) * .95 else 0),
                abs(P[R_WR][0] - (torso_r if side_r > 0 else torso_l)) * (1 if (P[R_WR][0] - mid_x) * side_r > abs(torso_r - mid_x) * .95 else 0))
    height = float(max(P[L_AN][1], P[R_AN][1]) - P[NOSE][1])
    n = {"height_frac": round(height / h, 3), "min_visibility": round(float(vis[key].min()), 2),
         "wrist_clearance_sh": round(float(clear / max(sh_w, 1e-6)), 3), "crossed": bool(crossed)}
    why = []
    if not inside[key].all() or vis[[L_AN, R_AN]].min() < .5:
        why.append("body cut off by the frame")
    if crossed:
        why.append("arms crossed")
    elif clear <= 0:
        why.append("hands on or against the body (pockets, hips)")
    if height / h < .55:
        why.append("person too small in the frame")
    return not why, why, n


# ------------------------------------------------------------------------------------------------ build (v11.50)
PAINT_HULL_GROW = .14     # the portrait's paint reaches 14% past the landmark hull: cheeks and jaw sides, not the hair


def face_closeup(P, F, fuv, J, W, bi, tex, path, yaws=(0, 30), size=(420, 520)):
    """Head-only unlit renders (front and three-quarter) side by side: the look QA of a built face."""
    import numpy as np
    from PIL import Image
    from . import capture_texture as CT
    hv = np.isin(J[:, 0], [bi[b] for b in ("head", "neck01") if b in bi]) & (W[:, 0] > 0.5)
    keep = hv[F].all(1)
    Fh, fuvh = F[keep], fuv[keep]
    used = np.unique(Fh)
    remap = -np.ones(len(P), int); remap[used] = np.arange(len(used))
    ims = [Image.fromarray(CT.render(P[used], remap[Fh], fuvh, tex, y, size=size)[0]) for y in yaws]
    out = Image.new("RGB", (size[0] * len(ims), size[1]))
    for i, im in enumerate(ims):
        out.paste(im, (i * size[0], 0))
    out.save(path)
    return path


def build(body_photo, portrait, out_root, name, height_m=1.80, tex_res=2048, face_lam=None, log=print):
    """One synthetic person -> a rigged, textured MakeHuman character (GLB / FBX / OBJ, like `forge.py capture`):
      1 body     the full-body photo through capture PHOTO's fit (silhouette, depth from the priors)
      2 face     MakeHuman's face sliders from the portrait's 468 landmarks (capture_face.fit_face_photo)
      3 texture  baked from the body photo, then the portrait painted onto the face (capture_face.paint_photo)
    -> report dict (fit IoU, face landmark error before / after, painted texels, files)."""
    import json
    import os
    from . import capture_photo as CP, capture_track as CTR, capture_texture as CT, capture_export as CE, capture as CAP
    from . import capture_face as CFA
    d = os.path.join(out_root, name)
    CTR.track(body_photo, d, log=log)
    f = CP.PhotoFitter(d, height_m=height_m, log=log)
    f.set_gender(1.0)
    res = f.fit_photo()
    face = CFA.fit_face_photo(f, portrait, log=log, **({"lam": face_lam} if face_lam is not None else {}))
    tex, cov, st = CT.bake(f, frames=f.frames, res=tex_res, power=2.0, min_facing=0.35, log=log)
    tex = CP.fill_unseen(f, tex, cov, tex_res, log=log)
    painted = None
    if face is not None:
        tex, painted = CFA.paint_photo(f, tex, None, portrait, log=log, hull_grow=PAINT_HULL_GROW, flat_base=True)
    sh = f.bm.shape(f.mac, f.sl, height_m)
    Pst, _, _ = sh.pose(f.dirs)
    outd = os.path.join(d, "out")
    files = CE.export(sh, Pst, tex, outd, name, log=log, extras={"capture": dict(
        source="synthetic", body_photo=os.path.basename(body_photo), portrait=os.path.basename(portrait),
        macros=f.mac, sliders=f.sl, height_m=height_m)})
    CAP.turntable(Pst, f.bm.F, f.bm.fuv, tex, os.path.join(outd, name + "_turntable.jpg"))
    face_closeup(Pst, f.bm.F, f.bm.fuv, f.bm.J, f.bm.W, f.bm.bi, tex, os.path.join(outd, name + "_face.jpg"))
    rep = dict(name=name, fit_iou=res["iou"], face=face and {k: face[k] for k in ("err_pct_before", "err_pct_after")},
               painted=painted, files={k: (os.path.basename(v) if isinstance(v, str) else None)
                                        for k, v in files.items() if k != "rig"})
    json.dump(rep, open(os.path.join(outd, "report.json"), "w"), indent=1, default=float)
    return rep
