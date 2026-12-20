#!/usr/bin/env python3
"""#969 regression: Makefile deps must include ai_intent.h size changes."""
import pathlib, re
ROOT = pathlib.Path(__file__).resolve().parents[2]  # repo root
for sport in ["Gaelic_Football_3d", "Hurling_3d"]:
    path = ROOT / sport / "Makefile"
    text = path.read_text(encoding="utf-8")
    assert "SIM_HDRS" in text, f"{sport} Makefile missing SIM_HDRS"
    assert "ai_intent.h" in text, f"{sport} SIM_HDRS must include ai_intent.h (incremental rebuild after AiIntentConfig size change)"
    assert "ai_intent_ml.h" in text, f"{sport} SIM_HDRS must include ai_intent_ml.h"
print("Makefile deps include ai_intent headers — incremental rebuild safe")
