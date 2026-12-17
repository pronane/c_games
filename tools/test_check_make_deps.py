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
            matches = [line for line in lines if line.startswith("SIM_HDRS += ") and
                       all(header in line for header in check.HEADERS)]
            assert len(matches) == 1, f"fixture missing expected dependency group: {sport}"
            makefile.write_text(text.replace(matches[0], "", 1))
        failures = check.audit(root)
        for sport in check.SPORTS:
            assert any(sport in msg and "game.o" in msg for msg in failures), failures
        print("check_make_deps tests passed: old mtimes and missing dependencies")


if __name__ == "__main__":
    main()
