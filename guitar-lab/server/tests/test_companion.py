import io
import json
import socket
import threading
import time

import httpx
import numpy as np
import soundfile as sf
import uvicorn
from fastapi.testclient import TestClient
from websockets.sync.client import connect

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


def free_port():
    sock = socket.socket()
    sock.bind(('127.0.0.1', 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


class LiveServer:
    """Real sockets: Starlette's nested TestClient websockets can deadlock."""

    def __init__(self):
        self.port = free_port()
        # lifespan off: the real app shutdown closes the shared worker pool.
        self.server = uvicorn.Server(uvicorn.Config(module.app, host='127.0.0.1', port=self.port, log_level='warning', lifespan='off'))
        self.thread = threading.Thread(target=self.server.run, daemon=True)

    def __enter__(self):
        self.thread.start()
        deadline = time.time() + 10
        while time.time() < deadline:
            try:
                httpx.get(f'http://127.0.0.1:{self.port}/api/health', timeout=0.3)
                return self
            except Exception:
                time.sleep(0.05)
        raise RuntimeError('companion test server did not start')

    def __exit__(self, *exc):
        self.server.should_exit = True
        self.thread.join(timeout=5)

    def ws(self, code, role):
        return connect(f'ws://127.0.0.1:{self.port}/api/companion/ws?code={code}&role={role}', open_timeout=5)

    def create(self):
        response = httpx.post(f'http://127.0.0.1:{self.port}/api/companion/sessions', headers=HEADERS, timeout=5)
        assert response.status_code == 200
        return response.json()['code']


def recv_json(ws, timeout=5):
    return json.loads(ws.recv(timeout=timeout))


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
    audio = wav_bytes()
    with LiveServer() as live:
        code = live.create()
        with live.ws(code, 'host') as host:
            hello = recv_json(host)
            assert hello['role'] == 'host'
            with live.ws(code, 'phone') as phone:
                phone_hello = recv_json(phone)
                assert phone_hello['role'] == 'phone'
                joined = recv_json(host)
                assert joined['type'] == 'phone' and joined['connected'] is True

                host.send(json.dumps({
                    'type': 'state', 'surface': 'playalong', 'title': 'Etude',
                    'playing': False, 'speed': 0.8, 'loopOn': True, 'fromBar': 1, 'toBar': 4,
                    'barCount': 8, 'sections': [{'id': 'verse', 'label': 'Verse', 'fromBar': 1, 'toBar': 4}],
                    'canPlay': True, 'canRecord': True,
                }))
                state = recv_json(phone)
                assert state['type'] == 'state' and state['title'] == 'Etude' and state['speed'] == 0.8

                phone.send(json.dumps({'type': 'command', 'op': 'play'}))
                command = recv_json(host)
                assert command['op'] == 'play'

                phone.send(json.dumps({
                    'type': 'take-begin', 'mime': 'audio/wav', 'size': len(audio),
                    'start': 0, 'end': 2, 'speed': 1, 'fromBar': 1, 'toBar': 4, 'surface': 'tab',
                }))
                begin = recv_json(host)
                assert begin['type'] == 'take-begin' and begin['size'] == len(audio)
                phone.send(audio)
                relayed = host.recv(timeout=5)
                assert relayed == audio
                phone.send(json.dumps({'type': 'take-end'}))
                end = recv_json(host)
                assert end['type'] == 'take-end' and end['size'] == len(audio)


def test_bad_code_websocket_is_rejected():
    with LiveServer() as live:
        with live.ws('ZZZZZZ', 'phone') as ws:
            err = recv_json(ws)
            assert err['type'] == 'error'


def test_phone_cannot_send_audio_before_take_begin():
    with LiveServer() as live:
        code = live.create()
        with live.ws(code, 'host') as host:
            recv_json(host)
            with live.ws(code, 'phone') as phone:
                recv_json(phone)
                recv_json(host)  # phone joined
                phone.send(b'abcd')
                err = recv_json(phone)
                assert err['type'] == 'error'
