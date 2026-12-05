#!/usr/bin/env python3
"""Failure-path regressions; no C binary/display dependency."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import capture_runner as runner


def test_failures():
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        def run(name, script, **kwargs):
            return runner.run_capture_job('test', name, 'default',
                [sys.executable, '-c', script], str(root / name), **kwargs)
        missing = run('missing', 'pass', trace_path=str(root / 'absent.json'))
        assert not missing['passed'] and 'requested trace missing or empty' in missing['errors']
        empty = root / 'empty.json'
        empty.touch()
        assert not run('empty', 'pass', trace_path=str(empty))['passed']
        assert run('optional', 'pass')['passed']
        assert not run('nonzero', 'raise SystemExit(2)')['passed']
        timeout = run('timeout', 'import time; print("partial log",flush=True); time.sleep(10)', timeout=0.2)
        assert timeout['timed_out'] and timeout['returncode'] == 124 and not timeout['passed']
        assert 'partial log' in Path(timeout['log_path']).read_text()
        for name, body in [('invalid', '{'), ('wrong_type', '[]'), ('truthy', '{"acceptance_passed":"false"}')]:
            art = root / name
            art.mkdir()
            (art / 'capture_manifest.json').write_text(body)
            assert not run(name, 'pass')['passed']
        unavailable = runner.run_capture_job('test','exec','default',[str(root/'no-command')],str(root/'exec'))
        assert unavailable['returncode'] == 127 and not unavailable['passed']
        # CLI still writes a structured summary and exits nonzero on capture failure.
        summary = root / 'summary.json'
        result = subprocess.run([sys.executable, str(Path(runner.__file__)), '--client','test',
            '--scenario','missing','--artifact-dir',str(root/'cli'),'--trace-path',str(root/'absent'),
            '--summary-out',str(summary),'--',sys.executable,'-c','pass'],capture_output=True)
        assert result.returncode == 1
        assert json.loads(summary.read_text())['all_passed'] is False


if __name__ == '__main__':
    test_failures()
    print('Shared capture failure tests passed.')
