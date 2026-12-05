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
    portrait = ("studio photograph, front view head and shoulders of %s, looking straight at the camera, neutral "
                "expression, mouth closed, even soft diffuse lighting, plain light grey background, plain dark "
                "t-shirt, sharp focus, natural skin texture with pores, 85mm lens, high detail" % who)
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
