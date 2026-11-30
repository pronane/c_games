"""Sport-neutral fixed-tick capture integrity checks. No visual-quality verdict.
Run: python shared/sports_capture/validate.py CAPTURE_DIR
"""
import argparse
import hashlib
import json
from pathlib import Path


def validate(directory):
    root = Path(directory)
    recording = json.loads((root / 'recording.json').read_text())
    ticks = recording['ticksPerFrame']
    hz = recording['simulationHz']
    if not isinstance(ticks, int) or ticks < 1 or hz <= 0:
        raise ValueError('invalid capture cadence')
    frames = recording['frames']
    if not frames:
        raise ValueError('empty recording')
    previous = None
    for index, frame in enumerate(frames):
        if frame['index'] != index:
            raise ValueError('non-contiguous frame indices')
        for field in ('image', 'state'):
            path = (root / frame[field]).resolve()
            if not path.is_relative_to(root.resolve()):
                raise ValueError('capture path escapes recording')
            if hashlib.sha256(path.read_bytes()).hexdigest() != frame[field + 'Sha256']:
                raise ValueError('capture checksum mismatch')
        state = json.loads((root / frame['state']).read_text())
        if previous is not None and state['tick'] - previous != ticks:
            raise ValueError('simulation tick discontinuity')
        previous = state['tick']
    return {'frames': len(frames), 'simulationHz': hz, 'ticksPerFrame': ticks,
            'playbackFps': hz / ticks, 'sampledSimulationSeconds': len(frames) * ticks / hz,
            'visualAcceptance': 'not assessed', 'wallSeconds': recording.get('wallSeconds')}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('directory')
    print(json.dumps(validate(parser.parse_args().directory), indent=2))
