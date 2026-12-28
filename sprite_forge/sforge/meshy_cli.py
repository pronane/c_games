"""forge.py meshy - Meshy AI from Sprite Forge (v11.41).

    forge.py meshy balance                              free: credits left
    forge.py meshy library [--search kick]              free: Meshy's preset animation library
    forge.py meshy motion --pack gaelic --dry-run       what it would generate, and the credits
    forge.py meshy motion --pack gaelic [--moves hand_pass,tackle] [--mode swift|prime] [--max-credits 100]
    forge.py meshy import --pack gaelic                 free: re-import the saved BVH / FBX (after an importer change)
    forge.py meshy pack --pack soccer_full              write the full pack from its catalogue (base pack + catalogue)
    forge.py meshy catalogue --pack soccer_full         what the catalogue covers, by category
    forge.py meshy retexture --part jersey,shorts,socks,boots,skin --identity v0,v1 --dry-run
    forge.py meshy hero --sport hurling --dry-run       # rigged fictional athletes from Text to 3D (#830)
    forge.py meshy kit-clean HERO_DIR [--dry-run]       # paint marks out of a hero's kit textures (no credits)
    forge.py meshy prop --name boot --dry-run           # a rigid prop from Text to 3D (#546), refit by lookprops
                                                        Meshy Retexture on our own meshes and UVs (#546)
    forge.py meshy ingest-pack PACK_DIR                 # install an unpacked Meshy pack (no credits):
                                                        # hero ref, props, Gaelic textures, motions.
                                                        # The Studio Gaelic / Meshy tab calls the same ingest_pack.

A catalogue (game_packs/meshy/<sport>_full.json) is a prompt file with "base" (the core pack it extends),
"also_packs" (core packs that should prefer the same clips) and per-move "category", "library" (fallback) and timing.

A move in the prompt file may say {"reuse": "mz_gaelic_get_up"} instead of a prompt: another pack's clip that already
passes, wired into this pack the same way (nothing is generated).

`motion` reads game_packs/meshy/<pack>.json (one Text to Motion prompt per move), generates each clip, keeps the
source file in motion_library_owned/src/meshy/<pack>/, imports it onto the shared skeleton as <clip_prefix><move> in
motion_library_owned/, runs check_motion on it and adds it to that move's "prefer" list in the pack, after any clips
already named there (your own human-derived clips still win where you have them). A clip that fails the check is kept out of the pack (the report says why).

Licence: the account holder owns paid-plan Meshy output, so these clips are stored as LicenseRef-Owned-Meshy, may be
redistributed with this project and are shipped in git. They are not CC0: motion_library/ (the starter) stays CC0.
Key: MESHY_API_KEY or ~/.config/meshy/key (sforge/meshy.py).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys

from . import meshy as MZ

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OWNED = os.path.join(HERE, "motion_library_owned")
PROMPTS = os.path.join(HERE, "game_packs", "meshy")
LICENCE = dict(spdx="LicenseRef-Owned-Meshy", author="Sprite Forge project owner (generated with Meshy AI, paid plan)",
               source_url="https://www.meshy.ai (Text to Motion)", redistribution="yes", ml_training="unknown",
               notes="Generated with Meshy Text to Motion on the owner's paid plan; the owner holds the rights and "
                     "allows it in this project's repo and builds.")


def load_prompts(pack, folder=PROMPTS):
    p = os.path.join(folder, pack + ".json")
    if not os.path.isfile(p):
        raise SystemExit("no prompt file %s (have: %s)" % (p, ", ".join(sorted(f[:-5] for f in os.listdir(folder) if f.endswith(".json")))))
    d = json.load(open(p, encoding="utf-8"))
    for nm, m in d["moves"].items():
        if m.get("reuse"):                    # {"reuse": "mz_gaelic_get_up"}: another pack's clip, nothing generated
            continue
        if len(m["prompt"]) > 400:
            raise SystemExit("%s: prompt is %d characters (Meshy allows 400)" % (nm, len(m["prompt"])))
    return d


MAX_TRAVEL_MS = 8.0       # a footballer's sprint is ~9-10 m/s; Meshy prime takes run off at up to 30 m/s


def cap_travel(rec, peak=MAX_TRAVEL_MS):
    """Meshy's prime model sometimes sends the body across the ground far too fast (a slide tackle 30 m in 2.5 s)
    while the pose itself is right. Scale the root's ground travel so its peak speed is `peak` m/s; the original
    peak is kept in rec["meshy"]["travel"]. Games play these moves in place, so only the pose is visible there."""
    import numpy as np
    keys = rec.get("keys") or []
    if len(keys) < 2:
        return 1.0
    dur = float(rec.get("duration") or keys[-1][0] or 1.0)
    t = np.array([float(k[0]) for k in keys]) * dur / max(1e-6, float(keys[-1][0]) or 1.0)
    P = np.array([(list(k[1].get("pos", (0, 0))) + [0, 0])[:2] for k in keys], float)
    v = np.linalg.norm(np.diff(P, axis=0), axis=1) / np.maximum(1e-6, np.diff(t))
    top = float(v.max()) if len(v) else 0.0
    if top <= peak:
        return 1.0
    f = peak / top
    for k, p in zip(keys, P):
        if "pos" in k[1]:
            k[1]["pos"] = [float((p[0] - P[0, 0]) * f + P[0, 0]), float((p[1] - P[0, 1]) * f + P[0, 1])]
    rec.setdefault("meshy", {})["travel"] = {"peak_ms": round(top, 2), "scaled_to_ms": peak, "factor": round(f, 3)}
    return f


MAX_LIFT_M = 0.8          # an elite footballer's jump; Meshy prime's header take left the ground by 1.06 m


def cap_lift(rec, peak=MAX_LIFT_M):
    """Meshy prime can also jump far higher than a person (a header with the feet 1.2 m off the grass). Scale the
    root's lift above its lowest value so the highest point is `peak` m; the original is kept in rec["meshy"]["lift"].
    Used for prime takes only - swift's acrobatics (a backflip) are left as they are."""
    keys = rec.get("keys") or []
    L = [float(k[1].get("lift", 0.0)) for k in keys]
    if not L:
        return 1.0
    lo, hi = min(L), max(L)
    if hi - lo <= peak:
        return 1.0
    f = peak / (hi - lo)
    for k, l in zip(keys, L):
        if "lift" in k[1]:
            k[1]["lift"] = lo + (l - lo) * f
    rec.setdefault("meshy", {})["lift"] = {"peak_m": round(hi - lo, 3), "scaled_to_m": peak, "factor": round(f, 3)}
    return f


