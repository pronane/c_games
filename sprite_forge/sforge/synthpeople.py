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


# Clean-shaven squad (owner, 14 Dec: "replace the original MakeHuman faces", every painted beard, moustache and scalp
# looked bad under generated hair). With clean=True every person is photographed clean-shaven with very short hair:
# the skin carries no hair, so Sprite Forge's own hair (sforge.haircuts / hairshell) and, later, facial hair
# (sforge.facialhair) go on clean skin; the brows are the person's own, painted from the portrait.
CLEAN_NEGATIVE = ", beard, moustache, mustache, stubble, goatee, five o'clock shadow, long hair, fringe over forehead"


def sample(n, seed=0, clean=False):
    """n invented adults with a squad-like spread (heights 1.70-1.95 m, every skin tone represented).
    clean=True: clean-shaven, very short hair (the colour is kept for the game's generated hair)."""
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
        if clean:
            people[-1].update(clean=True, facial_hair="clean shaven", hair_colour=colour,
                              hair="very short buzzed %s hair" % colour)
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
    body_who = who
    if person.get("clean"):
        # the body photo keeps its framing words inside 77 tokens: a short description
        body_who = ("a %d year old clean shaven man, %s skin, %s, %s build" %
                    (person["age"], person["skin"], person["hair"], person["build"]))
        # face-critical words first (SDXL reads 77 tokens): clean skin where the game grows its own hair, real brows
        # (no build: the portrait is head and shoulders; the body photo carries the build)
        who = ("a %d year old clean shaven man, smooth upper lip and chin, natural full eyebrows, %s skin, %s, "
               "%s eyes" % (person["age"], person["skin"], person["hair"], person["eyes"]))
    # SDXL's text encoders read 77 tokens: the face-critical words come first, the styling last (the first batch
    # lost "85mm lens, high detail" off the end)
    portrait = ("front view head and shoulders photo of %s, looking straight at the camera, neutral expression, "
                "mouth closed, natural skin texture, soft even studio light, plain grey background" % who)
    body = ("full body studio photograph of %s, standing upright facing the camera, arms slightly away from the body, "
            "feet shoulder width apart, plain fitted dark t-shirt and shorts, barefoot, plain light grey background, "
            "even soft lighting, whole body in frame from head to feet, sharp focus" % body_who)
    return {"portrait": check_prompt(portrait), "body": check_prompt(body)}


def negative(person):
    """The negative prompt for one person (clean-shaven people also refuse beards, stubble and long hair)."""
    return NEGATIVE + (CLEAN_NEGATIVE if person.get("clean") else "")


