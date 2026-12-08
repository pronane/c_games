#!/usr/bin/env python3
"""Create a small, short MP4 preview in GitHub check output, not a full artifact."""
import argparse
import base64
import hashlib
import json
import re
import subprocess
import tempfile
from pathlib import Path

MAX_TEXT = 60000
KICK_LEAD_S = 0.3   # lead-in before a take's action start in the kick-detail cut


def build_payload(video, label, sha, run_id, repository, ffmpeg='ffmpeg', hand_crop=False, foot_detail=False, sole_detail=False, hand_detail=False, grip_detail=False, kick_detail=False, anchor_time=None):
    if not re.fullmatch(r'[a-z0-9-]{1,48}', label): raise ValueError('invalid label')
    if not re.fullmatch(r'[0-9a-f]{40}', sha) or not str(run_id).isdigit(): raise ValueError('invalid workflow identity')
    if not re.fullmatch(r'[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+', repository): raise ValueError('invalid repository')
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / 'preview.mp4'
        if sum(bool(x) for x in (hand_crop, foot_detail, sole_detail, hand_detail, grip_detail, kick_detail)) > 1: raise ValueError('crop modes are mutually exclusive')
        start, duration, fps = (1.7, 2.0, 24) if kick_detail else (20.3, 1.2, 24) if grip_detail else (4.5, 1.2, 24) if hand_detail else (4.5, .8, 20) if sole_detail else (4.2, 1.4, 15) if foot_detail else (4, 3, 12)
        if anchor_time is not None:
            if not kick_detail: raise ValueError('anchor_time only applies to --kick-detail')
            # Cut from the moment this take starts its own action (the capture log's begin
            # video_t) with a short lead-in. The old fixed 1.7 s asked every mode to show the
            # same wall-clock moment, but the takes start at different clip phases, so the
            # shipped Meshy row began past its plant while the legacy row began before it (#692).
            start = max(0.0, round(float(anchor_time) - KICK_LEAD_S, 2))
        settings = ((640, 32), (480, 35), (400, 38), (320, 41)) if hand_detail or sole_detail or grip_detail or kick_detail else ((480, 32), (400, 35), (320, 38), (256, 41)) if foot_detail else ((320, 35), (256, 38), (192, 41))
        for width, crf in settings:
            filt = (f'crop=400:260:350:100,scale={width}:-2,fps={fps}' if hand_detail else f'crop=500:360:280:70,scale={width}:-2,fps={fps}' if hand_crop else f'scale={width}:-2,fps={fps}')
            subprocess.run([ffmpeg, '-v', 'error', '-ss', str(start), '-i', str(video), '-t', str(duration), '-vf', filt,
                            '-an', '-c:v', 'libx264', '-preset', 'veryslow', '-crf', str(crf),
                            '-movflags', '+faststart', '-y', str(out)], check=True)
            data = out.read_bytes()
            if len(data) < 12 or data[4:8] != b'ftyp': raise ValueError('invalid MP4 preview')
            text = json.dumps({'format': 1, 'run_id': str(run_id), 'label': label, 'start': start,
                               'duration': duration, 'fps': fps, 'width': width, 'hand_crop': hand_crop, 'hand_detail': hand_detail, 'grip_detail': grip_detail, 'kick_detail': kick_detail,
                               'anchor_time': None if anchor_time is None else float(anchor_time), 'anchor_lead': KICK_LEAD_S if anchor_time is not None else None,
                               'sha256': hashlib.sha256(data).hexdigest(),
                               'mp4_base64': base64.b64encode(data).decode('ascii')}, separators=(',', ':'))
            if len(text) <= MAX_TEXT:
                return {'name': f'Motion review preview: {label}', 'head_sha': sha,
                        'external_id': str(run_id), 'status': 'completed', 'conclusion': 'neutral',
                        'details_url': f'https://github.com/{repository}/actions/runs/{run_id}',
                        'output': {'title': f'Low-resolution motion preview: {label}',
                                   'summary': f'{duration} seconds at {fps} fps; compressed preview only. Full video remains in the artifact.', 'text': text}}
    raise ValueError('preview exceeds check output size limit')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('video', type=Path); p.add_argument('--label', required=True)
    p.add_argument('--sha', required=True); p.add_argument('--run-id', required=True)
    p.add_argument('--repository', required=True); p.add_argument('--ffmpeg', default='ffmpeg')
    p.add_argument('--hand-crop', action='store_true')
    p.add_argument('--foot-detail', action='store_true', help='shorter, higher-resolution fixed-camera pass')
    p.add_argument('--sole-detail', action='store_true', help='short high-resolution fixed-camera sole pass')
    p.add_argument('--hand-detail', action='store_true', help='shorter, closer 24 fps hand crop')
    p.add_argument('--grip-detail', action='store_true', help='short sprint-carry review from the 30 fps motion script')
    p.add_argument('--kick-detail', action='store_true', help='real-input kick review around the release')
    p.add_argument('--anchor-time', type=float, default=None,
                   help='seconds into the video where this take starts its kick action; the kick-detail cut begins a lead before it')
    a = p.parse_args()
    print(json.dumps(build_payload(a.video, a.label, a.sha, a.run_id, a.repository, a.ffmpeg, a.hand_crop, a.foot_detail, a.sole_detail, a.hand_detail, a.grip_detail, a.kick_detail, a.anchor_time)))

if __name__ == '__main__': main()
