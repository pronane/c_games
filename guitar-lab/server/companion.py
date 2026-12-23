"""LAN phone companion: pair a phone with the TV/PC studio session.

The host (TV browser) creates a short code. The phone joins with that code over
WebSocket on the same origin. Commands, playback state and recorded takes are
relayed in memory only; nothing is written to disk. Codes expire.
"""
from __future__ import annotations

import asyncio
import ipaddress
import json
import os
import secrets
import socket
import time
from dataclasses import dataclass, field

from fastapi import APIRouter, Header, HTTPException, WebSocket, WebSocketDisconnect

router = APIRouter()

CODE_TTL = 4 * 60 * 60
MAX_TAKE_BYTES = 40 * 1024 * 1024
MAX_MESSAGE_BYTES = 64 * 1024
CODE_ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'  # no 0/O/1/I
CODE_LENGTH = 6

# In-memory sessions. One process, one household.
SESSIONS: dict[str, 'Session'] = {}


def client_header(x_fretwork_client: str | None):
    if x_fretwork_client != 'studio':
        raise HTTPException(403, 'Use the studio client header.')


def new_code() -> str:
    for _ in range(40):
        code = ''.join(secrets.choice(CODE_ALPHABET) for _ in range(CODE_LENGTH))
        if code not in SESSIONS:
            return code
    raise HTTPException(503, 'Could not allocate a pairing code.')


def cleanup(now: float | None = None):
    now = time.time() if now is None else now
    for code, session in list(SESSIONS.items()):
        if now - session.touched > CODE_TTL:
            SESSIONS.pop(code, None)


def lan_addresses() -> list[str]:
    """IPv4 addresses a phone on the same Wi-Fi can try. Loopback is omitted."""
    found: list[str] = []
    try:
        hostname = socket.gethostname()
        for info in socket.getaddrinfo(hostname, None, socket.AF_INET, socket.SOCK_STREAM):
            ip = info[4][0]
            if ip not in found:
                found.append(ip)
    except OSError:
        pass
    # UDP connect does not send packets; it picks the outbound interface.
    try:
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.connect(('1.1.1.1', 80))
        ip = probe.getsockname()[0]
        probe.close()
        if ip not in found:
            found.append(ip)
    except OSError:
        pass
    out = []
    for ip in found:
        try:
            addr = ipaddress.ip_address(ip)
        except ValueError:
            continue
        if addr.is_loopback or addr.is_unspecified or addr.is_link_local:
            continue
        out.append(ip)
    return out


@dataclass
class Session:
    code: str
    created: float = field(default_factory=time.time)
    touched: float = field(default_factory=time.time)
    host: WebSocket | None = None
    phones: list[WebSocket] = field(default_factory=list)
    state: dict = field(default_factory=dict)
    take_meta: dict | None = None
    take_chunks: list[bytes] = field(default_factory=list)
    take_bytes: int = 0

    def touch(self):
        self.touched = time.time()

    def info(self):
        return {
            'code': self.code,
            'host': self.host is not None,
            'phones': len(self.phones),
            'expires_at': self.touched + CODE_TTL,
        }


def get_session(code: str) -> Session:
    cleanup()
    session = SESSIONS.get((code or '').strip().upper())
    if not session:
        raise HTTPException(404, 'Pairing code not found or expired.')
    session.touch()
    return session


@router.post('/api/companion/sessions')
def create_session(x_fretwork_client: str | None = Header(None)):
    client_header(x_fretwork_client)
    cleanup()
    code = new_code()
    SESSIONS[code] = Session(code)
    return {
        **SESSIONS[code].info(),
        'lan': lan_addresses(),
        'lan_mode': os.getenv('FRETWORK_LAN') == '1',
        'https': os.getenv('FRETWORK_HTTPS') == '1',
    }


@router.get('/api/companion/sessions/{code}')
def session_status(code: str, x_fretwork_client: str | None = Header(None)):
    client_header(x_fretwork_client)
    return get_session(code).info()


@router.get('/api/companion/lan')
def lan_info():
    """Addresses for the pairing panel. No secrets."""
    return {
        'addresses': lan_addresses(),
        'lan_mode': os.getenv('FRETWORK_LAN') == '1',
        'https': os.getenv('FRETWORK_HTTPS') == '1',
    }


async def _send(ws: WebSocket | None, payload: dict | bytes):
    if ws is None:
        return
    try:
        if isinstance(payload, bytes):
            await ws.send_bytes(payload)
        else:
            await ws.send_text(json.dumps(payload))
    except Exception:
        pass


async def _broadcast_phones(session: Session, payload: dict):
    dead = []
    for phone in list(session.phones):
        try:
            await phone.send_text(json.dumps(payload))
        except Exception:
            dead.append(phone)
    for phone in dead:
        if phone in session.phones:
            session.phones.remove(phone)


def _parse_text(raw: str) -> dict:
    if len(raw) > MAX_MESSAGE_BYTES:
        raise ValueError('Message too large.')
    data = json.loads(raw)
    if not isinstance(data, dict) or 'type' not in data:
        raise ValueError('Expected a JSON object with a type.')
    return data


