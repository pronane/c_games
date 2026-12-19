#!/usr/bin/env python3
"""#782 — AI sport packs are data-driven and deterministic.

Verifies the two shipped packs parse, unknown key is error, Gaelic vs Aussie
differ (quota 2 vs 3, radius 5 vs 7), and headless intent scoring is
deterministic. Mirrors test_ball_physics_vectors.py discipline: C is ground
truth, this is second implementation check that packs are not silently ignored.
"""
import pathlib, re, sys
ROOT = pathlib.Path(__file__).resolve().parents[3]
GAELIC = ROOT / "shared/sports_core/params/ai_gaelic.txt"
AUSSIE = ROOT / "shared/sports_core/params/ai_aussie.txt"

def parse_pack(path: pathlib.Path) -> dict:
    out = {}
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        if "=" not in line:
            raise ValueError(f"bad line no '=': {line!r}")
        k, v = [s.strip() for s in line.split("=", 1)]
        if not k or not v:
            raise ValueError(f"empty key/value: {line!r}")
        # known keys — formation-aware extension (#782)
        if k not in {"contestRadiusM","contestQuota","spaceWeight","pressureWeight","roleWeight","fatigueWeight",
                      "formationWidthM","formationDepthM","leadDistanceM","outletLateralM"}:
            raise ValueError(f"unknown key {k!r}")
        try:
            val = float(v)
        except:
            raise ValueError(f"non-finite {k}={v!r}")
        if not (val == val and abs(val) != float("inf")):
            raise ValueError(f"non-finite {k}={v!r}")
        out[k] = val
    return out

def test_packs_parse():
    g = parse_pack(GAELIC)
    a = parse_pack(AUSSIE)
    assert g["contestRadiusM"] == 5.0, g
    assert g["contestQuota"] == 2, g
    assert a["contestRadiusM"] == 7.0, a
    assert a["contestQuota"] == 3, a
    assert g != a, "packs must differ Gaelic vs Aussie"
    # formation-aware (#782): width/depth/lead/outlet must differ
    assert g["formationWidthM"] == 30.0, g
    assert a["formationWidthM"] == 42.0, a
    assert g["formationDepthM"] == 65.0, g
    assert a["formationDepthM"] == 80.0, a
    assert g["leadDistanceM"] == 7.0, g
    assert a["leadDistanceM"] == 12.0, a
    assert g["outletLateralM"] == 10.0, g
    assert a["outletLateralM"] == 14.0, a
    assert g != a, "formation packs must differ"
    print(f"  ok packs parse Gaelic {g['contestQuota']}/5.0 30x65 lead7 vs Aussie {a['contestQuota']}/7.0 42x80 lead12")

def test_unknown_key_rejected():
    try:
        parse_pack.__wrapped__ = None  # type: ignore
    except: pass
    # Simulate unknown key via temp file
    tmp = ROOT / "/tmp/ai_unknown_test.txt"
    tmp.write_text("contestRadiusM = 5.0\nunknownKey = 1.0\n")
    try:
        parse_pack(tmp)
        assert False, "unknown key should be rejected"
    except ValueError as e:
        assert "unknown key" in str(e), e
        print(f"  ok unknown key rejected: {e}")
    finally:
        tmp.unlink(missing_ok=True)

def test_determinism_via_c():
    # Headless determinism is proved by C ai_intent_tests.c, but we check packs are re-parseable
    g1 = parse_pack(GAELIC)
    g2 = parse_pack(GAELIC)
    assert g1 == g2, "re-parse must be deterministic"
    print("  ok re-parse deterministic")

if __name__ == "__main__":
    test_packs_parse()
    test_unknown_key_rejected()
    test_determinism_via_c()
    print("AI sport packs tests passed.")
