#!/usr/bin/env python3
"""#830 capture shotlist + owner-review packet.

    python tools/check_review_shotlist.py --emit DIR        # shotlist skeleton for a capture session
    python tools/check_review_shotlist.py --audit DIR       # what is captured / missing (exit 1 with --require-all)
    python tools/check_review_shotlist.py --packet DIR      # owner review sheet (never marks anything accepted)

The required captures come from review_shotlist.json (close-up, broadcast,
action, identity sheet, face grid, performance - the #830 acceptance items).
A captured shot is a file `DIR/<sport>/<shot_id>.<ext>` with a sidecar
`DIR/<sport>/<shot_id>.meta.json` (captured/device/build/settings/notes/
provenance). The packet lists every shot with empty verdict fields: a shot
counts as reviewed only when a HUMAN verdict is recorded - this tooling
never claims visual acceptance (#830 constraint).
"""
from __future__ import annotations

import json
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPEC = os.path.join(HERE, "review_shotlist.json")


def load_spec():
    with open(SPEC, encoding="utf-8") as f:
        return json.load(f)


def shot_files(root, sport, shot):
    d = os.path.join(root, sport)
    if not os.path.isdir(d):
        return None, None
    for ext in shot["accepts"]:
        p = os.path.join(d, "%s.%s" % (shot["id"], ext))
        if os.path.isfile(p):
            side = os.path.join(d, "%s.meta.json" % shot["id"])
            return p, (side if os.path.isfile(side) else None)
    return None, None


# ---------------------------------------------------------------- emit

def emit(root):
    spec = load_spec()
    os.makedirs(root, exist_ok=True)
    lines = ["# #830 capture shotlist", "",
             "Bar: %s" % spec["bar"], "",
             "One folder per sport. A shot is captured when `%s` exists next to its "
             "`%s` sidecar. Fill the sidecar honestly; the review packet is generated "
             "with --packet and reviewed by a human." % ("<shot_id>.<ext>", "<shot_id>.json"), ""]
    made = 0
    for sport in spec["sports"]:
        d = os.path.join(root, sport)
        os.makedirs(d, exist_ok=True)
        lines.append("## %s" % sport)
        for shot in spec["shots"]:
            if not shot["per_sport"]:
                continue
            side = os.path.join(d, "%s.meta.json" % shot["id"])
            if not os.path.exists(side):
                with open(side, "w", encoding="utf-8") as f:
                    json.dump({k: ("" if k != "captured" else None) for k in
                               ("captured", "device", "build", "settings", "notes", "provenance")},
                              f, indent=1)
                    f.write("\n")
                made += 1
            lines.append("- [ ] **%s** — %s  \n  acceptance: %s  \n  provenance: %s  \n  file: `%s.%s` + `%s.meta.json`"
                         % (shot["id"], shot["what"], shot["acceptance"], shot["provenance"],
                            shot["id"], shot["accepts"][0], shot["id"]))
        lines.append("")
    with open(os.path.join(root, "README.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("shotlist written: %s (%d sidecars)" % (os.path.join(root, "README.md"), made))
    return 0


# ---------------------------------------------------------------- audit

def audit(root, require_all=False):
    spec = load_spec()
    missing, captured, noside = [], [], []
    for sport in spec["sports"]:
        for shot in spec["shots"]:
            if not shot["per_sport"]:
                continue
            p, side = shot_files(root, sport, shot)
            tag = "%s/%s" % (sport, shot["id"])
            if p is None:
                missing.append(tag)
            elif side is None:
                noside.append(tag)
            else:
                rec = json.load(open(side, encoding="utf-8"))
                if not rec.get("captured"):
                    noside.append(tag + " (sidecar has no captured date)")
                else:
                    captured.append(tag)
    print("review audit of %s: %d captured, %d missing, %d sidecar gaps"
          % (root, len(captured), len(missing), len(noside)))
    for t in captured:
        print("  ok     ", t)
    for t in noside:
        print("  sidecar", t)
    for t in missing:
        print("  MISSING", t)
    if require_all and (missing or noside):
        return 1
    return 0


# ---------------------------------------------------------------- packet

def packet(root):
    spec = load_spec()
    out = os.path.join(root, "review_packet.md")
    lines = ["# #830 owner review packet", "",
             "Bar: %s" % spec["bar"], "",
             "> Every row needs a human verdict. This packet never marks a shot accepted;",
             "> visual acceptance requires the owner's review of the attached captures.", "",
             "| sport | shot | captured | device | provenance | verdict | reviewer | date | notes |",
             "|---|---|---|---|---|---|---|---|---|"]
    for sport in spec["sports"]:
        for shot in spec["shots"]:
            if not shot["per_sport"]:
                continue
            p, side = shot_files(root, sport, shot)
            cap = "MISSING"
            dev = prov = ""
            if p and side:
                rec = json.load(open(side, encoding="utf-8"))
                cap = rec.get("captured") or "?"
                dev = rec.get("device") or ""
                prov = rec.get("provenance") or ""
            elif p:
                cap = "captured (no sidecar!)"
            lines.append("| %s | %s | %s | %s | %s |  |  |  |  |" % (sport, shot["id"], cap, dev, prov))
    lines += ["", "## Acceptance criteria this packet covers", ""]
    for shot in spec["shots"]:
        lines.append("- **%s**: %s — %s" % (shot["id"], shot["what"], shot["acceptance"]))
    lines += ["", "## Provenance record", "",
              "Per-shot provenance links live in the sidecars. Face provenance: the roster's "
              "`players[].face_provenance` + `face_notice`. AI-generated parts: "
              "`motion_library_owned/prompts_manifest.json` and the library `source.json` "
              "records (tool + prompt + reference images).", ""]
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("review packet written: %s" % out)
    return 0


def main(argv):
    for i, a in enumerate(argv):
        if a == "--emit" and i + 1 < len(argv):
            return emit(argv[i + 1])
        if a == "--audit" and i + 1 < len(argv):
            return audit(argv[i + 1], require_all="--require-all" in argv)
        if a == "--packet" and i + 1 < len(argv):
            return packet(argv[i + 1])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