def plan(spec, moves=None, mode=None):
    mode = mode or spec.get("mode", "swift")
    names = [m for m in (moves or list(spec["moves"]))]
    bad = [m for m in names if m not in spec["moves"]]
    if bad:
        raise SystemExit("not in the prompt file: %s" % ", ".join(bad))
    names = [m for m in names if not spec["moves"][m].get("reuse")]
    return names, mode, len(names) * MZ.COST["motion_" + mode]


def import_clip(src, clip, loop, out_dir=OWNED, pack=None, move=None, prompt=""):
    """Import one Meshy file onto the shared skeleton; returns (record path, problems)."""
    cmd = [sys.executable, os.path.join(HERE, "forge.py"), "motion", "import", "--library", out_dir, src, "--name", clip,
           "--loop" if loop else "--once", "--spdx", LICENCE["spdx"], "--author", LICENCE["author"],
           "--source-url", LICENCE["source_url"], "--redistribution", LICENCE["redistribution"],
           "--ml-training", LICENCE["ml_training"], "--notes", LICENCE["notes"]]
    r = subprocess.run(cmd, capture_output=True, text=True)
    rec_p = os.path.join(out_dir, clip + ".json")
    if r.returncode or not os.path.isfile(rec_p):
        return None, ["import failed: %s" % ((r.stderr or r.stdout).strip().splitlines() or ["?"])[-1]]
    rec = json.load(open(rec_p, encoding="utf-8"))
    cap_travel(rec)
    rec["desc"] = "Meshy Text to Motion%s: %s" % (" (%s %s)" % (pack, move) if pack else "", prompt[:160])
    rec.setdefault("meshy", {}).update(pack=pack, move=move, prompt=prompt, source=os.path.relpath(src, out_dir))
    with open(rec_p, "w", encoding="utf-8") as f:
        json.dump(rec, f)
    sys.path.insert(0, os.path.join(HERE, "tools"))
    import check_motion as CM
    bad = [x for x in CM.check_clip(rec, move or clip) if x[1] is False]
    if bad:                                   # never ship a clip that fails its check; the source file stays for a re-import
        os.remove(rec_p)
    return rec_p, ["%s: %s" % (x[0], x[2]) for x in bad]


def import_prime_safely(src, clip, m, out, pack, move):
    """Import a prime take under a temporary name; it replaces the move's clip only when it passes its checks,
    so a weaker prime take never removes a swift clip that works."""
    tmp = clip + "_primetake"
    rec_p, bad = import_clip(src, tmp, m.get("loop", False), out, pack, move, m.get("prompt", ""))
    if not rec_p or bad:
        return None, bad or ["import failed"]
    rec = json.load(open(rec_p, encoding="utf-8"))
    rec["name"] = clip
    rec.setdefault("meshy", {})["mode"] = "prime"
    cap_lift(rec)
    final = os.path.join(out, clip + ".json")
    with open(final, "w", encoding="utf-8") as f:
        json.dump(rec, f)
    os.remove(rec_p)
    return final, []


def set_mode(pack, move, mode, folder=PROMPTS):
    p = os.path.join(folder, pack + ".json")
    d = json.load(open(p, encoding="utf-8"))
    d["moves"][move]["mode"] = mode
    d["moves"][move].pop("no_clip", None)
    with open(p, "w", encoding="utf-8") as f:
        json.dump(d, f, indent=1)


def wire_targets(spec, pack, packs_dir=None):
    """The pack itself, plus "also_packs" (a full catalogue also feeds its core pack), that exist."""
    d = packs_dir or os.path.join(HERE, "game_packs")
    return [pk for pk in [pack] + list(spec.get("also_packs") or []) if os.path.isfile(os.path.join(d, pk + ".json"))]


CONTACT = {"Control", "Passing", "Shooting", "Skill", "Ball", "Set piece", "Goalkeeper", "Aerial"}
CAT_ORDER = ["Locomotion", "Control", "Ball", "Passing", "Shooting", "Skill", "Defending", "Defence", "Aerial", "Contact",
             "Goalkeeper", "Set piece", "Reaction", "Celebration", "Extra", "Game"]


def build_full_pack(spec, packs_dir=None, log=print):
    """game_packs/<pack>.json from a catalogue: the base pack's moves as they are, then every catalogue move it lacks,
    grouped by category. Clips are wired afterwards (prefer), so a move with no clip yet plays its library fallback."""
    d = packs_dir or os.path.join(HERE, "game_packs")
    base = json.load(open(os.path.join(d, spec["base"] + ".json"), encoding="utf-8"))
    pack = {k: v for k, v in base.items() if k not in ("moves", "v2_moves")}
    pack.update(name=spec["pack"], label=spec.get("label") or spec["pack"].replace("_", " ").title(),
                description=spec.get("description") or base.get("description", ""),
                notes="Built by forge.py meshy pack from game_packs/meshy/%s.json (the move catalogue). Every "
                      "move of the %s pack, then the catalogue's." % (spec["pack"], spec["base"]))
    moves = [dict(m) for m in base["moves"]]
    have = {m["name"] for m in moves}
    pre = spec.get("clip_prefix", "")
    old = {}
    p_out = os.path.join(d, spec["pack"] + ".json")
    if os.path.isfile(p_out):                       # keep the prefer lists already wired
        old = {m["name"]: m.get("prefer") for m in json.load(open(p_out, encoding="utf-8"))["moves"]}
    extra = []
    for n, m in spec["moves"].items():
        if n in have:
            continue
        cat = m.get("category", "Game")
        fr = 8 if m.get("loop") else max(8, min(14, int(round(m.get("duration", 2.0) * 4))))
        ev = {"hit_start": -1, "hit_end": -1, "ball_contact": fr // 2 if cat in CONTACT else -1, "throw_release": -1,
              "shoot": -1, "reload": -1, "footsteps": []}
        mv = {"name": n, "library": m.get("library") or "idle", "frames": m.get("frames", fr), "fps": m.get("fps", 12),
              "loop": bool(m.get("loop")), "category": cat, "events": ev,
              "desc": (m.get("desc") or m.get("prompt", "")).split(":")[-1].strip()[:120]}
        if old.get(n):
            mv["prefer"] = old[n]
        elif m.get("reuse"):
            mv["prefer"] = [m["reuse"]]
        elif os.path.isfile(os.path.join(OWNED, pre + n + ".json")):
            mv["prefer"] = [pre + n]
        extra.append(mv)
    extra.sort(key=lambda mv: CAT_ORDER.index(mv["category"]) if mv["category"] in CAT_ORDER else 99)
    pack["moves"] = moves + extra
    with open(p_out, "w", encoding="utf-8") as f:
        json.dump(pack, f, indent=1)
        f.write("\n")
    log("game_packs/%s.json: %d moves (%d from %s, %d from the catalogue)" % (spec["pack"], len(pack["moves"]),
                                                                          len(moves), spec["base"], len(extra)))
    return p_out


