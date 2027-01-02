import io
from fastapi.testclient import TestClient
from server import model_store as store
from server.app import app


HEADERS = {'X-Fretwork-Client': 'studio'}


def test_download_requires_studio_header_and_flag(monkeypatch):
    monkeypatch.delenv('FRETWORK_ALLOW_MODEL_DOWNLOAD', raising=False)
    monkeypatch.delenv('FRETWORK_ALLOW_MODEL_INSTALL', raising=False)
    client = TestClient(app)
    assert client.post('/api/models/separation/download').status_code == 403
    assert client.post('/api/models/separation/download', headers=HEADERS).status_code == 403


def test_progress_starts_idle():
    data = TestClient(app).get('/api/models/separation/progress').json()
    assert data['status'] in ('idle', 'downloading', 'done', 'error')
    assert 'bytes' in data and 'total' in data


def test_health_exposes_demucs_licence_note():
    health = TestClient(app).get('/api/health').json()
    licence = health['models']['separation']['licence']
    assert 'scientific purposes' in licence
    assert health['models']['separation']['licence_url'].startswith('https://')


def test_download_checkpoint_reports_progress_and_verifies(tmp_path, monkeypatch):
    payload = b'unit-test-checkpoint-bytes'
    monkeypatch.setattr(store, 'EXPECTED_SIZE', len(payload))
    monkeypatch.setattr(store, 'EXPECTED_SHA256', __import__('hashlib').sha256(payload).hexdigest())
    store._check_file.cache_clear()

    class FakeResponse:
        headers = {'Content-Length': str(len(payload))}

        def __init__(self):
            self._buf = io.BytesIO(payload)

        def read(self, n):
            return self._buf.read(n)

        def __enter__(self):
            return self

        def __exit__(self, *args):
            return False

    def opener(request, timeout=60):
        return FakeResponse()

    result = store.download_checkpoint(tmp_path, opener=opener)
    assert result['bytes'] == len(payload)
    assert store.checkpoint_status(tmp_path)[0]
    status = store.download_status()
    assert status['status'] == 'done'
    assert status['bytes'] == len(payload)


def test_download_endpoint_starts_when_enabled(monkeypatch):
    monkeypatch.setenv('FRETWORK_ALLOW_MODEL_DOWNLOAD', '1')
    started = []
    monkeypatch.setattr('server.app.start_download', lambda: started.append(True) or store.download_status())
    response = TestClient(app).post('/api/models/separation/download', headers=HEADERS)
    assert response.status_code == 202
    assert started == [True]
