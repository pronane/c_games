#!/usr/bin/env python3
"""#830 provenance audit: provenance and prompts recorded in the library manifest.

    python tools/check_library_provenance.py                # audit, exit 1 on gaps
    python tools/check_library_provenance.py --write-manifest
                                                            # (re)build prompts_manifest.json
    python tools/check_library_provenance.py roster.json    # + audit a roster's face provenance

Checks (acceptance: "Assets are generated or ingested through Sprite Forge,
with provenance and prompts recorded in the library manifest" + "a recorded
provenance for every face"):

1 library asset dirs (rigs/props/outfits/models/environments) have a valid
  licence.json record (sforge.library.validate_licence)
2 generated / imported assets record their source (source.json next to the
  asset: original path + sha256); authored in-repo samples are exempt
3 every Meshy clip in motion_library_owned/ has a first-class prompt record
  in motion_library_owned/prompts_manifest.json (generator, prompt text,
  prompt file, move key) and the text matches the prompt catalogue
4 every ingested Meshy hero / prop (a dir with prompts.json) records prompt
  fields in its manifest record
5 roster.json (when passed): every player records face provenance -
   generator, the synthetic look keys, synthetic=true, no_real_likeness=true

The manifest (motion_library_owned/prompts_manifest.json) is the
machine-readable prompt + provenance record for generated clips; the clips
themselves stay untouched (their keyframes are large).
"""
from __future__ import annotations

import json
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)

from sforge.library import validate_licence  # noqa: E402

OWNED = os.path.join(HERE, "motion_library_owned")
CATALOGUES = os.path.join(HERE, "game_packs", "meshy")
MANIFEST = os.path.join(OWNED, "prompts_manifest.json")
PROMPT_MOVE_KEYS = ("prompt", "texture_prompt")
GENERATOR = "meshy text-to-motion (Sprite Forge forge.py meshy)"


# ---------------------------------------------------------------- helpers

def catalogues():
    """move key -> list of (catalogue file, prompt text)"""
    out = {}
    for f in sorted(os.listdir(CATALOGUES)):
        if not f.endswith(".json"):
            continue
        d = json.load(open(os.path.join(CATALOGUES, f)))
        for mv, spec in (d.get("moves") or {}).items():
            if isinstance(spec, dict) and spec.get("prompt"):
                out.setdefault(mv, []).append((f, spec["prompt"]))
                pre = d.get("clip_prefix") or ""      # packs that name their clips mz_<pack>_<move>
                if pre.startswith("mz_"):
                    out.setdefault(pre[3:] + mv, []).append((f, spec["prompt"]))
    return out


def clip_move_key(name):
    """mz_aussie_mark.json -> ('aussie_rules', 'mark') style matching"""
    base = name[3:-5] if name.startswith("mz_") and name.endswith(".json") else ""
    return base


def find_prompt(base, cats):
    """match mz_<pack>_<move>: prefer the move after a known pack prefix"""
    for p in ("aussie", "gaelic", "hurling", "rugby", "soccer", "props"):
        if base.startswith(p + "_") and base[len(p) + 1:] in cats:
            mv = base[len(p) + 1:]
            return mv, cats[mv]
    if base in cats:
        return base, cats[base]
    return None, []


# ---------------------------------------------------------------- checks

def _native_origin(d, name):
    """Recoverable in-repo generator for an asset with no source.json.

    True when the asset's own json records a generator hint
    (meta.generator / meta.source / meta.source_file) or the asset name is
    referenced by a builder script inside sforge/ or tools/ (test/audit
    scripts never count - they only mention names as fixtures).
    """
    hints = {}
    for cand in (os.path.join(d, "rig.json"),):
        if os.path.isfile(cand):
            try:
                meta = json.load(open(cand)).get("meta", {})
            except (OSError, ValueError):
                meta = {}
            for k in ("generator", "source", "source_file"):
                if meta.get(k):
                    hints[k] = meta[k]
    token = hints.get("generator")
    if token:
        tok = str(token).split()[0]
        for sub in ("sforge", "tools"):
            if os.path.isfile(os.path.join(HERE, sub, tok + ".py")):
                return True
    needle = name.encode("utf-8")
    for sub in ("sforge", "tools"):
        base = os.path.join(HERE, sub)
        if not os.path.isdir(base):
            continue
        for fn in sorted(os.listdir(base)):
            if not fn.endswith(".py") or fn.startswith(("test_", "check_")):
                continue
            try:
                if needle in open(os.path.join(base, fn), "rb").read():
                    return True
            except OSError:
                continue
    return bool(hints)


