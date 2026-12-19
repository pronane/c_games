#!/usr/bin/env python3
"""Regression tests for the incremental build-dependency checker."""
import os
from pathlib import Path
import tempfile

import check_make_deps as check


def main():
    with tempfile.TemporaryDirectory(prefix="test-sports-make-deps-") as tmp:
        root = Path(tmp)
        check.fixture(check.ROOT, root)
        # Header mtimes may be hours or years older than compiled objects.
        for header in check.HEADERS:
            os.utime(root / "shared" / "sports_core" / header, (1_000_000_000, 1_000_000_000))
        assert not check.audit(root), "old header timestamps must not cause false failures"

        # Remove the shared header group from SIM_HDRS in each isolated copy.
        for sport in check.SPORTS:
            makefile = root / sport / "Makefile"
            text = makefile.read_text()
            lines = text.splitlines(keepends=True)
            changed, lines_out = [], []
            for line in lines:
                if line.startswith(("SIM_HDRS :=", "SIM_HDRS +=")):
                    for header in check.HEADERS:
                        token = "../shared/sports_core/" + header
                        if token in line:
                            changed.append(header)
                            line = line.replace(token, "")
                    if sport == "Hurling_3d":
                        line = line.replace("src/ai_bridge.h", "")
                # Preserve all unrelated prerequisites and rules.
                lines_out.append(line)
            assert set(changed) == set(check.HEADERS), (sport, changed)
            makefile.write_text("".join(lines_out))
        failures = check.audit(root)
        for sport in check.SPORTS:
            assert any(sport in msg and "game.o" in msg for msg in failures), failures
        assert any("Hurling_3d" in msg and "ai_bridge.h" in msg and "game.o" in msg
                   for msg in failures), failures
        print("check_make_deps tests passed: old mtimes and missing dependencies")


if __name__ == "__main__":
    main()