@router.websocket('/api/companion/ws')
async def companion_ws(websocket: WebSocket, code: str = '', role: str = ''):
    await websocket.accept()
    cleanup()
    session = SESSIONS.get((code or '').strip().upper())
    role = (role or '').strip().lower()
    if not session or role not in ('host', 'phone'):
        await websocket.send_text(json.dumps({'type': 'error', 'error': 'Pairing code not found or expired.'}))
        await websocket.close(code=4404)
        return
    session.touch()
    if role == 'host':
        if session.host is not None and session.host is not websocket:
            try:
                await session.host.close(code=4000)
            except Exception:
                pass
        session.host = websocket
        await _send(websocket, {'type': 'hello', 'role': 'host', 'code': session.code, 'phones': len(session.phones)})
        await _broadcast_phones(session, {'type': 'host', 'connected': True})
        if session.state:
            await _broadcast_phones(session, {'type': 'state', **session.state})
    else:
        session.phones.append(websocket)
        await _send(websocket, {'type': 'hello', 'role': 'phone', 'code': session.code, 'host': session.host is not None})
        if session.state:
            await _send(websocket, {'type': 'state', **session.state})
        await _send(session.host, {'type': 'phone', 'connected': True, 'phones': len(session.phones)})

    try:
        while True:
            message = await websocket.receive()
            session.touch()
            if message.get('type') == 'websocket.disconnect':
                break
            if 'text' in message and message['text'] is not None:
                try:
                    data = _parse_text(message['text'])
                except Exception:
                    await _send(websocket, {'type': 'error', 'error': 'Could not read that companion message.'})
                    continue
                await _handle_text(session, websocket, role, data)
            elif 'bytes' in message and message['bytes'] is not None:
                await _handle_bytes(session, websocket, role, message['bytes'])
    except WebSocketDisconnect:
        pass
    finally:
        if role == 'host' and session.host is websocket:
            session.host = None
            await _broadcast_phones(session, {'type': 'host', 'connected': False})
        if role == 'phone' and websocket in session.phones:
            session.phones.remove(websocket)
            await _send(session.host, {'type': 'phone', 'connected': len(session.phones) > 0, 'phones': len(session.phones)})
        session.take_meta = None
        session.take_chunks = []
        session.take_bytes = 0


async def _handle_text(session: Session, websocket: WebSocket, role: str, data: dict):
    kind = data.get('type')
    if role == 'host':
        if kind == 'state':
            state = {k: v for k, v in data.items() if k != 'type'}
            session.state = state
            await _broadcast_phones(session, {'type': 'state', **state})
            return
        if kind == 'ping':
            await _send(websocket, {'type': 'pong'})
            return
        await _send(websocket, {'type': 'error', 'error': 'Hosts send state updates.'})
        return

    # Phone
    if kind == 'command':
        op = data.get('op')
        if not isinstance(op, str) or not op:
            await _send(websocket, {'type': 'error', 'error': 'Command needs an op.'})
            return
        await _send(session.host, data)
        return
    if kind == 'take-begin':
        size = int(data.get('size') or 0)
        if size < 1 or size > MAX_TAKE_BYTES:
            await _send(websocket, {'type': 'error', 'error': 'Take is empty or larger than 40 MB.'})
            return
        session.take_meta = {
            'mime': str(data.get('mime') or 'audio/wav')[:80],
            'size': size,
            'start': data.get('start'),
            'end': data.get('end'),
            'speed': data.get('speed'),
            'fromBar': data.get('fromBar'),
            'toBar': data.get('toBar'),
            'surface': data.get('surface'),
        }
        session.take_chunks = []
        session.take_bytes = 0
        await _send(session.host, {'type': 'take-begin', **session.take_meta})
        return
    if kind == 'take-end':
        if not session.take_meta:
            await _send(websocket, {'type': 'error', 'error': 'No take was started.'})
            return
        blob = b''.join(session.take_chunks)
        if len(blob) != session.take_meta['size']:
            session.take_meta = None
            session.take_chunks = []
            session.take_bytes = 0
            await _send(websocket, {'type': 'error', 'error': 'Take was incomplete.'})
            await _send(session.host, {'type': 'error', 'error': 'Phone take was incomplete.'})
            return
        await _send(session.host, {'type': 'take-end', 'size': len(blob)})
        session.take_meta = None
        session.take_chunks = []
        session.take_bytes = 0
        return
    if kind == 'ping':
        await _send(websocket, {'type': 'pong'})
        return
    await _send(websocket, {'type': 'error', 'error': 'Unknown companion message.'})


async def _handle_bytes(session: Session, websocket: WebSocket, role: str, chunk: bytes):
    if role != 'phone':
        await _send(websocket, {'type': 'error', 'error': 'Only the phone sends audio.'})
        return
    if not session.take_meta:
        await _send(websocket, {'type': 'error', 'error': 'Start the take before sending audio.'})
        return
    if session.take_bytes + len(chunk) > session.take_meta['size'] or session.take_bytes + len(chunk) > MAX_TAKE_BYTES:
        session.take_meta = None
        session.take_chunks = []
        session.take_bytes = 0
        await _send(websocket, {'type': 'error', 'error': 'Take exceeded the declared size.'})
        return
    session.take_chunks.append(chunk)
    session.take_bytes += len(chunk)
    await _send(session.host, chunk)


# Imported by tests that need the event loop helper without spinning uvicorn.
async def relay_once(session: Session, payload: dict):
    await _broadcast_phones(session, payload)
    await asyncio.sleep(0)