def provenance(person, kind, prompt, width, height, steps, guidance, sha256=None):
    """The library licence record of one generated image."""
    return {
        "source": "synthetic", "generator": MODEL, "generator_licence": MODEL_LICENCE, "generator_url": MODEL_URL,
        "person": person["id"], "kind": kind, "seed": person["seed"], "prompt": prompt, "negative": negative(person),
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
            img = pipe(pr[k], negative_prompt=negative(p), width=w, height=h, num_inference_steps=steps,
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


# clean-shaven QA (14 Dec), measured on the 5 Dec batch's labelled portraits: lightness drop from the cheeks to the
# upper lip / chin; clean-shaven faces reached 26 / 18, every moustache 32+, most beards 23+; brows sat 16-41 L under
# the forehead (a face with faint brows reads browless in the game: v14)
CLEAN_MAX_LIP_DROP = 28.0
CLEAN_MAX_CHIN_DROP = 20.0
MIN_BROW_DROP = 14.0
MIN_FACE_CHROMA = 12.0       # median per-pixel max-min over the face (0..255); greyscale photos sit near 2-4
JEWELLERY_SPECK = .03         # share of near-white colourless pixels in an ear/jaw patch


def hair_contrast(img, P):
    """(upper-lip drop, chin drop, brow drop) in Lab lightness for a portrait (H, W, 3 uint8) and its 478 landmarks:
    how much darker the upper lip and chin are than the cheeks (facial hair) and the brows than the forehead."""
    import numpy as np
    from .skintone import rgb_to_lab
    io = float(np.linalg.norm(P[[362, 263]].mean(0) - P[[33, 133]].mean(0)))
    r = max(3, int(io * .12))
    L = rgb_to_lab(img.astype(np.float32) / 255)[..., 0]

    def med(idx, rr):
        vals = []
        for i in idx:
            cx, cy = P[i].astype(int)
            vals.append(L[max(cy - rr, 0):cy + rr, max(cx - rr, 0):cx + rr].reshape(-1))
        v = np.concatenate(vals)
        return float(np.median(v)) if len(v) else float("nan")
    cheek = med([50, 280], r)
    small = r // 2 + 1
    lip = min(med([164], small), med([39, 269], small))
    return cheek - lip, cheek - med([199], r), med([151], r) - med([105, 334, 66, 296], small)


def qa_portrait(path, clean=False):
    """-> (ok, reasons, numbers) for a generated portrait (MediaPipe Face Landmarker). clean=True also refuses
    facial hair and faint brows (hair_contrast)."""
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
    if clean:
        lip_d, chin_d, brow_d = hair_contrast(img, P)
        n.update(lip_drop=round(lip_d, 1), chin_drop=round(chin_d, 1), brow_drop=round(brow_d, 1))
        if lip_d > CLEAN_MAX_LIP_DROP or chin_d > CLEAN_MAX_CHIN_DROP:
            why.append("facial hair (lip %.0f, chin %.0f darker than the cheeks)" % (lip_d, chin_d))
        if brow_d < MIN_BROW_DROP:
            why.append("faint brows (%.0f)" % brow_d)
    # #736: SDXL now and then returns a black-and-white "studio portrait" - the face carries no colour
    x0, y0 = P.min(0).astype(int); x1, y1 = P.max(0).astype(int)
    face = img[max(y0, 0):max(y1, 1), max(x0, 0):max(x1, 1)].reshape(-1, 3).astype(float)
    if len(face):
        chroma = float(np.median(face.max(1) - face.min(1)))
        n["face_chroma"] = round(chroma, 1)
        if chroma < MIN_FACE_CHROMA:
            why.append("black and white (face chroma %.0f)" % chroma)
        # earrings / piercings: small, very bright, colourless specks beside the jaw and ears
        skin_v = float(np.median(face.max(1)))
        border = np.concatenate([img[:8].reshape(-1, 3), img[:, :8].reshape(-1, 3), img[:, -8:].reshape(-1, 3)]).astype(float)
        bg = np.median(border, 0)                                  # the studio backdrop is bright and grey too
        for lm in (234, 454, 132, 361):                          # face sides at the ears and the jaw
            cx, cy = P[lm].astype(int)
            r = max(4, int(io * .35))
            patch = img[max(cy - r, 0):cy + r, max(cx - r, 0):cx + r].reshape(-1, 3).astype(float)
            if not len(patch):
                continue
            spec = ((patch.max(1) > max(245, skin_v + 90)) & (patch.max(1) - patch.min(1) < 25)
                    & (np.abs(patch - bg).max(1) > 30))
            if spec.mean() > JEWELLERY_SPECK:
                why.append("jewellery or piercing near the ear/jaw")
                break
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


def build(body_photo, portrait, out_root, name, height_m=1.80, tex_res=2048, face_lam=None, bake_res=1024, log=print):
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
    # the body photo's bake needs ~30 GB at 2048 (several float copies of the atlas per step) and the body photo has
    # ~1K of real detail anyway: bake at bake_res, upscale, and paint the portrait onto the face at tex_res
    br = min(bake_res, tex_res)
    tex, cov, st = CT.bake(f, frames=f.frames, res=br, power=2.0, min_facing=0.35, log=log)
    tex = CP.fill_unseen(f, tex, cov, br, log=log)
    if br != tex_res:
        import numpy as _np
        from PIL import Image as _Im
        tex = _np.asarray(_Im.fromarray(tex.astype(_np.uint8)).resize((tex_res, tex_res), _Im.LANCZOS))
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


# ------------------------------------------------------------------------------------------------ squad (v11.51)
# A built synthetic person -> a squad identity of a game's squad GLB (Arena FC / Gaelic Football 3D take their players
# from one). The squad's MakeHuman bodies share MakeHuman's mesh: the template's body vertices are MakeHuman's own
# (plus UV-seam copies) with glTF UVs = (u, 1 - v), so each one is matched to its MakeHuman vertex by UV and moved to
# the person's fitted shape. Eyes, lashes and the hair shells follow the displacement of their nearest skin vertex.
# The template's brow strips are dropped: the portrait painted the person's own brows.
# Skin: the template's clean atlas (hands, torso, no clothes) colour-matched to the person, with the photographed face
# blended in over the front of the head; the body photo's atlas carries the T-shirt and the backdrop round the scalp.
HAIR_TEMPLATE = {"short": "v0", "textured": "v1", "fade": "v1", "slicked": "v0", "curly": "v6", "afro": "v6",
                 "buzz": "v4", "shaved": "v4", "cornrows": "v4", "tied": "v3"}
SKIN_BASE = "v0"            # the fairest squad skin: every tone is reached by darkening it (brightening a dark one clips)
FACE_BLEND_BAND = .03
SKIN_HUE_GAIN = .08          # the tint's channels stay within 8% of its mean gain
# Clean people's skin lightness (mean Lab L* of the atlas's skin) by their skin category (15 Dec). Neither photo
# gives it: SDXL exposes each portrait for the face (a deep-brown cheek read lighter than an olive one, and the
# backdrop varies 2x) and the body photos vary in exposure (a "very fair" body read darker than a "light brown"
# one). The ladder runs from the fair MakeHuman base (L 68) to the squad's deepest shipped faces (v16 L 19, v15 24);
# the hue comes from the person's own visible body skin.
CLEAN_FACE_TOP = .025        # clean faces: the portrait stops 2.5 cm + the band over the eyes, under its buzzed hairline
FACE_FACING = (.45, .8)      # clean faces: the portrait's share fades in as the skin's normal turns to it (z .45 -> .8)
LIP_MIN_A = 24.0             # the base atlas's lips: Lab a* over 24 (its skin is 7-19)
FACE_LIGHT_SIGMA = 24.0      # ...with its studio light (broader than res/24 px) evened out; its own colours kept
SKIN_LIGHTNESS = {"very fair": 70.0, "fair": 66.0, "light olive": 61.0, "olive": 56.0, "light brown": 50.0,
                  "brown": 43.0, "dark brown": 34.0, "deep dark brown": 27.0}
EYE_MATERIAL = {"brown": "eyes_brown", "dark brown": "eyes_brown", "hazel": "eyes_brownlight", "green": "eyes_green",
                "blue": "eyes_blue", "grey": "eyes_grey"}
HAIR_RGB = {"black": (22, 18, 16), "dark brown": (45, 32, 24), "brown": (70, 48, 32), "light brown": (100, 72, 48),
            "dark blond": (125, 98, 66), "blond": (170, 140, 95), "auburn": (110, 55, 32), "red": (140, 60, 30)}
DROP_PARTS = ("brows", "beard", "facialhair")      # painted from the portrait instead (prefixes)
CLEAN_DROP_PARTS = DROP_PARTS + ("hair",)           # clean people: every old hair part goes; Sprite Forge regrows it
SHAVED_SCALP = .93                                  # a clean person's scalp: their skin, a touch darker


def hair_rgb_from_portrait(portrait):
    """the hair colour the portrait actually shows (the prompt's words are a request the model may not follow):
    the median of a band above the forehead landmark, the middle 60% of the face's width; None for a bald head
    (the band is then the skin's colour)"""
    import numpy as np
    from PIL import Image
    from .capture_face import portrait_landmarks
    lm = portrait_landmarks(portrait)
    if lm is None:
        return None
    P = lm[0]
    img = np.asarray(Image.open(portrait).convert("RGB")).astype(float)
    fw = np.ptp(P[:468, 0]); fh = P[152, 1] - P[10, 1]
    cx = P[:468, 0].mean(); top = P[10, 1]
    y0, y1 = int(max(0, top - .22 * fh)), int(max(1, top - .06 * fh))
    x0, x1 = int(cx - .3 * fw), int(cx + .3 * fw)
    band = img[y0:y1, x0:x1].reshape(-1, 3)
    cheek = img[int(P[50, 1]) - 4:int(P[50, 1]) + 4, int(P[50, 0]) - 4:int(P[50, 0]) + 4].reshape(-1, 3)
    if not len(band) or not len(cheek):
        return None
    hair, skin = np.median(band, 0), np.median(cheek, 0)
    if np.linalg.norm(hair - skin) < 40:                  # the band is skin: shaved / bald
        return None
    return tuple(int(v) for v in hair)


def template_for(person):
    """the squad identity whose hair is closest to the person's (the shell the hair cards grow from)"""
    h = person["hair"]
    for k, v in HAIR_TEMPLATE.items():
        if k in h:
            return v
    return "v0"


def muscle_relief(build_glb, bm, idx, body, joint_names, gain=None):
    """(n, 3) displacement of the template body: the person's muscle definition (MakeHuman muscle MUSCLE_FROM ->
    MUSCLE_TO, weight kept) as a signed offset along the skin's normal - pose-free, so the template's own pose and
    normals carry it - fading out on the head and neck (they keep the person's own shape)."""
    import numpy as np
    cap = _capture_of(build_glb)
    lo = bm.shape(dict(cap["macros"], muscle=MUSCLE_FROM), cap["sliders"], cap["height_m"]).V
    hi = bm.shape(dict(cap["macros"], muscle=MUSCLE_TO), cap["sliders"], cap["height_m"]).V
    n = np.zeros_like(lo)
    fn = np.cross(lo[bm.F[:, 1]] - lo[bm.F[:, 0]], lo[bm.F[:, 2]] - lo[bm.F[:, 0]])
    for k in range(3):
        np.add.at(n, bm.F[:, k], fn)
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-12
    d = ((hi - lo) * n).sum(1)[idx]
    # broad muscle shape only: small features (nipples, navel) would push the jersey into lumps
    F = np.asarray(body.F)
    for _ in range(MUSCLE_SMOOTH):
        acc = np.zeros_like(d); cnt = np.zeros_like(d)
        for a, b in ((0, 1), (1, 2), (2, 0)):
            np.add.at(acc, F[:, a], d[F[:, b]]); np.add.at(cnt, F[:, a], 1)
            np.add.at(acc, F[:, b], d[F[:, a]]); np.add.at(cnt, F[:, b], 1)
        d = .5 * d + .5 * acc / np.maximum(cnt, 1)
    tn = body.N / np.maximum(np.linalg.norm(body.N, axis=1, keepdims=True), 1e-9)
    headj = np.array([nm.split(":")[-1].lower().startswith(HEAD_BONES) for nm in joint_names])
    hw = np.clip((body.W * headj[body.J]).sum(1), 0, 1)
    # ...and round the knees: MakeHuman's muscle bulges the lower thigh over the knee, which read as a flared,
    # stubby leg above the socks (CI close-up, 19 Dec); the knee keeps the template's own shape
    keep = 1 - hw
    for side in "LR":
        thigh = np.array([nm.split(":")[-1] in (side + "Thigh", side + "ThighTwist") for nm in joint_names])
        shin = np.array([nm.split(":")[-1] in (side + "Shin", side + "ShinTwist") for nm in joint_names])
        wt, ws = (body.W * thigh[body.J]).sum(1), (body.W * shin[body.J]).sum(1)
        joint = (wt > .2) & (ws > .2)
        if joint.any():
            ky = float(np.median(body.V[joint, 1]))
            leg = (wt + ws) > .5
            t = np.clip((np.abs(body.V[:, 1] - ky) - KNEE_HOLD) / KNEE_FADE, 0, 1)
            keep = np.where(leg, keep * t * t * (3 - 2 * t), keep)
    return ((MUSCLE_GAIN if gain is None else gain) * d * keep)[:, None] * tn


def _capture_of(glb):
    """The capture record (macros, sliders, height) a build wrote into its GLB's asset extras."""
    from .glbpack import read_glb
    return read_glb(glb)[0]["asset"]["extras"]["capture"]


def _shape_of(glb):
    """the fitted MakeHuman shape a build wrote (macros, sliders, height in the GLB's asset extras) -> Shape"""
    from .capture_body import BodyModel
    from .glbpack import read_glb
    cap = read_glb(glb)[0]["asset"]["extras"]["capture"]
    bm = BodyModel()
    return bm, bm.shape(cap["macros"], cap["sliders"], cap["height_m"])


def _uv_match(UV_tpl, bm):
    """template body vertex -> MakeHuman vertex, by UV (glTF v = 1 - OBJ v); -> (index, max UV distance)"""
    import numpy as np
    from scipy.spatial import cKDTree
    q = UV_tpl.astype(float).copy(); q[:, 1] = 1.0 - q[:, 1]
    d, i = cKDTree(bm.fuv.reshape(-1, 2)).query(q)
    return bm.F.reshape(-1)[i], float(d.max())


def face_skin(tpl_png, built_png, bm, shape, res=None, person=None):
    """the template's skin atlas tinted to the person, the built atlas's face blended in -> PNG bytes"""
    import io
    import numpy as np
    from PIL import Image
    from scipy.ndimage import gaussian_filter
    from .capture_texture import texel_map
    a = np.asarray(Image.open(io.BytesIO(tpl_png)).convert("RGB")).astype(float)
    res = res or a.shape[0]
    b = np.asarray(Image.open(built_png).convert("RGB").resize((res, res), Image.LANCZOS)).astype(float)
    if a.shape[0] != res:
        a = np.asarray(Image.fromarray(a.astype(np.uint8)).resize((res, res), Image.LANCZOS)).astype(float)
    V = shape.V
    head = np.isin(bm.J[:, 0], [bm.bi[k] for k in ("head",) if k in bm.bi]) & (bm.W[:, 0] > .5)
    hv = V[head] if head.any() else V
    # the face: the front of the head, below the brows (eye height + 4 cm), weight per vertex, feathered
    eye_y = np.percentile(hv[:, 1], 60)
    zc = np.median(hv[:, 2])
    w = np.zeros(len(V))
    # the whole face: up to the hairline (eyes + 6 cm), round to the ears (from 1 cm behind the head's middle)
    top = CLEAN_FACE_TOP if (person or {}).get("clean") else .06
    up = np.clip((eye_y + top + FACE_BLEND_BAND - V[:, 1]) / FACE_BLEND_BAND, 0, 1)
    front = np.clip((V[:, 2] - zc + .01) / FACE_BLEND_BAND, 0, 1)
    w[head] = (up * front)[head]
    scalp = np.zeros(len(V))
    scalp[head] = (np.clip((V[:, 1] - (eye_y - .01)) / .02, 0, 1) * (1 - w))[head]      # down the sides to the ears
    if person is not None and person.get("clean"):
        # a clean person's whole head and neck outside the face is skin: the base atlas has hair painted down the
        # back of the head, the nape and behind the ears too (19 Dec: dark patches beside every new face)
        hn = np.isin(bm.J[:, 0], [bm.bi[k] for k in ("head", "neck01") if k in bm.bi]) & (bm.W[:, 0] > .3)
        scalp[hn] = 1 - w[hn]
    tid, bc = texel_map(bm.F, bm.fuv, res)
    m = np.zeros((res, res))
    ok = tid >= 0
    m[ok] = (bc[ok] * w[bm.F[tid[ok]]]).sum(1)
    m = gaussian_filter(m, res / 512.0)[..., None]
    # tint: the template's skin to the person's, matched on the forehead and cheekbones (between 3 cm under the eyes
    # and 4 cm over them, the front of the head): beards and stubble made the lower face too dark a reference
    band = np.zeros(len(V))
    band[head] = (((V[:, 1] > eye_y - .03) & (V[:, 1] < eye_y + .04)) * front)[head]
    mb = np.zeros((res, res))
    mb[ok] = (bc[ok] * band[bm.F[tid[ok]]]).sum(1)
    sel = mb > .8
    gain = np.clip(np.median(b[sel], 0) / (np.median(a[sel], 0) + 1e-6), .2, 3.0) if sel.sum() > 100 else np.ones(3)
    # a skin tone is a brightness and a little hue: the base is already skin, so the gain may shift its hue at most
    # SKIN_HUE_GAIN either way (a grey-lit reference made v9 green-grey: R .78, B 1.21)
    gain = gain.mean() * np.clip(gain / gain.mean(), 1 - SKIN_HUE_GAIN, 1 + SKIN_HUE_GAIN)
    base = a * gain
    if person is not None and person.get("clean") and person.get("skin") in SKIN_LIGHTNESS:
        # clean people: the lightness from their category, the undertone from their visible body skin (not the
        # painted face, whose studio highlights made a deep-brown man read medium-brown and left his body fair)
        from .skintone import lab_stats, retone, rgb_to_lab, lab_to_rgb
        hd = np.zeros((res, res), bool)
        neck = [bm.bi[k] for k in ("head", "neck", "neck01", "neck_01") if k in bm.bi]
        hd[ok] = np.isin(bm.J[bm.F[tid[ok], 0], 0], neck)
        lb = rgb_to_lab(b / 255.0)
        chroma = np.hypot(lb[..., 1], lb[..., 2])
        body_skin = ok & ~hd & (chroma > 10) & (lb[..., 1] > 3) & (lb[..., 0] > 12) & (lb[..., 0] < 92)
        ab = np.median(lb[body_skin][:, 1:], 0) if body_skin.sum() > 1000 else lab_stats(a / 255.0, ok)[0][1:]
        mu, sd = lab_stats(a / 255.0, ok)
        target = np.array([SKIN_LIGHTNESS[person["skin"]], ab[0], ab[1]])
        base = retone(a / 255.0, target, sd, lightness=target[0], cover=ok).astype(float) * 255.0
        # the painted face to the same tone: its forehead and cheekbones onto the body's (a uniform Lab shift keeps
        # the portrait's own features and shading)
        if sel.sum() > 100:
            la = rgb_to_lab(base / 255.0)
            shift = np.median(la[sel], 0) - np.median(lb[sel], 0)
            b = np.clip(lab_to_rgb(lb + shift), 0, 1) * 255.0
        gain = np.asarray(target)
    # the scalp: the base skin's painted hair is one person's; a shaved head is skin, any other the person's hair colour
    if person is not None:
        ms = np.zeros((res, res)); ms[ok] = (bc[ok] * scalp[bm.F[tid[ok]]]).sum(1)
        # (clean people: a wide feather - the region follows the mesh's triangles, and a staircase edge between two
        # skin tones read as hard-edged patches down the face, 19 Dec)
        ms = gaussian_filter(ms, res / (48.0 if person.get("clean") else 512.0))[..., None]
        hair = person.get("hair", "")
        if person.get("clean"):
            # the game grows its own hair (sforge.hairshell): the scalp is skin, a touch darker (shaved), never a
            # painted hair colour - painted hair showed through every fade (#758, 14 Dec)
            # (the forehead of the toned base: the build's own scalp is the portrait's hair or the backdrop)
            # (the front of the neck's skin - the base head is painted hair, and its forehead band takes in brows
            # and hairline, 18 L too dark, 19 Dec - and not darker: the hair shells give a shaved scalp its shadow;
            # the blend below takes .85 of it)
            nk = np.zeros(len(V))
            if "neck01" in bm.bi:
                nsel = (bm.J[:, 0] == bm.bi["neck01"]) & (bm.W[:, 0] > .5)
                if nsel.any():                                      # its front half (the neck is behind the head)
                    nk[nsel & (V[:, 2] > np.median(V[nsel, 2]))] = 1
            mn = np.zeros((res, res)); mn[ok] = (bc[ok] * nk[bm.F[tid[ok]]]).sum(1)
            col = (np.median(base[mn > .8], 0) if (mn > .8).sum() > 100 else np.median(base[mb > .8], 0)) / .85
        elif "shaved" in hair or "buzz" in hair:
            col = np.median(b[mb > .8], 0) if (mb > .8).sum() > 100 else np.median(base[sel], 0)
            if "buzz" in hair:                                     # stubble: the skin a little darker and cooler
                col = col * np.array([.82, .8, .8])
        elif person.get("hair_rgb"):
            col = np.array(person["hair_rgb"], float)
        else:
            col = next((np.array(v, float) for k, v in sorted(HAIR_RGB.items(), key=lambda kv: -len(kv[0])) if k in hair),
                       np.array(HAIR_RGB["dark brown"], float))
        lum = base.mean(-1, keepdims=True) / (np.median(base.mean(-1)) + 1e-6)       # keep the base's own shading
        if person.get("clean"):
            # ...but only a little: the base's "shading" on the scalp is its own painted hair (v0's dark crown made
            # every clean scalp half as bright as the skin, 19 Dec)
            lum = np.clip(lum, .9, 1.1)
        base = base * (1 - ms) + np.clip(col * (0.85 + 0.3 * (lum - 1)), 0, 255) * ms
    if person is not None and person.get("clean"):
        # clean people (19 Dec, CPU renders: hard dark patches down every face's sides): the portrait sees only the
        # front of the face, so the blend fades out as the skin turns away from it (vertex normals), and only the
        # portrait's detail is kept - its features, brows, lips and skin grain over the toned base's own smooth
        # shading, so no studio light and no seam comes with it
        nrm = np.zeros_like(V)
        fn = np.cross(V[bm.F[:, 1]] - V[bm.F[:, 0]], V[bm.F[:, 2]] - V[bm.F[:, 0]])
        for k in range(3):
            np.add.at(nrm, bm.F[:, k], fn)
        nrm /= np.linalg.norm(nrm, axis=1, keepdims=True) + 1e-9
        facing = np.clip((nrm[:, 2] - FACE_FACING[0]) / (FACE_FACING[1] - FACE_FACING[0]), 0, 1)
        mf = np.zeros((res, res))
        mf[ok] = (bc[ok] * (w * facing)[bm.F[tid[ok]]]).sum(1)
        m = gaussian_filter(mf, res / 256.0)[..., None]
        # the portrait's own colours - its lips, chin and cheeks (19 Dec: the base's painted red MakeHuman lips under
        # the portrait's detail read as a wide dark mouth) - with only its broad studio light taken out: its light
        # field (blurred over res/FACE_LIGHT_SIGMA, from the facing face only) is evened to one level
        sig = res / FACE_LIGHT_SIGMA
        blur = lambda x: np.stack([gaussian_filter(x[..., c], sig) for c in range(3)], -1)
        wsum = gaussian_filter(m[..., 0], sig)[..., None] + 1e-6
        b_low = blur(b * m) / wsum
        level = np.median(b[m[..., 0] > .8], 0) if (m > .8).sum() > 100 else np.median(b_low.reshape(-1, 3), 0)
        b = np.clip(b * np.clip((level + 1) / (b_low + 1), .5, 2.0), 0, 255)
    sel = m[..., 0] > .8
    out = np.clip(base * (1 - m) + b * m, 0, 255)
    if person is not None and person.get("clean"):
        out = _base_lips(out, a, b, bm, V, tid, bc, ok, eye_y, zc, res, m[..., 0])
    out = out.astype(np.uint8)
    # JPEG q97, 4:4:4: an opaque skin atlas at a fifth of the PNG's size (games re-encode skins as JPEG anyway)
    buf = io.BytesIO(); Image.fromarray(out).save(buf, "JPEG", quality=97, subsampling=0)
    return (buf.getvalue(), "image/jpeg"), dict(gain=gain.round(3).tolist(), face_texels=int(sel.sum()))


def _base_lips(out, a, b, bm, V, tid, bc, ok, eye_y, zc, res, face_m):
    """The base atlas's own lips - drawn for this mesh's mouth - recoloured to the person's lip colour from the
    portrait (19 Dec, owner: "the mouth and chin is terrible": the portrait's smaller mouth, painted onto the mesh's
    larger lips, left its hidden inner lip as a dark band the width of the mesh's mouth)."""
    import numpy as np
    from scipy.ndimage import gaussian_filter, label
    from .skintone import rgb_to_lab, lab_to_rgb
    la = rgb_to_lab(a / 255.0)
    red = la[..., 1] > LIP_MIN_A
    # the mouth's height on the face: keep the red piece that lies there (not the nostrils' or eyes' corners)
    zone = np.zeros(len(V))
    zone[(V[:, 1] > eye_y - .095) & (V[:, 1] < eye_y - .045) & (V[:, 2] > zc)] = 1
    mz = np.zeros((res, res)); mz[ok] = (bc[ok] * zone[bm.F[tid[ok]]]).sum(1)
    lab_, n = label(red & (mz > .5))
    if n == 0:
        return out
    # the piece on the visible face (the mouth's inside is red too, and painted nothing by the portrait)
    seen = np.bincount(lab_.ravel(), weights=(face_m > .5).ravel().astype(float))[1:]
    lips = lab_ == (seen.argmax() + 1)
    if lips.sum() < 200:
        return out
    lb = rgb_to_lab(np.clip(b, 0, 255) / 255.0)
    # the person's lip colour: the lit (not the shadowed inner) part of what the portrait painted there
    lit = lips & (lb[..., 0] > np.percentile(lb[..., 0][lips], 50))
    target = np.median(lb[lit], 0)
    src = np.median(la[lips], 0)
    toned = np.clip(lab_to_rgb(la + (target - src)), 0, 1) * 255.0      # the base lips' own shape and shading
    w = gaussian_filter(lips.astype(float), res / 1024.0)[..., None]
    return out * (1 - w) + toned * w


def squad_parts(build_glb, built_texture, squad_glb, template, new_prefix, person=None):
    """-> ({part: tailor.Part} for new_prefix, {material: dict}, {image key: png}) for tailor.replace_parts"""
    import io
    import numpy as np
    from scipy.spatial import cKDTree
    from . import tailor as T
    from .glbpack import read_glb, _acc_bytes
    bm, sh = _shape_of(build_glb)
    tpl = T.read_parts(squad_glb, template + "_")
    body = tpl["body"]
    idx, dmax = _uv_match(body.UV, bm)
    if dmax > 1e-3:
        raise ValueError("synthpeople: %s_body is not MakeHuman's mesh (UV off by %.4f)" % (template, dmax))
    newV = sh.V[idx].astype(np.float32)
    if (person or {}).get("clean"):
        # (owner, 19 Dec: the legs have "no definition") the photo fits are soft - muscle .01-.28, weight .62-.93 -
        # so a clean person's body below the neck is the same person at a footballer's build (ATHLETE_MACROS); the
        # face and head stay exactly their own (blended by the head bones' skin weight, as athletic_disp does)
        cap = _capture_of(build_glb)
        fit = sh.V[idx].astype(np.float32)
        ath = bm.shape(dict(cap["macros"], **ATHLETE_MACROS), cap["sliders"], cap["height_m"]).V[idx].astype(np.float32)
        names = _joint_names(squad_glb)
        headj = np.array([n.split(":")[-1].lower().startswith(HEAD_BONES) for n in names])
        hw = np.clip((body.W * headj[body.J]).sum(1, keepdims=True), 0, 1)
        newV = (hw * fit + (1 - hw) * ath).astype(np.float32)
    disp = newV - body.V
    # #736 athletes (owner, 6 Dec: "is the body definition consistent?" - v11 came out with a 32 cm deep waist against
    # the squad's 19): the photo fit keeps the person's face and head, their height within ATHLETE_HEIGHT, and at
    # most BODY_CAP of their own shape anywhere else; the rest is the template's athletic body
    disp = athletic_disp(body.V, disp, body.J, body.W, _joint_names(squad_glb),
                         cap=ATHLETE_CAP if (person or {}).get("clean") else BODY_CAP)
    if (person or {}).get("clean"):
        disp = disp + muscle_relief(build_glb, bm, idx, body, _joint_names(squad_glb))
    newV = (body.V + disp).astype(np.float32)
    # vertices that are one MakeHuman vertex (split at the template's UV seams) stay one point with one set of skin
    # weights: v14's old mesh carried different weights on the two sides of a seam round its head, so every shape
    # change opened it and the generated hair's outline broke into pieces there (19 Dec)
    bJ, bW = body.J.copy(), body.W.copy()
    order = np.argsort(idx, kind="stable")
    first = np.r_[True, idx[order][1:] != idx[order][:-1]]
    grp = np.cumsum(first) - 1
    sums = np.zeros((grp.max() + 1, 3)); np.add.at(sums, grp, newV[order])
    cnt = np.bincount(grp)
    newV[order] = (sums / cnt[:, None])[grp].astype(np.float32)
    lead = order[first][grp]
    bJ[order], bW[order] = body.J[lead], body.W[lead]
    tree = cKDTree(body.V)
    parts = {}
    for name, p in tpl.items():
        if name.startswith(CLEAN_DROP_PARTS if (person or {}).get("clean") else DROP_PARTS):
            parts[name] = None                                      # painted from the portrait instead
            continue
        if name == "body":
            V = newV
        else:
            _, k = tree.query(p.V)
            V = (p.V + disp[k]).astype(np.float32)
        N = _normals(V, p.F, p.N)
        mat = "skin_" + new_prefix if name == "body" else (p.material.replace(template, new_prefix, 1)
                                                            if p.material.endswith(template) else p.material)
        if name == "eyes" and person is not None:
            mat = EYE_MATERIAL.get(person.get("eyes", ""), mat)
        J, W = (bJ, bW) if name == "body" else (p.J, p.W)
        parts[name] = T.Part(new_prefix + "_" + name, V, N, p.UV, J, W, p.F, mat)
    # #737 no balloon: carried along by the body's displacement, a shirt stood off wherever the body narrowed
    # under it; pull each garment back in to its tailoring cap on this identity's own body
    nbody = parts["body"]
    caps = CLEAN_KIT_CAPS if (person or {}).get("clean") else KIT_CAPS
    for name in [n for n in parts if parts[n] is not None and (n in caps or (person or {}).get("clean")
                 and any(n.startswith(k + "_lod") for k in caps))]:
        p = parts[name]
        cap = caps[next(k for k in caps if name == k or name.startswith(k + "_lod"))]
        V = T.follow_body(p.V.astype(np.float64), p.N, T.neighbours(p.F, len(p.V))[0], nbody, cap, J=p.J, W=p.W)
        parts[name] = T.Part(p.name, V.astype(np.float32), _normals(V.astype(np.float32), p.F, p.N), p.UV, p.J, p.W, p.F, p.material)
    # #758 (owner, 19 Dec: "the knee comes out over the sock like it's deformed"): a new person's legs pushed
    # through the template's socks (up to 35 mm under the knee); the socks are pushed back out over the skin
    clears = CLEAN_KIT_CLEAR if (person or {}).get("clean") else KIT_CLEAR
    for name, p in list(parts.items()):
        if p is None or not name.startswith(tuple(clears)):
            continue
        clr = clears[next(k for k in clears if name.startswith(k))]
        V = T.clear_body(p.V.astype(np.float64), p.N, T.neighbours(p.F, len(p.V))[0], nbody, clr, J=p.J, W=p.W)
        parts[name] = T.Part(p.name, V.astype(np.float32), _normals(V.astype(np.float32), p.F, p.N), p.UV, p.J, p.W, p.F, p.material)
    # skin image: the template's, tinted, the face from the build
    j, buf = read_glb(squad_glb)
    mats = {m["name"]: m for m in j["materials"]}

    def png_of(mname):
        m = mats[mname]; ti = m["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        im = j["images"][j["textures"][ti]["source"]]
        bv = j["bufferViews"][im["bufferView"]]
        return bytes(buf[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])
    from PIL import Image
    res = max(Image.open(built_texture).size)          # the built atlas's own resolution (2048): the face keeps its pixels
    skin_png, info = face_skin(png_of("skin_" + SKIN_BASE), built_texture, bm, sh, res=res, person=person)
    materials = {"skin_" + new_prefix: dict(image="skin_" + new_prefix, roughness=.6)}
    images = {"skin_" + new_prefix: skin_png}
    # hair shells: the template's map tinted to the person's hair colour, as this identity's own material
    hair = (person or {}).get("hair", "")
    target = None if (person or {}).get("clean") else \
        (np.array((person or {})["hair_rgb"], float) if (person or {}).get("hair_rgb") else
              next((np.array(v, float) for k, v in sorted(HAIR_RGB.items(), key=lambda kv: -len(kv[0])) if k in hair), None))
    if target is not None:
        from PIL import Image
        for name, p in parts.items():
            if p is None or not name.startswith("hair") or p.material not in mats:
                continue
            src = p.material
            new = "%s_%s" % (src, new_prefix)
            if new not in materials:
                im = Image.open(io.BytesIO(png_of(src))).convert("RGBA")
                arr = np.asarray(im).astype(float)
                opaque = arr[..., 3] > 128
                med = np.median(arr[opaque][:, :3], 0) if opaque.any() else np.array([100., 80., 60.])
                arr[..., :3] = np.clip(arr[..., :3] * (target / (med + 1e-6)), 0, 255)
                b2 = io.BytesIO(); Image.fromarray(arr.astype(np.uint8), "RGBA").save(b2, "PNG")
                rough = float(mats[src]["pbrMetallicRoughness"].get("roughnessFactor", .8))
                materials[new] = dict(image=new, roughness=rough, alpha=mats[src].get("alphaMode", "MASK"),
                                      cutoff=mats[src].get("alphaCutoff", .5), double=mats[src].get("doubleSided", False))
                images[new] = b2.getvalue()
            p.material = new
    for name, p in parts.items():                                   # eyes / hair keep the template's own maps
        if p is not None and p.material not in mats and p.material not in materials:
            src = p.material.replace(new_prefix, template, 1)
            materials[p.material] = dict(image=p.material, roughness=float(mats[src]["pbrMetallicRoughness"].get("roughnessFactor", .8)))
            images[p.material] = png_of(src)
    return parts, materials, images, info


TORSO_BONES = ("spine", "chest", "abdomen", "upperchest")   # (v11.51; superseded by athletic_disp)
TORSO_CAP = .02
ATHLETE_HEIGHT = (1.70, 1.92)     # m: a squad's range (v11.53)
# a footballer's build for a clean person's body (MakeHuman macros, 0-1): lean and muscular, one build for the squad
# (owner, 19 Dec, after .85/.45: "the legs still don't look right and need more muscle / definition")
ATHLETE_MACROS = {"muscle": 1.0, "weight": .55}
# m: a clean person's athletic build may differ this much from the slot's old body (owner, 19 Dec: "yes" to building the
# body fully from the athletic shape - at 2.5 cm the old MakeHuman limbs still showed, thin and shapeless)
# (8 cm let MakeHuman's own rest pose through - arms at another angle came out as detached sticks; the definition
# comes instead as MUSCLE relief, below)
ATHLETE_CAP = .025
# muscle definition, pose-free: the same person at muscle 0.5 and 1.0 (same pose, same mesh), their difference along
# the skin's normal, applied along the template's own normals (x MUSCLE_GAIN), below the neck
MUSCLE_FROM, MUSCLE_TO, MUSCLE_GAIN = .5, 1.0, 1.0
MUSCLE_SMOOTH = 12
KNEE_HOLD, KNEE_FADE = .05, .20   # m round the knee joint with no muscle relief, then eased in over
CLEAN_KIT_CAPS = {"jersey": .014, "shorts": .02}    # a clean person's kit caps (LODs too; .010 shorts dragged the
                                                     # waistband over the shirt hem, 19 Dec)
BODY_CAP = .012                   # m: the most a person's own shape may differ from the athletic template below the neck
# the bones whose vertices keep the person's own shape exactly: since the HD skeleton (13 Dec) the lower lip and chin
# are the jaw's and the eyelids the eyes' - left at the body's 1.2 cm cap, a new face's lower lip sat 18 mm behind its
# upper lip and the chin 20 mm back (owner, 19 Dec: "the mouth and chin is terrible")
HEAD_BONES = ("head", "neck", "face", "jaw", "leye", "reye")


def athletic_disp(Vt, disp, J, W, joint_names, cap=BODY_CAP, heights=ATHLETE_HEIGHT):
    """Displacements of a template body (Vt, skinned J/W) towards a photo-fitted person -> the athletic version:
    the person's height (clamped to `heights`) as a uniform scale of the template from the ground, the head and
    neck exactly the person's, everywhere else the person's own shape capped at `cap` metres, blended by the head
    and neck skin weight so the neck has no seam."""
    import numpy as np
    newV = Vt + disp
    ht = float(np.ptp(Vt[:, 1]))
    hp = float(np.clip(np.ptp(newV[:, 1]), *heights))
    g = float(Vt[:, 1].min())
    base = Vt.copy()
    base[:, 1] -= g
    base *= hp / ht
    base[:, 1] += g
    d = newV - base
    mag = np.linalg.norm(d, axis=1, keepdims=True)
    dc = d * np.minimum(1.0, cap / np.maximum(mag, 1e-9))
    head = np.array([n.split(":")[-1].lower().startswith(HEAD_BONES) for n in joint_names])
    hw = (W * head[J]).sum(1, keepdims=True)
    hw = np.clip(hw, 0, 1)
    return (base + hw * d + (1 - hw) * dc - Vt).astype(np.float32)
KIT_CAPS = {"jersey": .014, "shorts": .02}    # m: the tailored standoff caps (tailor.soccer_garments)
KIT_CLEAR = {"socks": .004}                     # m: skin kept this far under the socks (and their LODs) - never through
# a clean person's fuller athletic body must not come through the shirt, sleeves or shorts either
CLEAN_KIT_CLEAR = {"socks": .004, "jersey": .004, "sleeves": .004, "shorts": .004}


def _joint_names(glb):
    from .glbpack import read_glb
    j, _ = read_glb(glb)
    return [j["nodes"][k].get("name", "") for k in j["skins"][0]["joints"]]


def kit_gap(parts, names=("jersey",)):
    """median and 90th-percentile standoff (m) of the kit from this identity's body - the #737 balloon check"""
    import numpy as np
    from . import tailor as T
    out = {}
    for n in names:
        p = parts.get(n)
        if p is None:
            continue
        s, found = T.skin_standoff(p.V, p.N, parts["body"], J=p.J, W=p.W)
        v = s[found]
        if len(v):
            out[n] = (round(float(np.median(v)), 4), round(float(np.percentile(v, 90)), 4))
    return out


def _normals(V, F, fallback):
    import numpy as np
    if F is None or not len(F):
        return fallback
    n = np.zeros_like(V, dtype=np.float64)
    fn = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    for c in range(3):
        np.add.at(n, F[:, c], fn)
    L = np.linalg.norm(n, axis=1, keepdims=True)
    n = np.where(L > 1e-12, n / np.maximum(L, 1e-12), fallback)
    return n.astype(np.float32)
