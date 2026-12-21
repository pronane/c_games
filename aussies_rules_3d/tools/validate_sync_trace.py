#!/usr/bin/env python3
"""Archive Aussie trace validation evidence using the shared validator."""
import json
import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'shared' / 'arena_motion'))
from trace_validator import validate_trace


def main():
    source = Path(sys.argv[1])
    report_path = source.with_name('sync-trace-default-report.json')
    try:
        report = validate_trace(json.loads(source.read_text()))
    except (OSError, ValueError, TypeError, KeyError) as exc:
        report = {'valid': False, 'errors': [str(exc)], 'warnings': [], 'metrics': {}}
    report['evidence'] = {
        'sha': os.environ.get('GITHUB_SHA', ''),
        'run_id': os.environ.get('GITHUB_RUN_ID', ''),
        'job': os.environ.get('GITHUB_JOB', ''),
        'trace': source.name,
        'command': 'python3 tools/validate_sync_trace.py build/pressure/sync-trace-default.json',
        'limitations': ['default mode only', 'root visibility is not pixel visibility',
                        'no joint/contact timing observations; declared root/prop coordinates are not contact eligibility',
                        'scripted inputs, not real-input capture'],
    }
    report_path.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    summary = json.dumps({'valid': report['valid'], 'scenario': report.get('scenario'),
                          'metrics': report['metrics'], 'errors': report['errors']})
    if os.environ.get('GITHUB_ACTIONS') == 'true':
        summary = summary.replace('%', '%25').replace('\r', '%0D').replace('\n', '%0A')
        print(f"::{'notice' if report['valid'] else 'error'} title=Aussie synchronized trace::{summary}")
    else:
        print(summary)
    return 0 if report['valid'] else 1


if __name__ == '__main__':
    sys.exit(main())
