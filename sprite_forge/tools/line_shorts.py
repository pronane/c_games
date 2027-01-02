"""Gives every player of a squad that is already built a lining in his shorts (sforge/skinlod.line), so that no bare thigh shows through
them when he runs.  tools/build_faces does the same for the squads it makes.  Doing it twice changes nothing.

    python3 tools/line_shorts.py soccer_player.glb out.glb
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import skinlod as SL, tailor as T  # noqa: E402


def lined(P):
    """{part or part_lodN: Part} of one player -> the parts that changed."""
    out = {}
    for lv in ("", "_lod1", "_lod2"):
        b, s = P.get("body" + lv), P.get("shorts" + lv)
        if b is None or s is None:
            continue
        b2, s2 = SL.line(b, s, P["shorts"])
        if b2 is not b:
            out["body" + lv], out["shorts" + lv] = b2, s2
    return out


def main(src, out):
    names = [n.get("name", "") for n in T.read_glb(src)[0]["nodes"]]
    pre = sorted({m.group(1) for m in (re.match(r"(v\d+_)body$", n) for n in names) if m}, key=lambda s: int(s[1:-1]))
    by = {p: lined(T.read_parts(src, p)) for p in pre}
    T.replace_parts(src, out, {p: d for p, d in by.items() if d})
    print("%d of %d players lined -> %s" % (sum(bool(d) for d in by.values()), len(pre), out))


if __name__ == "__main__":
    main(*sys.argv[1:])
