"""GitHub Actions annotations for the Arena FC quality-gate tools.

Every gate failure is printed as an ``::error`` workflow command so it shows on the PR's
Checks tab and in ``ci_status.py`` output, naming the measure, the value, the base value,
the allowed limit and the commit.  Outside GitHub Actions the same line is printed as plain
text, so local runs read the same way.  Dependency-free (stdlib only).
"""
from __future__ import annotations

import os
import sys


def _esc_data(s: str) -> str:
    return str(s).replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")


def _esc_prop(s: str) -> str:
    return _esc_data(s).replace(":", "%3A").replace(",", "%2C")


def _fmt(v) -> str:
    if v is None:
        return "n/a"
    if isinstance(v, float):
        return "%g" % round(v, 4)
    return str(v)


def sha() -> str:
    return (os.environ.get("GATE_SHA") or os.environ.get("GITHUB_SHA") or "local")[:12]


def message(gate: str, measure: str, value=None, base=None, limit=None, detail: str = "") -> str:
    parts = ["%s: %s" % (gate, measure), "value=%s" % _fmt(value)]
    if base is not None:
        parts.append("base=%s" % _fmt(base))
    if limit is not None:
        parts.append("limit=%s" % limit)
    parts.append("sha=%s" % sha())
    text = ", ".join(parts)
    return text + (" (%s)" % detail if detail else "")


def error(gate: str, measure: str, value=None, base=None, limit=None, detail: str = "", stream=None) -> str:
    """Print one gate failure; returns the message text."""
    stream = stream or sys.stdout
    text = message(gate, measure, value, base, limit, detail)
    if os.environ.get("GITHUB_ACTIONS") == "true":
        stream.write("::error title=%s::%s\n" % (_esc_prop("%s failed" % gate), _esc_data(text)))
    else:
        stream.write("GATE FAIL %s\n" % text)
    stream.flush()
    return text