def coverage(spec, packs_dir=None, out=OWNED):
    """Per category: catalogue moves, how many have a shipped Meshy clip (or a reuse), and which do not."""
    d = packs_dir or os.path.join(HERE, "game_packs")
    pk = json.load(open(os.path.join(d, spec["pack"] + ".json"), encoding="utf-8"))
    pre = spec.get("clip_prefix", "")
    rows = {}
    for m in pk["moves"]:
        pref = [c for c in (m.get("prefer") or []) if c.startswith("mz_") and os.path.isfile(os.path.join(out, c + ".json"))]
        cat = m.get("category", "Game")
        r = rows.setdefault(cat, [0, 0, []])
        r[0] += 1
        if pref:
            r[1] += 1
        else:
            r[2].append(m["name"])
    return rows


def wire_pack(pack, move_to_clip, packs_dir=None):
    """Add each clip to its move's "prefer" list, after the clips already named there: a human-derived clip in
    your own library (CMU, Mixamo, the Gaelic key poses) still wins where you have it, and the Meshy clip fills the
    gap everywhere else. Returns the moves changed."""
    p = os.path.join(packs_dir or os.path.join(HERE, "game_packs"), pack + ".json")
    d = json.load(open(p, encoding="utf-8"))
    changed = []
    for m in d["moves"]:
        clip = move_to_clip.get(m["name"])
        if not clip:
            continue
        pref = list(m.get("prefer") or [])
        if clip not in pref:
            changed.append(m["name"])
            pref.append(clip)
        m["prefer"] = pref
    with open(p, "w", encoding="utf-8") as f:
        json.dump(d, f, indent=1)
        f.write("\n")
    return changed


def unwire_pack(pack, clips, packs_dir=None):
    p = os.path.join(packs_dir or os.path.join(HERE, "game_packs"), pack + ".json")
    d = json.load(open(p, encoding="utf-8"))
    for m in d["moves"]:
        if m.get("prefer"):
            m["prefer"] = [c for c in m["prefer"] if c not in clips]
            if not m["prefer"]:
                del m["prefer"]
    with open(p, "w", encoding="utf-8") as f:
        json.dump(d, f, indent=1)
        f.write("\n")


def run_motion(a, client=None, log=print):
    spec = load_prompts(a.pack, a.prompts or PROMPTS)
    names, mode, credits = plan(spec, a.moves.split(",") if a.moves else None, a.mode)
    out = os.path.abspath(a.out or OWNED)
    src_dir = os.path.join(out, "src", "meshy", a.pack)
    pre = spec.get("clip_prefix", "mz_%s_" % a.pack)
    if not a.force:
        names = [n for n in names if not os.path.isfile(os.path.join(out, pre + n + ".json"))]
        credits = len(names) * MZ.COST["motion_" + mode]
    log("%s: %d moves to generate in %s mode, %d credits%s" % (a.pack, len(names), mode, credits,
                                                               " (others already made; --force redoes them)" if not a.force else ""))
    for n in names:
        log("  %-18s %4.1fs  %s" % (n, spec["moves"][n]["duration"], spec["moves"][n]["prompt"][:90]))
    if a.dry_run:
        return 0
    if not names:
        made = reused(spec, out)
        if made and not a.no_wire:
            for pk in wire_targets(spec, a.pack, a.packs_dir):
                wire_pack(pk, made, a.packs_dir)
        return 0
    if a.max_credits is not None and credits > a.max_credits:
        raise SystemExit("would use %d credits, over --max-credits %d" % (credits, a.max_credits))
    client = client or MZ.Client()
    bal = client.balance().get("balance")
    if bal is not None and bal < credits:
        raise SystemExit("needs %d credits, the account has %d" % (credits, bal))
    made, rows = {}, []
    for n in names:
        m = spec["moves"][n]
        clip = pre + n
        try:
            t = client.text_to_motion(m["prompt"], m["duration"], mode)
            ext = t["result"].get("motion_format") or ("bvh" if mode == "swift" else "fbx")
            src = client.download(t["result"]["motion_url"], os.path.join(src_dir, "%s.%s" % (n, ext)))
            with open(os.path.join(src_dir, n + ".task.json"), "w", encoding="utf-8") as f:
                json.dump({k: t.get(k) for k in ("id", "status", "consumed_credits", "created_at", "finished_at")}
                          | {"prompt": m["prompt"], "duration": m["duration"], "mode": mode}, f, indent=1)
        except MZ.MeshyError as e:
            rows.append((n, "-", "meshy: %s" % e)); continue
        rec_p, bad = import_prime_safely(src, clip, m, out, a.pack, n) if mode == "prime" else \
            import_clip(src, clip, m.get("loop", False), out, a.pack, n, m["prompt"])
        rows.append((n, clip if rec_p else "-", "ok" if not bad else "; ".join(bad)))
        if rec_p and not bad:
            made[n] = clip
            if mode == "prime" and not a.no_wire:      # parallel --no-wire runs record it afterwards
                set_mode(a.pack, n, "prime", a.prompts or PROMPTS)
    _report(rows, log)
    made.update(reused(spec, out))
    if made and not a.no_wire:
        for pk in wire_targets(spec, a.pack, a.packs_dir):
            ch = wire_pack(pk, made, a.packs_dir)
            log("game_packs/%s.json: %d more moves prefer their Meshy clip" % (pk, len(ch)))
    return 0


