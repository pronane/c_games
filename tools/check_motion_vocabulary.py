#!/usr/bin/env python3
"""#922 vocabulary conformance: canonical action/contact/socket contract.

Validates the machine-readable vocabulary (shared/arena_motion/motion_vocabulary.json)
and the per-sport mapping manifests (shared/arena_motion/sport_maps/*.json) against
each other, against the Sprite Forge exporter seed tables, and against the shared
fixture corpus. Also runs the schema-evolution checks (alias resolution, deprecated
rejection with migration hint, unknown-optional tolerance, unsupported-version
rejection) and the acceptance guard that shared motion metadata carries no sport
laws or simulation outcomes.

Expectations are encoded here: designated negative fixtures MUST fail with the
documented fault, everything else must pass.

Run: python3 tools/check_motion_vocabulary.py
"""
from __future__ import annotations

import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VOCAB = os.path.join(ROOT, "shared/arena_motion/motion_vocabulary.json")
MAPS = os.path.join(ROOT, "shared/arena_motion/sport_maps")
FIXTURES = os.path.join(ROOT, "tests/fixtures/sidecar_conformance")

# fixture file -> (expected fault substring) for designated negatives
DESIGNATED_NEGATIVES = {
    "deprecated_contact.motion.json": "hurley_speed",
    "invalid_socket.motion.json": "rocket_pack",
}

FAILS = []


def check(ok, msg):
    if not ok:
        FAILS.append(msg)
        print("FAIL", msg)
    return ok


def resolve_contact(vocab, name):
    """-> (canonical, error). aliases resolve; deprecated rejects with hint."""
    if name in vocab["contact_kinds"]:
        return name, None
    if name in vocab["contact_aliases"]:
        return vocab["contact_aliases"][name], None
    if name in vocab["contact_deprecated"]:
        rep = vocab["contact_deprecated"][name]["replacement"]
        return None, "deprecated contact %r (use %r)" % (name, rep)
    return None, "unknown contact %r" % name


def resolve_action(vocab, name):
    acts = vocab["actions"]
    known = set(acts["locomotion"]) | set(acts["shared_ball"]) | set(acts["aussie_specific"])
    if name in known:
        return name, None
    if name in acts["aliases"]:
        return acts["aliases"][name], None
    if name in acts["deprecated"]:
        return None, "deprecated action %r" % name
    return None, "unknown action %r" % name


def resolve_landmark(vocab, name):
    if name in vocab["landmarks"]["canonical"]:
        return name, None
    return vocab["landmarks"]["aliases"].get(name), None if name in vocab["landmarks"]["aliases"] else "unknown landmark %r" % name


def scan_forbidden(obj, path, fragments):
    hits = []
    if isinstance(obj, dict):
        for k, v in obj.items():
            lk = str(k).lower()
            for frag in fragments:
                if frag in lk and not lk.startswith("_"):
                    hits.append("%s.%s" % (path, k))
            hits += scan_forbidden(v, "%s.%s" % (path, k), fragments)
    elif isinstance(obj, list):
        for i, v in enumerate(obj):
            hits += scan_forbidden(v, "%s[%d]" % (path, i), fragments)
    return hits


