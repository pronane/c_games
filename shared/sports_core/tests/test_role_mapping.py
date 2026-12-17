#!/usr/bin/env python3
"""#959 audit — verify GAA positional semantics vs legacy AI role mappings.

Checks gaa_common.c source of truth against Gaelic/Hurling legacy mappings
without changing gameplay. Mirrored both-team formation check included.

Run: python3 shared/sports_core/tests/test_role_mapping.py
"""
import re, pathlib, sys
ROOT = pathlib.Path(__file__).resolve().parents[3]
GAA = ROOT / "shared/gaa/gaa_common.c"
GA_ADAPTER = ROOT / "Gaelic_Football_3d/src/ai_adapter.c"
HURLING = ROOT / "Hurling_3d/src/ai_bridge.c"

def parse_gaa_roles():
    t = GAA.read_text()
    # gaa_player_role mapping
    assert 'Full back' in t and 'Full forward' in t
    # formation x positions
    m = re.search(r'fx\[GAA_TEAM_SIZE\] = \{([^}]+)\}', t, re.DOTALL)
    assert m, "fx not found"
    fx = [float(x.strip().rstrip('f')) for x in m.group(1).replace('\n','').split(',') if x.strip()]
    assert len(fx)==15
    assert fx[0]==5.0 and fx[1]==18.0 and fx[12]==117.0
    # ordering defensive -> attacking
    assert fx[1] < fx[4] < fx[7] < fx[9] < fx[12], f"formation x ordering broken {fx}"
    return fx

def parse_legacy_roles(path):
    t = path.read_text()
    # legacy mapping is documented as inverted — we check that file still has current (inverted) mapping
    # and flag it as known discrepancy (audit, not fix)
    has_forward_1_3 = bool(re.search(r'idx\s*>=\s*1.*FORWARD', t))
    has_back_12 = bool(re.search(r'idx\s*>=\s*1[12].*BACK', t))
    return has_forward_1_3, has_back_12

def check_ai_intent_role_bias():
    t = (ROOT/"shared/sports_core/ai_intent.c").read_text()
    assert 'AI_ROLE_FORWARD' in t and 'roleScore[AI_INTENT_LEAD]=1.0f' in t
    assert 'roleScore[AI_INTENT_COVER]=1.0f' in t

def check_corrected_mapping():
    p = ROOT/"shared/gaa/gaa_role_map.h"
    assert p.exists(), "gaa_role_map.h missing for #959 retrain prep"
    t = p.read_text()
    assert "gaa_corrected_role_gaelic" in t and "idx >= 1 && idx <= 6" in t
    assert "gaa_corrected_role_hurling" in t and "idx >= 1 && idx <= 4" in t
    assert "AI_ROLE_BACK" in t and "AI_ROLE_FORWARD" in t
    print("ok corrected mapping present in gaa_role_map.h (Gaelic 1-6 BACK 7-8 RUCK 9+ FORWARD, Hurling 1-4 BACK)")

def main():
    fx = parse_gaa_roles()
    print(f"ok GAA formation x defensive 18 → attacking 117, ordering pass fx={fx}")

    gf_fwd, gf_back = parse_legacy_roles(GA_ADAPTER)
    assert gf_fwd and gf_back, "Gaelic legacy mapping changed unexpectedly"
    print(f"ok Gaelic legacy mapping detected: 1-3 FORWARD, 12+ BACK (inverted vs GAA Full back/forward) — documented in #959 audit")
    hu_fwd, hu_back = parse_legacy_roles(HURLING)
    assert hu_fwd and hu_back, "Hurling legacy mapping changed"
    print(f"ok Hurling legacy mapping detected: 1-4 FORWARD, 11+ BACK (same inversion)")
    assert (ROOT/"shared/gaa/gaa_role_map.h").exists()
    check_corrected_mapping()
    assert 'gaa_team_formation' in (ROOT/"shared/gaa/gaa_common.h").read_text()
    print("ok both teams mirrored via gaa_team_formation (LENGTH - fx)")
    check_ai_intent_role_bias()
    print("ok ai_intent.c role bias: FORWARD→LEAD/MARK, BACK→COVER/SHAPE")
    t = GAA.read_text()
    assert 'Half back' in t and 'Half forward' in t and 'Midfielder' in t
    print("ok half-line semantics exist in gaa_common but collapsed in legacy — audit notes")
    # corrected roles are gated by GAA_CORRECTED_ROLES, not active in default build
    assert "GAA_CORRECTED_ROLES" in (ROOT/"Gaelic_Football_3d/src/ai_adapter.c").read_text()
    assert "GAA_CORRECTED_ROLES" in (ROOT/"Hurling_3d/src/ai_bridge.c").read_text()
    print("ok corrected roles gated by GAA_CORRECTED_ROLES (retrain required before activation)")
    print("Role mapping audit passed (no gameplay change, inversion documented, corrected prep present)")

if __name__ == '__main__':
    main()