def run_import(a, log=print):
    spec = load_prompts(a.pack, a.prompts or PROMPTS)
    out = os.path.abspath(a.out or OWNED)
    src_dir = os.path.join(out, "src", "meshy", a.pack)
    pre = spec.get("clip_prefix", "mz_%s_" % a.pack)
    made, rows = {}, []
    for n, m in spec["moves"].items():
        if m.get("reuse"):
            continue
        order = (".fbx", ".bvh") if m.get("mode") == "prime" else (".bvh", ".fbx")
        src = next((os.path.join(src_dir, n + e) for e in order if os.path.isfile(os.path.join(src_dir, n + e))), None)
        if not src:
            continue
        rec_p, bad = import_clip(src, pre + n, m.get("loop", False), out, a.pack, n, m["prompt"])
        rows.append((n, pre + n if rec_p else "-", "ok" if not bad else "; ".join(bad)))
        if rec_p and not bad:
            made[n] = pre + n
    _report(rows, log)
    if not a.no_wire:
        failed = [pre + n for n, c, s in rows if s != "ok"]
        made.update(reused(spec, out))
        for pk in wire_targets(spec, a.pack, a.packs_dir):
            if failed:
                unwire_pack(pk, failed, a.packs_dir)
            if made:
                wire_pack(pk, made, a.packs_dir)
    return 0


def reused(spec, out):
    """move -> clip for {"reuse": CLIP} entries whose clip is in the library (a missing one is reported, not wired)."""
    got = {}
    for n, m in spec["moves"].items():
        c = m.get("reuse")
        if c and os.path.isfile(os.path.join(out, c + ".json")):
            got[n] = c
        elif c:
            print("%-18s reuse %s: not in %s, left out" % (n, c, out))
    return got


def _report(rows, log):
    for n, c, s in rows:
        log("%-18s -> %-28s %s" % (n, c, s))
    log("%d clips, %d with a problem" % (len(rows), sum(s != "ok" for _, _, s in rows)))



# ---------------------------------------------------------------------------------------------- props (#546)
PROPS = os.path.join(HERE, "library_owned", "src", "meshy", "props")


def run_prop(a, client=None, log=print):
    """forge.py meshy prop --name boot: Meshy Text to 3D (preview + refine, PBR) into library_owned/src/meshy/props/."""
    spec = json.load(open(a.prompt_file, encoding="utf-8"))
    check_texture_prompts({"rules": spec.get("rules", {}),
                           "parts": {k: {"prompt": v["prompt"] + " " + v.get("texture_prompt", ""),
                                         "image_style_url": v.get("image_style_url")} for k, v in spec["props"].items()}})
    names = [n.strip() for n in a.name.split(",") if n.strip()]
    for n in names:
        if n not in spec["props"]:
            raise SystemExit("no prop %r in %s (have: %s)" % (n, a.prompt_file, ", ".join(spec["props"])))
    root = os.path.abspath(a.out or PROPS)
    todo = [n for n in names if a.force or not os.path.isfile(os.path.join(root, n, "provenance.json"))]
    credits = len(todo) * (MZ.COST["mesh"] + MZ.COST["refine"])
    log("prop: %d props, %d credits (%s)" % (len(todo), credits, ", ".join(todo) or "nothing to do"))
    if a.dry_run or not todo:
        return 0
    if a.max_credits is not None and credits > a.max_credits:
        raise SystemExit("would use %d credits, over --max-credits %d" % (credits, a.max_credits))
    client = client or MZ.Client()
    bal = client.balance().get("balance")
    if bal is not None and bal < credits:
        raise SystemExit("needs %d credits, the account has %d" % (credits, bal))
    for n in todo:
        sp = spec["props"][n]
        t = client.text_to_3d(sp["prompt"], sp.get("texture_prompt"), pose_mode=None, log=log, should_remesh=True,
                              topology="triangle", target_polycount=int(sp.get("target_polycount", 3000)))
        out = os.path.join(root, n)
        os.makedirs(out, exist_ok=True)
        saved = {"model": os.path.basename(client.download(t["model_urls"]["glb"], os.path.join(out, "model.glb")))}
        for m, url in ((t.get("texture_urls") or [{}])[0]).items():
            if m in MAPS and url:
                saved[m] = os.path.basename(client.download(url, os.path.join(out, m + ".png")))
        prov = {"prop": n, "replaces": sp.get("replaces"), "task_id": t.get("id"), "preceding_tasks": t.get("preceding_tasks"),
                "consumed_credits": (t.get("consumed_credits") or 0) + ((t.get("preview") or {}).get("consumed_credits") or 0),
                "credits_estimate": MZ.COST["mesh"] + MZ.COST["refine"],
                "prompt": sp["prompt"], "texture_prompt": sp.get("texture_prompt"), "target_polycount": sp.get("target_polycount"),
                "files": saved, "finished_at": t.get("finished_at"),
                "licence": dict(LICENCE, source_url="https://www.meshy.ai (Text to 3D)",
                                notes="Generated with Meshy Text to 3D on the owner's paid plan; the owner holds the rights and "
                                      "allows it in this project's repo and builds.")}
        with open(os.path.join(out, "provenance.json"), "w", encoding="utf-8") as f:
            json.dump(prov, f, indent=1)
        log("%s: %s (%s credits)" % (n, ", ".join(saved), prov["consumed_credits"]))
    return 0


# ---------------------------------------------------------------------------------------------- heroes (#830)
HEROES = os.path.join(HERE, "library_owned", "src", "meshy", "hero")


def hero_prompts(spec, identity):
    """(geometry prompt, texture prompt) for one identity: the base prompts with the identity's words put in."""
    if identity not in spec["identities"]:
        raise SystemExit("no identity %r (have: %s)" % (identity, ", ".join(spec["identities"])))
    idn = spec["identities"][identity]
    p = spec["base"]["prompt"].replace("{identity}", idn["identity"]).replace("{age}", idn.get("age", "25-35"))
    t = spec["base"]["texture_prompt"].replace("{identity_texture}", idn["identity_texture"])
    for nm, txt in (("prompt", p), ("texture_prompt", t)):
        if "{" in txt or len(txt) > 800:
            raise SystemExit("%s %s: %d characters or an unfilled {field} (Meshy allows 800)" % (identity, nm, len(txt)))
    return p, t


def hero_cost(spec, rig=True):
    c = spec.get("credits_estimate", {})
    return int(c.get("preview", MZ.COST["mesh"])) + int(c.get("refine", MZ.COST["refine"])) + (int(c.get("rig", MZ.COST["rig"])) if rig else 0)


