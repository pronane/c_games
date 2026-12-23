"""Mega guitar separator stays opt-in; Demucs remains the CPU default."""
from server import mega_guitar, models


def test_cpu_default_is_still_demucs(monkeypatch):
    monkeypatch.delenv('FRETWORK_SEPARATOR', raising=False)
    monkeypatch.setattr(models, 'gpu_info', lambda: {'available': False, 'kind': None, 'name': None, 'detail': ''})
    assert models.choose_separator('cpu') == 'demucs'
    assert models.choose_separator('auto') == 'demucs'


def test_environment_can_select_mega(monkeypatch):
    monkeypatch.setenv('FRETWORK_SEPARATOR', 'mega')
    assert models.choose_separator('cpu') == 'mega'
    monkeypatch.setenv('FRETWORK_SEPARATOR', 'demucs')
    assert models.choose_separator('auto') == 'demucs'


def test_mega_status_does_not_download(monkeypatch, tmp_path):
    monkeypatch.setenv('FRETWORK_MEGA_DIR', str(tmp_path))
    ok, detail = mega_guitar.status()
    assert not ok
    assert 'not installed' in detail or 'Install Mega' in detail
    assert list(tmp_path.iterdir()) == []


def test_pinned_digest_matches_the_published_checkpoint():
    assert mega_guitar.EXPECTED_SHA256 == '9e4524d60cc7eb01eae4048ecda6e3fbf9a9a404e12838f4ed58b8dfb733762d'
    assert mega_guitar.EXPECTED_SIZE == 77_617_693
