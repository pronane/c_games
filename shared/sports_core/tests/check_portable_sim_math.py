#!/usr/bin/env python3
"""The match simulation may not call the maths library's sin, cos, atan2, hypot, exp or pow.

Their last bits differ between library versions, so the same match would go differently on another machine
(#989, and the Gaelic arc play on 24 December 2026). Use the am_ versions in portable_math.h. sqrtf is exact.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SIM = [
    'Gaelic_Football_3d/src/game.c', 'Gaelic_Football_3d/src/ai_adapter.c', 'Gaelic_Football_3d/src/shared_adapter.c',
    'Hurling_3d/src/game.c', 'Hurling_3d/src/ai_bridge.c', 'Hurling_3d/src/shared_adapter.c',
    'shared/gaa/gaa_common.c', 'shared/gaa/gaa_kernel.c', 'shared/sports_core/ai_intent.c',
    'shared/sports_core/ai_intent_ml.c', 'shared/sports_core/ball_physics.c', 'shared/sports_core/contest_impulse.c',
    'shared/sports_core/goal_defence.c', 'shared/sports_core/gaelic_keeper.c',
]
CALL = re.compile(r'(?<!\w)(a?(?:sin|cos|tan)h?|atan2|hypot|exp2?|expm1|pow|log(?:2|10|1p)?|cbrt)f?\s*\(')


def uses(text: str) -> list[tuple[int, str]]:
    text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)
    text = re.sub(r'//[^\n]*|"(?:\\.|[^"\\\n])*"', '', text)
    return [(text.count('\n', 0, m.start()) + 1, m.group(0)) for m in CALL.finditer(text)]


def main() -> int:
    assert uses('x = sinf(a);\n/* cosf(b) */ y = am_cosf(b) + sqrtf(c);') == [(1, 'sinf(')]
    bad = [f'{name}:{line}: {call}...) is not the same on every machine' for name in SIM
           for line, call in uses((ROOT / name).read_text(encoding='utf-8'))]
    print('\n'.join(bad) if bad else f'portable sim maths: {len(SIM)} files, no library transcendentals')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