def check_library(gaps, lib_root=None):
    lib = lib_root or os.path.join(HERE, "library")
    man_p = os.path.join(lib, "library.json")
    if not os.path.isfile(man_p):
        gaps.append("library/library.json missing (run forge.py library scan)")
        return
    for a in json.load(open(man_p))["assets"]:
        d = os.path.join(lib, a["path"])
        lic_p = os.path.join(d, "licence.json") if os.path.isdir(d) else None
        if lic_p and os.path.isfile(lic_p):
            problems = validate_licence(json.load(open(lic_p)))
            if problems:
                gaps.append("library %s: licence.json %s" % (a["path"], problems))
        else:
            # kits store the licence inside <name>.json
            flat = os.path.join(lib, a["kind"], a["name"] + ".json")
            if os.path.isfile(flat):
                problems = validate_licence(json.load(open(flat)).get("licence") or {})
                if problems:
                    gaps.append("library %s: licence %s" % (a["path"], problems))
            else:
                gaps.append("library %s: no licence record" % a["path"])
        # generated / imported assets need source provenance
        if os.path.isdir(d):
            blob = json.dumps(json.load(open(lic_p))) if lic_p and os.path.isfile(lic_p) else ""
            generated = any(w in blob.lower() for w in ("meshy", "generated", "import", "scan", "photogrammetr"))
            authored = "sprite forge" in blob.lower() or "sample" in a["name"]
            if generated and not authored and not os.path.isfile(os.path.join(d, "source.json")):
                gaps.append("library %s: generated/imported asset has no source.json" % a["path"])
            # unknown origin: the licence heuristic alone cannot vouch for an
            # asset with no source.json and no recoverable in-repo generator
            if not generated and not authored and not os.path.isfile(os.path.join(d, "source.json")):
                if not _native_origin(d, a["name"]):
                    gaps.append("library %s: unknown origin (no source.json, no generator "
                                "record and no in-repo builder references %r)" % (a["path"], a["name"]))
        # #830: ingested assets that name a generator record their prompt or reference images
        src_p = os.path.join(d, "source.json") if os.path.isdir(d) else None
        if src_p and os.path.isfile(src_p):
            src = json.load(open(src_p))
            if src.get("generator") and not (src.get("prompt") or src.get("prompt_file") or src.get("reference_images")):
                gaps.append("library %s: generator %r recorded without prompt or reference images"
                            % (a["path"], src["generator"]))
            for r in src.get("reference_images") or []:
                rp = os.path.join(d, "reference", r.get("name", ""))
                if not os.path.isfile(rp):
                    gaps.append("library %s: reference image %s missing" % (a["path"], r.get("name")))


def check_owned_clips(gaps, write=False):
    cats = catalogues()
    if not os.path.isfile(MANIFEST):
        gaps.append("motion_library_owned/prompts_manifest.json missing (run with --write-manifest)")
        man = {"format": "sforge.prompts-manifest", "version": 1, "clips": {}}
    else:
        man = json.load(open(MANIFEST))
    clips = man.setdefault("clips", {})
    names = sorted(f for f in os.listdir(OWNED) if f.startswith("mz_") and f.endswith(".json"))
    for f in names:
        mv, hits = find_prompt(clip_move_key(f), cats)
        rec = clips.get(f)
        if not rec:
            if write and mv:
                rec = {"generator": GENERATOR, "move": mv, "prompt_file": "game_packs/meshy/" + hits[0][0],
                       "prompt": hits[0][1], "source_url": "https://www.meshy.ai (Text to Motion)",
                       "licence": "LicenseRef-Owned-Meshy"}
                clips[f] = rec
            else:
                gaps.append("%s: no prompt record in prompts_manifest.json" % f)
                continue
        if rec.get("prompt") and mv:
            want = dict((fn, tx) for fn, tx in hits)
            if rec.get("prompt_file", "").split("/")[-1] in want and \
               want[rec["prompt_file"].split("/")[-1]] != rec["prompt"]:
                gaps.append("%s: prompt text drifted from its catalogue" % f)
        if not rec.get("prompt"):
            gaps.append("%s: prompt record has no prompt text" % f)
        if not rec.get("generator"):
            gaps.append("%s: prompt record has no generator" % f)
    for f in list(clips):
        if f not in names:
            gaps.append("prompts_manifest.json: stale entry %s" % f)
    if write:
        man["updated_by"] = "tools/check_library_provenance.py --write-manifest"
        json.dump(man, open(MANIFEST, "w"), indent=1)
        open(MANIFEST, "a").write("\n")
        print("wrote %s (%d clips)" % (os.path.relpath(MANIFEST, HERE), len(clips)))
    return len(names)


def check_ingested(gaps, lib_root=None):
    """library dirs with prompts.json (Meshy hero / prop) must record prompt fields"""
    lib = lib_root or os.path.join(HERE, "library")
    for root, _dirs, files in os.walk(lib):
        if "prompts.json" not in files:
            continue
        rec_p = None
        for cand in ("model.json", "environment.json"):
            if cand in files:
                rec_p = os.path.join(root, cand)
        if rec_p is None:
            continue
        rec = json.load(open(rec_p))
        blob = json.dumps(rec)
        if not any(k in blob for k in PROMPT_MOVE_KEYS):
            gaps.append("%s: ingested Meshy asset records no prompt fields" % os.path.relpath(root, HERE))


def check_roster(path, gaps):
    doc = json.load(open(path))
    for p in doc.get("players", []):
        fp = p.get("face_provenance") or {}
        name = p.get("name", "?")
        if not fp.get("synthetic") or not fp.get("no_real_likeness"):
            gaps.append("roster %s: face_provenance missing (synthetic + no_real_likeness)" % name)
        if not fp.get("generator"):
            gaps.append("roster %s: face_provenance has no generator" % name)
        if not fp.get("look"):
            gaps.append("roster %s: face_provenance has no look keys" % name)
    if not doc.get("face_notice"):
        gaps.append("roster %s: no top-level face_notice" % path)


def main(argv):
    write = "--write-manifest" in argv
    lib_root = None
    rest = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--library" and i + 1 < len(argv):
            lib_root = argv[i + 1]
            i += 2
            continue
        rest.append(a)
        i += 1
    gaps = []
    check_library(gaps, lib_root=lib_root)
    n = check_owned_clips(gaps, write=write)
    check_ingested(gaps, lib_root=lib_root)
    for a in rest:
        if a.endswith(".json") and not a.startswith("--"):
            check_roster(a, gaps)
    print("library provenance audit: %d Meshy clips, %d gaps" % (n, len(gaps)))
    for g in gaps:
        print("GAP:", g)
    return 1 if gaps else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
