"""Sport fit profiles for gaelic-fit (#829).

One fit machinery (skin-weight transfer, kit/parts mapping, refusal rules) is
shared by every sport; a profile only declares what differs: the template
skeleton + clips to fit onto, the QA clip set, and the socket list that tells
the game where equipment attaches (hurley grip hand, helmet, ball carry).
Sockets are bone-anchored declarations only - no canonical asset is replaced.
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_ASSET_CONFIG = os.environ.get("SPRITE_FORGE_ASSET_CONFIG") or os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "config", "monorepo_motion_assets.json")


def _asset_config():
    """Optional repo integration map; standalone Sprite Forge needs no sibling repo."""
    import json
    try:
        with open(_ASSET_CONFIG, encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def _resolve_asset(sport, section):
    env_section = {"templates": "TEMPLATE", "motion_models": "MOTION_MODEL",
                   "clip_metadata": "CLIP_METADATA"}.get(section, section.upper())
    env_key = "SPRITE_FORGE_%s_%s" % (env_section, sport.upper())
    injected = os.environ.get(env_key)
    if injected:
        return os.path.abspath(injected)
    rel = _asset_config().get(section, {}).get(sport)
    return os.path.abspath(os.path.join(ROOT, rel)) if isinstance(rel, str) and rel else None

# qa target: the acceptance thresholds for a healthy fit (bone-distance ratio
# of skinned vertices to their dominant bone across clip samples).
QA_TARGET = {"bone_dist_ratio_median": 1.05, "bone_dist_ratio_p95": 1.05}

# Ball each sport plays (radius/clearance), matching the game constants:
# Gaelic BALL_R 0.11, hurling GAME_BALL_REST 0.0365 (sliotar), clearance 0.012.
BALL = {
    "gaelic": {"radius_m": 0.11, "clearance_m": 0.012},
    "hurling": {"radius_m": 0.0365, "clearance_m": 0.012},
    "aussie": {"radius_m": 0.11, "clearance_m": 0.012},
}

PROFILES = {
    "gaelic": {
        "label": "Gaelic football",
        "template_key": "gaelic",
        "qa_clips": ("idle", "run", "kick_run", "catch", "solo"),
        "sockets": [
            {"name": "ball_carry", "bone": "hand_l", "offset_m": [0, 0, 0],
             "note": "open-hand carry; ball clears the palm by fitted.grip clearance_m"},
            {"name": "ball_palm", "bone": "ball_l", "offset_m": [0, 0, 0],
             "note": "palm marker; wrapHand pushes finger chains outside the 0.11 m ball"},
        ],
    },
    "hurling": {
        "label": "Hurling",
        "template_key": "hurling",
        "qa_clips": ("idle", "jog", "strike_overhead"),   # idle / run / strike
        "sockets": [
            {"name": "helmet", "bone": "head", "offset_m": [0, 0, 0],
             "note": "helmet sits on the head bone"},
            {"name": "hurley_grip", "bone": "R_hand", "offset_m": [0, 0, 0],
             "note": "dominant-hand hurley grip"},
            {"name": "hurley", "bone": "hurley", "offset_m": [0, 0, 0],
             "note": "prop bone; the hurley stick rides here"},
            {"name": "ball_carry", "bone": "L_hand", "offset_m": [0, 0, 0],
             "note": "sliotar carry hand"},
        ],
    },
    "aussie": {
        "label": "Aussie rules",
        "template_key": "aussie",
        "qa_clips": ("idle", "run", "kick_run"),          # idle / run / strike
        "sockets": [
            {"name": "oval_ball_carry", "bone": "hand_l", "offset_m": [0, 0, 0],
             "note": "oval-ball carry hand"},
            {"name": "ball_palm", "bone": "ball_l", "offset_m": [0, 0, 0],
             "note": "palm marker"},
        ],
    },
}

PROFILE_NAMES = tuple(PROFILES)


def resolve(name, template_arg=None):
    """Return the profile dict with an absolute template path.

    An explicit template argument wins over the profile default, so the same
    fit machinery can be run against any compatible skeleton.
    """
    if name not in PROFILES:
        raise KeyError("unknown sport profile: %s" % name)
    p = dict(PROFILES[name])
    p["name"] = name
    p.pop("template_key", None)
    tmpl = template_arg or _resolve_asset(name, "templates")
    p["template_path"] = os.path.abspath(tmpl) if tmpl else None
    p["qa_target"] = dict(QA_TARGET)
    return p
