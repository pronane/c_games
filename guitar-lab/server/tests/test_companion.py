import io
import json
import time

import numpy as np
import soundfile as sf
from fastapi.testclient import TestClient

from server import app as module
from server import companion

client = TestClient(module.app)
HEADERS = {'X-Fretwork-Client': 'studio'}


def setup_function():
    companion.SESSIONS.clear()


def wav_bytes():
    buf = io.BytesIO()
    t = np.arange(2205) / 22050
    sf.write(buf, 0.1 * np.sin(2 * np.pi * 220 * t), 22050, format='WAV')
    return buf.getvalue()


def test_create_session_requires_studio_header():
    assert client.post('/api/companion/sessions').status_code == 403
    created = client.post('/api/companion/sessions', headers=HEADERS)
    assert created.status_code == 200
    data = created.json()
    assert len(data['code']) == 6
    assert data['code'] == data['code'].upper()
    assert 'lan' in data
    status = client.get('/api/companion/sessions/' + data['code'], headers=HEADERS)
    assert status.status_code == 200
    assert status.json()['host'] is False


def test_unknown_code_is_missing():
    assert client.get('/api/companion/sessions/NOPE12', headers=HEADERS).status_code == 404


def test_lan_info_has_no_secrets():
    data = client.get('/api/companion/lan').json()
    assert 'addresses' in data
    assert 'lan_mode' in data
    assert all(not a.startswith('127.') for a in data['addresses'])


def test_expired_session_is_removed():
    created = client.post('/api/companion/sessions', headers=HEADERS).json()
    session = companion.SESSIONS[created['code']]
    session.touched = time.time() - companion.CODE_TTL - 1
    companion.cleanup()
    assert created['code'] not in companion.SESSIONS


def test_host_and_phone_relay_command_state_and_take():
    code = client.post('/api/companion/sessions', headers=HEADERS).json()['code']
    audio = wav_bytes()
    with client.websocket_connect(f'/api/companion/ws?code={code}&role=host') as host:
        hello = json.loads(host.receive_text())
        assert hello['role'] == 'host'
        with client.websocket_connect(f'/api/companion/ws?code={code}&role=phone') as phone:
            phone_hello = json.loads(phone.receive_text())
            assert phone_hello['role'] == 'phone'
            joined = json.loads(host.receive_text())
            assert joined['type'] == 'phone' and joined['connected'] is True

            host.send_text(json.dumps({
                'type': 'state', 'surface': 'playalong', 'title': 'Etude',
                'playing': False, 'speed': 0.8, 'loopOn': True, 'fromBar': 1, 'toBar': 4,
                'barCount': 8, 'sections': [{'id': 'verse', 'label': 'Verse', 'fromBar': 1, 'toBar': 4}],
                'canPlay': True, 'canRecord': True,
            }))
            state = json.loads(phone.receive_text())
            assert state['type'] == 'state' and state['title'] == 'Etude' and state['speed'] == 0.8

            phone.send_text(json.dumps({'type': 'command', 'op': 'play'}))
            command = json.loads(host.receive_text())
            assert command['op'] == 'play'

            phone.send_text(json.dumps({
                'type': 'take-begin', 'mime': 'audio/wav', 'size': len(audio),
                'start': 0, 'end': 2, 'speed': 1, 'fromBar': 1, 'toBar': 4, 'surface': 'tab',
            }))
            begin = json.loads(host.receive_text())
            assert begin['type'] == 'take-begin' and begin['size'] == len(audio)
            phone.send_bytes(audio)
            relayed = host.receive_bytes()
            assert relayed == audio
            phone.send_text(json.dumps({'type': 'take-end'}))
            end = json.loads(host.receive_text())
            assert end['type'] == 'take-end' and end['size'] == len(audio)


def test_bad_code_websocket_is_rejected():
    with client.websocket_connect('/api/companion/ws?code=ZZZZZZ&role=phone') as ws:
        err = json.loads(ws.receive_text())
        assert err['type'] == 'error'


def test_phone_cannot_send_audio_before_take_begin():
    code = client.post('/api/companion/sessions', headers=HEADERS).json()['code']
    with client.websocket_connect(f'/api/companion/ws?code={code}&role=host') as host:
        host.receive_text()
        with client.websocket_connect(f'/api/companion/ws?code={code}&role=phone') as phone:
            phone.receive_text()
            host.receive_text()  # phone joined
            phone.send_bytes(b'abcd')
            err = json.loads(phone.receive_text())
            assert err['type'] == 'error'