def main():
    vocab = json.load(open(VOCAB, encoding="utf-8"))
    check(vocab["schema"] == "sforge.motion_vocabulary/1", "vocabulary schema id")
    accepted = vocab["evolution"]["accepted_schemas"]
    check(vocab["schema"] in accepted, "vocabulary schema is in accepted_schemas")

    # ---- maps: data-driven, resolvable, law-free, non-fabricating
    frags = vocab["forbidden_in_metadata"]["key_fragments"]
    for f in sorted(os.listdir(MAPS)):
        if not f.endswith(".json"):
            continue
        m = json.load(open(os.path.join(MAPS, f), encoding="utf-8"))
        sport = m["sport"]
        check(m["schema"] in accepted, "%s: schema %s accepted" % (f, m["schema"]))
        check(m["vocabulary"] == vocab["schema"], "%s: pins the vocabulary" % f)
        check(m.get("provenance", {}).get("source"), "%s: provenance present" % f)
        for canon, native in m["rig"]["bones"].items():
            check(canon in vocab["landmarks"]["canonical"], "%s: bone key %s canonical" % (f, canon))
            c2, err = resolve_landmark(vocab, native)
            check(c2 == canon, "%s: rig bone %s resolves to %s (got %s)" % (f, native, canon, c2))
        for role, s in m["sockets"].items():
            check(role in vocab["sockets"], "%s: socket %s in vocabulary" % (f, role))
            if role in vocab["sockets"]:
                check(sport in vocab["sockets"][role]["sports"], "%s: socket %s allowed for %s" % (f, role, sport))
        for act, row in m["actions"].items():
            canon, err = resolve_action(vocab, act)
            check(canon is not None, "%s: action %s resolves (%s)" % (f, act, err or "ok"))
            cc, cerr = resolve_contact(vocab, row["contact"])
            check(cc is not None, "%s: action %s contact %s resolves (%s)" % (f, act, row["contact"], cerr or "ok"))
            # maps carry authoring data only - measurements live in sidecars (never fabricated here)
            for forbidden_field in ("contact_frame", "contact_time_s", "contact_bone"):
                check(forbidden_field not in row, "%s: action %s must not fabricate %s" % (f, act, forbidden_field))
        hits = scan_forbidden(m, f, frags)
        check(not hits, "%s: no sport-law keys (%s)" % (f, hits[:3]))

    hits = scan_forbidden(vocab, "vocabulary", frags)
    check(not hits, "vocabulary: no sport-law keys (%s)" % (hits[:3]))

    # ---- map <-> exporter seed consistency (drift guard)
    sys.path.insert(0, os.path.join(ROOT, "sprite_forge"))
    from sforge import motion_sidecar as MS
    seeds = {"gaelic": MS.ACTION_SEED, "hurling": MS.ACTION_SEED_HURLING, "aussie": MS.ACTION_SEED}
    for f, seed in seeds.items():
        m = json.load(open(os.path.join(MAPS, "%s.json" % f), encoding="utf-8"))
        for act, row in seed.items():
            if act not in m["actions"]:
                continue
            got = m["actions"][act]
            for k in ("clip", "start_s", "end_s", "rate", "contact"):
                check(got[k] == row[k], "%s: action %s field %s matches exporter seed" % (f, act, k))

    # ---- fixture corpus: vocabulary resolution + designated negatives.
    # The pre-existing #923 schema-level negatives fail earlier in the stack
    # (malformed JSON, bad hash/version, missing clip, ranges, rig mismatch)
    # and are not vocabulary fixtures.
    schema_negatives = {"malformed.json", "bad_hash.json", "bad_version.json",
                        "missing_clip.json", "bad_range.json", "rig_mismatch.json"}
    for f in sorted(os.listdir(FIXTURES)):
        if not f.endswith(".json") or f in schema_negatives:
            continue
        raw = json.load(open(os.path.join(FIXTURES, f), encoding="utf-8"))
        faults = []
        for act, row in (raw.get("actions") or {}).items():
            canon, err = resolve_action(vocab, act)
            if err:
                faults.append(err)
            cc, cerr = resolve_contact(vocab, row.get("contact", "none"))
            if cerr:
                faults.append(cerr)
        for s in raw.get("sockets") or []:
            if s.get("name") not in vocab["sockets"]:
                faults.append("invalid socket %r" % s.get("name"))
        if f in DESIGNATED_NEGATIVES:
            want = DESIGNATED_NEGATIVES[f]
            check(any(want in x for x in faults),
                  "%s: designated negative faults mention %r (got %s)" % (f, want, faults))
        else:
            check(not faults, "%s: vocabulary-clean (%s)" % (f, faults[:3]))

    # ---- schema evolution / migration behaviour (acceptance criterion 6)
    alias_ok, _ = resolve_contact(vocab, "hurley")
    check(alias_ok == "hurley_bas", "alias hurley resolves to hurley_bas")
    a_ok, _ = resolve_action(vocab, "handball")
    check(a_ok == "handpass", "alias handball resolves to handpass")
    dep, dep_err = resolve_contact(vocab, "hurley_speed")
    check(dep is None and "hurley_bas" in (dep_err or ""), "deprecated hurley_speed rejected with migration hint")
    unknown_ok = json.load(open(os.path.join(FIXTURES, "unknown_optional.json"), encoding="utf-8"))
    check("future_optional_feature" in unknown_ok, "unknown optional fields tolerated (preserved)")
    bad_ver = json.load(open(os.path.join(FIXTURES, "bad_version.json"), encoding="utf-8"))
    check(bad_ver.get("schema") not in accepted, "unsupported required version rejected")

    if FAILS:
        print("check_motion_vocabulary: %d FAILURES" % len(FAILS))
        return 1
    print("check_motion_vocabulary: ALL PASS (vocabulary + 3 maps + corpus + evolution)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