def _save_urls(client, urls, out, saved):
    """Download {file name: url} into out/, skipping empty urls."""
    for name, url in urls.items():
        if isinstance(url, str) and url.startswith("http"):
            saved[name] = os.path.basename(client.download(url, os.path.join(out, name)))


def rig_files(res):
    """Meshy rigging result -> {file name: url}: rigged.glb / rigged.fbx and anim_<walking|running>[_armature].<ext>."""
    out = {"rigged.glb": res.get("rigged_character_glb_url"), "rigged.fbx": res.get("rigged_character_fbx_url")}
    for k, v in (res.get("basic_animations") or {}).items():
        if k.endswith("_url"):
            stem, ext = k[:-4].rsplit("_", 1)
            out["anim_%s.%s" % (stem, ext)] = v
    return out


def run_hero(a, client=None, log=print):
    """forge.py meshy hero --sport hurling: Meshy Text to 3D (preview + refine, PBR, A-pose) and a humanoid auto-rig
    for each identity, into library_owned/src/meshy/hero/<sport>/<identity>/ with the prompts, settings, task ids,
    credits, plan and licence. The rig is recorded as needs_inspection: it is a starting point, not game-ready."""
    import hashlib
    spec = json.load(open(a.prompt_file or os.path.join(PROMPTS, "hero_%s.json" % a.sport), encoding="utf-8"))
    ids = [i.strip() for i in (a.identity or ",".join(spec["identities"])).split(",") if i.strip()]
    prompts = {i: hero_prompts(spec, i) for i in ids}
    root = os.path.abspath(a.out or os.path.join(HEROES, spec["sport"]))
    todo = [i for i in ids if a.force or not os.path.isfile(os.path.join(root, i, "provenance.json"))]
    per = hero_cost(spec, rig=not a.no_rig)
    credits = per * len(todo)
    log("hero %s: %d identities, about %d credits (%s)" % (spec["sport"], len(todo), credits, ", ".join(todo) or "nothing to do"))
    for i in todo:
        log("  %s prompt %d chars, texture %d chars" % (i, len(prompts[i][0]), len(prompts[i][1])))
    if a.dry_run or not todo:
        return 0
    if a.max_credits is not None and credits > a.max_credits:
        raise SystemExit("would use about %d credits, over --max-credits %d" % (credits, a.max_credits))
    if not a.plan:
        raise SystemExit("--plan is required (the Meshy plan, e.g. 'Pro'): paid-plan output is owned; free-plan output is CC BY 4.0")
    client = client or MZ.Client()
    bal = client.balance().get("balance")
    if bal is not None and bal < credits:
        raise SystemExit("needs about %d credits, the account has %d" % (credits, bal))
    st = spec["settings"]
    pre = {k: st[k] for k in ("ai_model", "geometry_resolution", "should_remesh", "topology", "target_polycount", "moderation") if k in st}
    ref = {k: st[k] for k in ("texture_resolution", "ai_model") if k in st}
    done = 0
    for i in todo:
        p, t = prompts[i]
        out = os.path.join(root, i)
        os.makedirs(out, exist_ok=True)
        task = client.text_to_3d(p, t, pose_mode=st.get("pose_mode", "a-pose"), log=log, refine_extra=ref, **pre)
        saved = {}
        _save_urls(client, {"model." + fmt: u for fmt, u in (task.get("model_urls") or {}).items()
                            if fmt in ("glb", "fbx", "obj", "usdz")}, out, saved)
        for m, url in ((task.get("texture_urls") or [{}])[0]).items():
            if m in MAPS and url:
                saved[m + ".png"] = os.path.basename(client.download(url, os.path.join(out, m + ".png")))
        if task.get("thumbnail_url"):
            saved["preview.png"] = os.path.basename(client.download(task["thumbnail_url"], os.path.join(out, "preview.png")))
        rig, rig_err = None, None
        prov = {"role": "hero", "sport": spec["sport"], "identity": i, "issue": spec.get("issue"),
                "generator": "meshy text-to-3d + rigging (Sprite Forge forge.py meshy hero)",
                "ai_generated_not_scan": True, "no_real_likeness": True,
                "task_id": task.get("id"), "preview_task_id": (task.get("preview") or {}).get("id"),
                "rig_task_id": None, "rig_status": "not_rigged",
                "rig_notes": "Meshy humanoid auto-rig. Inspect weights and the hurley grip before game use.",
                "prompt": p, "texture_prompt": t, "issue_prompt": spec.get("issue_prompt"),
                "settings": st, "consumed_credits": 0, "credits_estimate": per,
                "finished_at": task.get("finished_at"), "files": {},
                "licence": dict(LICENCE, source_url="https://www.meshy.ai (Text to 3D, Rigging)", meshy_plan=a.plan,
                                notes="Generated with Meshy Text to 3D and auto-rigging on the owner's %s plan; the owner holds "
                                      "the rights and allows it in this project's repo and builds. AI-generated fictional "
                                      "athlete: not a scan, not photogrammetry, no real person's likeness." % a.plan)}
        with open(os.path.join(out, "prompts.json"), "w", encoding="utf-8") as f:
            json.dump({"prompt": p, "texture_prompt": t, "issue_prompt": spec.get("issue_prompt"),
                       "identity": spec["identities"][i]}, f, indent=1)

        def write_prov():
            prov["consumed_credits"] = sum(int((x or {}).get("consumed_credits") or 0) for x in (task, task.get("preview"), rig))
            prov["files"] = {}
            for nm in sorted(set(saved.values())):
                if not os.path.isfile(os.path.join(out, nm)):     # e.g. an FBX kit clean removed
                    continue
                with open(os.path.join(out, nm), "rb") as f:
                    prov["files"][nm] = hashlib.sha256(f.read()).hexdigest()
            with open(os.path.join(out, "provenance.json"), "w", encoding="utf-8") as f:
                json.dump(prov, f, indent=1)

        write_prov()                              # the paid-for model is recorded before the rig is tried
        if not a.no_rig:
            r = st.get("rig", {})
            try:
                rig = client.rig(input_task_id=task["id"], height_m=r.get("height_meters", 1.8),
                                 skeleton=r.get("skeleton_template", "mixamo"), fingers=r.get("include_fingers", False), log=log)
                _save_urls(client, rig_files(rig.get("result") or {}), out, saved)
                prov.update(rig_task_id=rig.get("id"), rig_status="needs_inspection")
            except MZ.MeshyError as e:            # keep the model; the rig can be redone later
                rig_err = str(e)
                prov.update(rig_status="rig_failed", rig_error=rig_err[:300])
            write_prov()
        if st.get("kit_clean"):                   # paint out any mark Meshy put on the blank kit (#830), GLBs included
            from . import kit_clean as KC
            prov["kit_clean"] = KC.clean_dir(out, st["kit_clean"])
            if os.path.isfile(os.path.join(out, "kit_clean_qa.png")):
                saved["kit_clean_qa.png"] = "kit_clean_qa.png"
            log("%s: kit clean painted out %d mark(s), flagged %d" % (i, prov["kit_clean"].get("inpainted", 0),
                len(prov["kit_clean"]["marks"]) - prov["kit_clean"].get("inpainted", 0)))
            write_prov()
        credits_used = prov["consumed_credits"]
        files = prov["files"]
        done += 1
        log("%s: %d files, %d credits, rig %s%s" % (i, len(files), credits_used, prov["rig_status"],
                                                    (" (" + rig_err + ")") if rig_err else ""))
    return 0


