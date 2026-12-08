#!/usr/bin/env python3
"""Round-trip and reject malformed API motion previews without network or ffmpeg."""
import json
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import review_video_payload as pack
import download_review_videos as unpack

raw = b'\x00\x00\x00\x18ftypisomtest'
def fake_run(cmd, check):
    Path(cmd[-1]).write_bytes(raw)

with tempfile.TemporaryDirectory() as tmp, patch.object(pack.subprocess, 'run', side_effect=fake_run):
    p = pack.build_payload('test', 'hands-before', 'a'*40, '123', 'owner/repo', hand_crop=True)
    detail = pack.build_payload('test', 'feet', 'a'*40, '123', 'owner/repo', foot_detail=True)
    info = json.loads(detail['output']['text'])
    assert info['start'] == 4.2 and info['duration'] == 1.4 and info['fps'] == 15 and info['width'] == 480
    sole = pack.build_payload('test', 'soles', 'a'*40, '123', 'owner/repo', sole_detail=True)
    info = json.loads(sole['output']['text'])
    assert info['start'] == 4.5 and info['duration'] == .8 and info['fps'] == 20 and info['width'] == 640
    hand = pack.build_payload('test', 'hand-detail', 'a'*40, '123', 'owner/repo', hand_detail=True)
    info = json.loads(hand['output']['text'])
    assert info['start'] == 4.5 and info['duration'] == 1.2 and info['fps'] == 24 and info['width'] == 640 and info['hand_detail']
    grip = pack.build_payload('test', 'grip', 'a'*40, '123', 'owner/repo', grip_detail=True)
    info = json.loads(grip['output']['text'])
    assert info['start'] == 20.3 and info['duration'] == 1.2 and info['fps'] == 24 and info['grip_detail']
    kick = pack.build_payload('test', 'kick-meshy', 'a'*40, '123', 'owner/repo', kick_detail=True)
    info = json.loads(kick['output']['text'])
    assert info['start'] == 1.7 and info['duration'] == 2.0 and info['fps'] == 24 and info['width'] == 640 and info['kick_detail']
    assert info['anchor_time'] is None and info['anchor_lead'] is None
    # Anchored on a take's own action start, the cut begins a fixed lead before it, so two takes
    # that start their action at different moments are compared over the same part of the action (#692).
    anchored = pack.build_payload('test', 'kick-meshy', 'a'*40, '123', 'owner/repo', kick_detail=True, anchor_time=1.18)
    info = json.loads(anchored['output']['text'])
    assert info['start'] == 0.88 and info['anchor_time'] == 1.18 and info['anchor_lead'] == pack.KICK_LEAD_S
    early = pack.build_payload('test', 'kick-legacy', 'a'*40, '123', 'owner/repo', kick_detail=True, anchor_time=0.1)
    assert json.loads(early['output']['text'])['start'] == 0.0
    try: pack.build_payload('test', 'kick', 'a'*40, '123', 'owner/repo', hand_detail=True, anchor_time=1.0)
    except ValueError: pass
    else: raise AssertionError('accepted anchor_time without --kick-detail')
    try: pack.build_payload('test', 'kick', 'a'*40, '123', 'owner/repo', kick_detail=True, grip_detail=True)
    except ValueError: pass
    else: raise AssertionError('accepted conflicting kick mode')
    try: pack.build_payload('test', 'feet', 'a'*40, '123', 'owner/repo', hand_crop=True, foot_detail=True)
    except ValueError: pass
    else: raise AssertionError('accepted conflicting crop modes')
    path = unpack.save_preview({'output': p['output']}, '123', Path(tmp))
    assert path.read_bytes() == raw
    data = json.loads(p['output']['text'])
    for change in ({'label': '../evil'}, {'sha256': '0'*64}, {'run_id': '124'}, {'mp4_base64': '!' }):
        bad = dict(data); bad.update(change)
        try: unpack.save_preview({'output': {'text': json.dumps(bad)}}, '123', Path(tmp))
        except ValueError: pass
        else: raise AssertionError(f'accepted invalid data: {change}')
    try: pack.build_payload('test', '../bad', 'a'*40, '123', 'owner/repo')
    except ValueError: pass
    else: raise AssertionError('accepted invalid label')
print('review video payload tests passed')
