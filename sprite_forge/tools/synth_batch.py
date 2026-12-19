#!/usr/bin/env python3
"""Synthetic squad, start to finish on a GPU pod (#736): generate N invented people, QA every portrait and body photo,
keep the best K with the skin tones balanced, and build each into a rigged, textured character.

    python3 tools/synth_batch.py --n 48 --keep 24 --seed 11 --out /root/sp2 [--workers 4] [--skip-gen]

Writes OUT/imgs (SDXL portraits + bodies + provenance), OUT/qa.json, OUT/selection.json and OUT/builds/<id>/out/*
(the layout tools/synth_squad.py reads).  Then, for a game:

    python3 tools/synth_squad.py SQUAD.glb OUT.glb OUT/builds --people OUT/imgs/people.json --ids <selection> \\
        --portraits OUT/imgs
"""
import argparse
import json
import os
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import synthpeople as SP  # noqa: E402


def _build(args):
    pid, body, portrait, root, height = args
    os.environ["OMP_NUM_THREADS"] = "1"
    try:
        rep = SP.build(body, portrait, root, pid, height_m=height, log=lambda *a: None)
        return pid, True, rep
    except Exception as e:                                   # one bad photo must not stop the batch
        return pid, False, repr(e)


def select(people, qa, keep):
    """round-robin over skin tones (lightest to darkest) so the squad is balanced, best QA first within a tone"""
    ok = [p for p in people if qa[p["id"]]["ok"]]
    by_tone = {}
    for p in ok:
        by_tone.setdefault(p["skin"], []).append(p)
    for v in by_tone.values():
        v.sort(key=lambda p: abs((qa[p["id"]]["portrait"] or {}).get("yaw", 0)))
    order = [t for t in SP.SKIN if t in by_tone]
    out = []
    while len(out) < keep and any(by_tone[t] for t in order):
        for t in order:
            if by_tone[t] and len(out) < keep:
                out.append(by_tone[t].pop(0))
    return out


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--n", type=int, default=48)
    a.add_argument("--keep", type=int, default=24)
    a.add_argument("--seed", type=int, default=11)
    a.add_argument("--out", required=True)
    a.add_argument("--workers", type=int, default=4)
    a.add_argument("--steps", type=int, default=40)
    a.add_argument("--skip-gen", action="store_true")
    a.add_argument("--body-retries", type=int, default=3)
    a.add_argument("--clean", action="store_true", help="clean-shaven people with very short hair (owner, 14 Dec): "
                   "the game's own hair and brows go on clean skin; portraits with facial hair or faint brows fail QA")
    args = a.parse_args()
    imgs = os.path.join(args.out, "imgs")
    if not args.skip_gen:
        SP.generate(SP.sample(args.n, args.seed, clean=args.clean), imgs, steps=args.steps)
    people = json.load(open(os.path.join(imgs, "people.json")))
    qa = {}
    for p in people:
        por, bod = (os.path.join(imgs, "%s_%s.png" % (p["id"], k)) for k in ("portrait", "body"))
        okp, whyp, np_ = SP.qa_portrait(por, clean=bool(p.get("clean")))
        okb, whyb, nb = SP.qa_body(bod)
        qa[p["id"]] = dict(ok=okp and okb, portrait=np_ if okp else {}, body=nb, why=whyp + whyb, portrait_why=whyp)
        print("%s %s %s" % (p["id"], "ok " if okp and okb else "NO ", "; ".join(whyp + whyb)), flush=True)
    # body photos fail far more than portraits (hands on hips, feet cut off: 5 Dec and 6 Dec batches): a person with
    # a good portrait gets up to --body-retries new body photos on other seeds before they are given up
    for k in range(1, args.body_retries + 1):
        redo = [p for p in people if qa[p["id"]]["portrait"] and not qa[p["id"]]["ok"]
                and not any("face" in w or "black" in w or "brows" in w or "jewellery" in w or "mouth" in w or "head" in w
                            for w in qa[p["id"]]["why"])]
        if not redo or sum(v["ok"] for v in qa.values()) >= args.keep or args.skip_gen and k == 1 and False:
            break
        print("body retry %d: %d people" % (k, len(redo)), flush=True)
        saved = open(os.path.join(imgs, "people.json")).read()
        SP.generate([dict(p, seed=p["seed"] + 7919 * k) for p in redo], imgs, steps=args.steps, kinds=("body",))
        open(os.path.join(imgs, "people.json"), "w").write(saved)        # generate() rewrote it for the subset
        for p in redo:
            okb, whyb, nb = SP.qa_body(os.path.join(imgs, p["id"] + "_body.png"))
            q = qa[p["id"]]
            q["body"], q["ok"] = nb, okb
            q["why"] = [w for w in q["why"] if w in q.get("portrait_why", [])] + whyb
            print("%s retry %d %s %s" % (p["id"], k, "ok " if okb else "NO ", "; ".join(whyb)), flush=True)
    json.dump(qa, open(os.path.join(args.out, "qa.json"), "w"), indent=1, default=float)
    chosen = select(people, qa, args.keep)
    json.dump([p["id"] for p in chosen], open(os.path.join(args.out, "selection.json"), "w"))
    print("selected %d of %d (%d passed QA)" % (len(chosen), len(people), sum(v["ok"] for v in qa.values())), flush=True)
    root = os.path.join(args.out, "builds")
    jobs = [(p["id"], os.path.join(imgs, p["id"] + "_body.png"), os.path.join(imgs, p["id"] + "_portrait.png"), root,
             p.get("height_m", 1.8)) for p in chosen]
    built = {}
    with ProcessPoolExecutor(args.workers) as ex:
        for fut in as_completed([ex.submit(_build, j) for j in jobs]):
            pid, ok, rep = fut.result()
            built[pid] = dict(ok=ok, report=rep)
            print("built %s %s" % (pid, "ok" if ok else "FAILED " + str(rep)[:200]), flush=True)
    json.dump(built, open(os.path.join(args.out, "builds.json"), "w"), indent=1, default=float)
    print("BATCH_DONE %d built" % sum(v["ok"] for v in built.values()), flush=True)


if __name__ == "__main__":
    main()