def run_kit_clean(a, log=print):
    """forge.py meshy kit-clean HERO_DIR: the hero's kit_clean step on a hero already generated (no credits)."""
    import hashlib
    from . import kit_clean as KC
    pv_p = os.path.join(a.hero_dir, "provenance.json")
    prov = json.load(open(pv_p, encoding="utf-8")) if os.path.isfile(pv_p) else {}
    spec = json.load(open(a.prompt_file or os.path.join(PROMPTS, "hero_%s.json" % (prov.get("sport") or "hurling")), encoding="utf-8"))
    approve = [tuple(int(v) for v in xy.split(",")) for xy in (a.approve or [])]
    boxes = []
    for b in a.box or []:
        name, rest = b.split(":", 1)
        boxes.append((name,) + tuple(int(v) for v in rest.split(",")))
    rec = KC.clean_dir(a.hero_dir, spec["settings"]["kit_clean"], dry_run=a.dry_run, approve=approve, boxes_in=boxes)
    for m in rec["marks"]:
        log("mark on %s at %s, %d px, %s%s" % (m["colour"], m["box"], m["area"], m.get("kind") or "contrast %.0f" % m["contrast"],
                                            "" if m["inpaint"] else " (flagged only)"))
    log("%d mark(s)%s" % (len(rec["marks"]), " (dry run)" if a.dry_run else ""))
    if a.dry_run or not prov:
        return 0
    if prov.get("kit_clean"):                   # keep the record of earlier passes
        prov.setdefault("kit_clean_earlier", []).append(prov["kit_clean"])
    prov["kit_clean"] = rec
    for nm in list(prov.get("files", {})) + (["kit_clean_qa.png"] if rec["marks"] else []):
        fp = os.path.join(a.hero_dir, nm)
        if not os.path.isfile(fp):
            prov.get("files", {}).pop(nm, None)
        else:
            with open(fp, "rb") as f:
                prov.setdefault("files", {})[nm] = hashlib.sha256(f.read()).hexdigest()
    with open(pv_p, "w", encoding="utf-8") as f:
        json.dump(prov, f, indent=1)
    return 0


def main(argv=None, client=None):
    ap = argparse.ArgumentParser(prog="forge.py meshy", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("balance", help="credits left (free)")
    pp = sub.add_parser("prop", help="a rigid prop (boots) from Meshy Text to 3D (#546)")
    pp.add_argument("--name", required=True, help="prop name(s) from the prompt file, comma-separated")
    pp.add_argument("--prompt-file", default=os.path.join(HERE, "game_packs", "meshy", "props_soccer.json"))
    pp.add_argument("--out", help="default library_owned/src/meshy/props")
    pp.add_argument("--dry-run", action="store_true")
    pp.add_argument("--max-credits", type=int)
    pp.add_argument("--force", action="store_true")
    hp = sub.add_parser("hero", help="a rigged fictional athlete from Meshy Text to 3D, per identity (#830)")
    hp.add_argument("--sport", default="hurling")
    hp.add_argument("--identity", help="comma list (default: every identity in the prompt file)")
    hp.add_argument("--prompt-file", help="default game_packs/meshy/hero_<sport>.json")
    hp.add_argument("--plan", help="your Meshy plan (recorded in the licence), e.g. Pro")
    hp.add_argument("--out", help="default library_owned/src/meshy/hero/<sport>")
    hp.add_argument("--no-rig", action="store_true")
    hp.add_argument("--dry-run", action="store_true")
    hp.add_argument("--max-credits", type=int)
    hp.add_argument("--force", action="store_true")
    kc = sub.add_parser("kit-clean", help="paint marks out of a generated hero's kit textures (no credits, #830)")
    kc.add_argument("hero_dir")
    kc.add_argument("--prompt-file")
    kc.add_argument("--dry-run", action="store_true")
    kc.add_argument("--approve", action="append", metavar="X,Y",
                    help="also paint out a flagged mark (its box's top-left, from the dry run) after review; repeatable")
    kc.add_argument("--box", action="append", metavar="COLOUR:X,Y,W,H",
                    help="a reviewer-drawn box: paint out every pixel in it that is not COLOUR (a kit_clean key); repeatable")
    ig = sub.add_parser("ingest-pack", help="install an unpacked Meshy pack (hero, props, Gaelic textures, motions)")
    ig.add_argument("pack_dir", help="directory that contains MANIFEST.json")
    ig.add_argument("--root", help="Sprite Forge directory to write into (default: this install)")
    ig.add_argument("--no-wire", action="store_true", help="do not add passing clips to Gaelic prefer lists")
    ig.add_argument("--previews", help="directory for the QA images (default: <root>/previews/meshy_ingest)")
    lb = sub.add_parser("library", help="Meshy's preset animations (free)")
    lb.add_argument("--search")
    rt = sub.add_parser("retexture", help="Meshy Retexture on Sprite Forge's own meshes (#546): PBR maps, original UVs")
    rt.add_argument("--part", required=True, help="jersey,shorts,socks,boots,skin (comma list)")
    rt.add_argument("--identity", default="v0", help="v0..v8 (comma list); kit parts use the first, skin each")
    rt.add_argument("--prompt-file", default=os.path.join(PROMPTS, "textures_soccer.json"))
    rt.add_argument("--glb", default=ARENA_PLAYER, help="the player GLB the parts are read from")
    rt.add_argument("--resolution", choices=["2k", "4k", "8k"], help="override the prompt file's resolution")
    rt.add_argument("--out", help="default sprite_forge/library_owned/src/meshy/textures/")
    rt.add_argument("--dry-run", action="store_true")
    rt.add_argument("--max-credits", type=int)
    rt.add_argument("--force", action="store_true", help="redo parts that already have maps")
    for nm in ("pack", "catalogue"):
        s = sub.add_parser(nm, help="write game_packs/<pack>.json from its catalogue" if nm == "pack"
                           else "what the catalogue covers, by category")
        s.add_argument("--pack", required=True)
        s.add_argument("--prompts")
        s.add_argument("--packs-dir", help=argparse.SUPPRESS)
    for nm in ("motion", "import"):
        s = sub.add_parser(nm, help="generate Text to Motion clips for a pack" if nm == "motion" else "re-import the saved Meshy files (free)")
        s.add_argument("--pack", required=True)
        s.add_argument("--out", help="library folder (default motion_library_owned/)")
        s.add_argument("--prompts", help="prompt folder (default game_packs/meshy/)")
        s.add_argument("--packs-dir", help=argparse.SUPPRESS)
        s.add_argument("--no-wire", action="store_true", help="do not change the pack's prefer lists")
        if nm == "motion":
            s.add_argument("--moves", help="comma list (default: every move in the prompt file)")
            s.add_argument("--mode", choices=["swift", "prime"], help="swift: 3 credits, BVH; prime: 10 credits, FBX")
            s.add_argument("--max-credits", type=int)
            s.add_argument("--dry-run", action="store_true")
            s.add_argument("--force", action="store_true", help="regenerate moves that already have a clip")
    a = ap.parse_args(argv)
    try:
        if a.cmd == "balance":
            b = (client or MZ.Client()).balance()
            print("%s credits (monthly %s, permanent %s)" % (b.get("balance"), b.get("monthly_credits"), b.get("permanent_credits")))
            return 0
        if a.cmd == "library":
            items = [i for i in (client or MZ.Client()).animation_library(a.search) if i.get("rig_type") == "biped"]
            for i in items:
                print("%5d  %-36s %s / %s" % (i["action_id"], i["name"], i["category"], i["sub_category"]))
            print("%d biped animations" % len(items))
            return 0
        if a.cmd == "retexture":
            return run_retexture(a, client)
        if a.cmd == "prop":
            return run_prop(a, client)
        if a.cmd == "hero":
            return run_hero(a, client)
        if a.cmd == "kit-clean":
            return run_kit_clean(a)
        if a.cmd == "ingest-pack":
            from .meshy_ingest import ingest_pack
            ingest_pack(a.pack_dir, root=a.root, wire=not a.no_wire, previews=a.previews)
            return 0
        if a.cmd == "pack":
            build_full_pack(load_prompts(a.pack, a.prompts or PROMPTS), a.packs_dir)
            return 0
        if a.cmd == "catalogue":
            rows = coverage(load_prompts(a.pack, a.prompts or PROMPTS), a.packs_dir)
            tot = [0, 0]
            for cat in sorted(rows, key=lambda c: CAT_ORDER.index(c) if c in CAT_ORDER else 99):
                n, got, miss = rows[cat]
                tot[0] += n; tot[1] += got
                print("%-12s %3d moves  %3d Meshy  %s" % (cat, n, got, ("other source: " + ", ".join(miss)) if miss else ""))
            print("%d moves, %d with a Meshy clip" % tuple(tot))
            return 0
        if a.cmd == "motion":
            return run_motion(a, client)
        return run_import(a)
    except MZ.MeshyError as e:
        print("error: %s" % e, file=sys.stderr)
        return 1


def clip_events(rec, category, move):
    """Event fractions (0..1, -1 = none) for a game: ball_contact at the fastest foot (kicks, passes, skills), the
    fastest hand (throws, keeper saves) or the head's highest point (headers); a tackle's hit window around its foot
    peak. Same keys as Arena FC's CLIP_EVENTS. Worked out from the clip, so it follows what Meshy actually made."""
    import numpy as np
    from . import rig
    keys = rec.get("keys") or []
    ev = {"ball_contact": -1.0, "footsteps": [], "hit_start": -1.0, "hit_end": -1.0}
    if len(keys) < 3:
        return ev
    t = np.array([float(k[0]) for k in keys])
    t = (t - t[0]) / max(1e-6, t[-1] - t[0])
    W = [rig.evaluate(k[1]).world for k in keys]
    pos = lambda j: np.array([w[j][:3, 3] for w in W])
    speed = lambda j: np.r_[0.0, np.linalg.norm(np.diff(pos(j), axis=0), axis=1) / np.maximum(1e-6, np.diff(t))]
    mv = move.lower()
    if category == "Locomotion" or rec.get("loop"):
        if category == "Locomotion":
            ev["footsteps"] = [0.25, 0.75]
        return ev
    if re.search(r"head", mv) and category in ("Shooting", "Passing", "Aerial", "Defending"):
        ev["ball_contact"] = float(t[int(np.argmax(pos("head")[:, 1]))])
    elif re.search(r"throw|roll_out|catch|parry|punch|tip|collect|smother|spread|save|dive", mv):
        sp = np.maximum(speed("hand_L"), speed("hand_R"))
        if re.search(r"throw", mv) and not re.search(r"roll", mv):       # release: hands driving forward
            hz = pos("hips")[:, 2]                                       # relative to the body (a run-up)
            fwd = lambda j: np.r_[0.0, np.diff(pos(j)[:, 2] - hz) / np.maximum(1e-6, np.diff(t))]
            sp = np.maximum(fwd("hand_L"), fwd("hand_R"))
            over = np.maximum(pos("hand_L")[:, 1], pos("hand_R")[:, 1]) > pos("head")[:, 1]
            if re.search(r"throw_in|long_throw|overarm", mv) and (over & (sp > 0)).any():
                sp = np.where(over, sp, 0.0)                             # overhead throws release above the head
        ev["ball_contact"] = float(t[int(np.argmax(sp))])
    elif category in ("Passing", "Shooting", "Set piece", "Control", "Skill", "Ball", "Defending", "Goalkeeper", "Kicking"):
        fl, fr = speed("foot_L"), speed("foot_R")
        hl, hr = pos("foot_L")[:, 1], pos("foot_R")[:, 1]
        floor = min(hl.min(), hr.min())
        reach = 0.35 if not re.search(r"volley|bicycle|scorpion|thigh|chest", mv) else 1.2
        sp = np.maximum(np.where(hl - floor < reach, fl, 0.0), np.where(hr - floor < reach, fr, 0.0))
        if not sp[1:-1].any():
            sp = np.maximum(fl, fr)
        i = int(np.argmax(sp[1:-1])) + 1 if len(sp) > 2 else 0
        ev["ball_contact"] = float(t[i])
        if category == "Defending" and re.search(r"tackle|challenge|lunge|poke|block|intercept", mv):
            ev["hit_start"] = max(0.0, float(t[i]) - 0.12)
            ev["hit_end"] = min(1.0, float(t[i]) + 0.12)
    ev["ball_contact"] = round(ev["ball_contact"], 3)
    ev["hit_start"] = round(ev["hit_start"], 3)
    ev["hit_end"] = round(ev["hit_end"], 3)
    return ev


# ----------------------------------------------------------------------------------------------- retexture (#546)
TEXTURES = os.path.join(HERE, "library_owned", "src", "meshy", "textures")
ARENA_PLAYER = os.path.abspath(os.path.join(HERE, "..", "arena-fc", "Data", "models", "soccer_player.glb"))
MAPS = ("base_color", "metallic", "roughness", "normal")


def load_texture_prompts(path):
    d = json.load(open(path, encoding="utf-8"))
    check_texture_prompts(d)
    return d


def check_texture_prompts(d):
    """#546's rules: no real club or brand crests, sponsors or kit designs; never an image style input."""
    bad = []
    terms = [t.lower() for t in d.get("rules", {}).get("forbid_terms", [])]
    for part, p in d["parts"].items():
        low = p["prompt"].lower()
        bad += ["%s: forbidden term %r" % (part, t) for t in terms if re.search(r"\b%s\b" % re.escape(t), low)]
        if p.get("image_style_url") or p.get("multiview_image_urls"):
            bad.append("%s: image style inputs are not allowed (no FC 25 footage or kit photos)" % part)
        if len(p["prompt"]) > 800:
            bad.append("%s: prompt is %d characters (800 max)" % (part, len(p["prompt"])))
    if bad:
        raise SystemExit("prompt file refused:\n  " + "\n  ".join(bad))
    return True


def texture_jobs(spec, parts, identities):
    """(part, identity) pairs: kit parts once (one map set per garment type, from the first identity), skin per identity."""
    jobs = []
    for part in parts:
        if part not in spec["parts"]:
            raise SystemExit("no prompt for part %r (have: %s)" % (part, ", ".join(spec["parts"])))
        ids = identities if spec["parts"][part].get("per_identity") else identities[:1]
        jobs += [(part, i) for i in ids]
    return jobs


def texture_dir(part, identity, spec_part, root=TEXTURES):
    return os.path.join(root, part, identity) if spec_part.get("per_identity") else os.path.join(root, part)


def run_retexture(a, client=None, log=print):
    spec = load_texture_prompts(a.prompt_file)
    parts = [p.strip() for p in a.part.split(",") if p.strip()]
    ids = [i.strip() for i in (a.identity or "v0").split(",") if i.strip()]
    jobs = texture_jobs(spec, parts, ids)
    root = os.path.abspath(a.out or TEXTURES)
    if not a.force:
        jobs = [(p, i) for p, i in jobs if not os.path.isfile(os.path.join(texture_dir(p, i, spec["parts"][p], root),
                                                                         "provenance.json"))]
    res = lambda p: a.resolution or spec["parts"][p].get("resolution", "2k")
    credits = sum(MZ.retexture_cost(res(p)) for p, _ in jobs)
    log("retexture: %d map sets, %d credits (%s)" % (len(jobs), credits, ", ".join("%s/%s@%s" % (p, i, res(p))
                                                                                    for p, i in jobs) or "nothing to do"))
    if a.dry_run or not jobs:
        return 0
    if a.max_credits is not None and credits > a.max_credits:
        raise SystemExit("would use %d credits, over --max-credits %d" % (credits, a.max_credits))
    from . import tailor as T
    client = client or MZ.Client()
    bal = client.balance().get("balance")
    if bal is not None and bal < credits:
        raise SystemExit("needs %d credits, the account has %d" % (credits, bal))
    import hashlib
    for part, ident in jobs:
        sp = spec["parts"][part]
        got = T.read_parts(a.glb, ident + "_")
        if sp["mesh"] not in got:
            log("%s/%s: no %s%s mesh in %s, skipped" % (part, ident, ident + "_", sp["mesh"], a.glb)); continue
        P = got[sp["mesh"]]
        uri, glb = MZ.glb_data_uri(P.V, P.F, P.UV, P.N, name=part)
        body = MZ.retexture_body(uri, sp["prompt"], res(part), spec.get("ai_model", "latest"))
        t = client.retexture(body)
        out = texture_dir(part, ident, sp, root)
        os.makedirs(out, exist_ok=True)
        tex = (t.get("texture_urls") or [{}])[0]
        saved = {}
        for m in MAPS:
            if tex.get(m):
                saved[m] = os.path.basename(client.download(tex[m], os.path.join(out, m + ".png")))
        prov = {"part": part, "identity": ident if sp.get("per_identity") else None, "mesh": P.name,
                "mesh_sha256": hashlib.sha256(glb).hexdigest(), "triangles": int(len(P.F)), "source_glb": os.path.relpath(a.glb, HERE),
                "task_id": t.get("id"), "consumed_credits": t.get("consumed_credits"), "ai_model": body["ai_model"],
                "texture_resolution": body["texture_resolution"], "enable_original_uv": True, "enable_pbr": True,
                "prompt": sp["prompt"], "maps": saved, "finished_at": t.get("finished_at"),
                "licence": dict(LICENCE, source_url="https://www.meshy.ai (Retexture)",
                                notes="Generated with Meshy Retexture on the owner's paid plan from Sprite Forge's own "
                                      "mesh and UVs; the owner holds the rights and allows it in this project's repo "
                                      "and builds.")}
        with open(os.path.join(out, "provenance.json"), "w", encoding="utf-8") as f:
            json.dump(prov, f, indent=1)
        log("%s/%s: %s (%s credits)" % (part, ident, ", ".join(saved), t.get("consumed_credits")))
    return 0
