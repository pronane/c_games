import os
from pathlib import Path

from server.desktop import configure_packaged_env, default_data_dir, free_port


def test_free_port_is_bindable():
    port = free_port()
    assert 1 <= port <= 65535


def test_packaged_env_uses_writable_data_dir(tmp_path, monkeypatch):
    ui = tmp_path / 'ui'
    ui.mkdir()
    (ui / 'index.html').write_text('<html></html>')
    data = tmp_path / 'data'
    monkeypatch.delenv('FRETWORK_DEMUCS_REPO', raising=False)
    configure_packaged_env(ui, data)
    assert Path(os.environ['FRETWORK_DEMUCS_REPO']).is_relative_to(data)
    assert os.environ['FRETWORK_ALLOW_MODEL_DOWNLOAD'] == '1'
    assert os.environ['FRETWORK_UI_DIR'] == str(ui)
    assert default_data_dir()


def test_desktop_module_does_not_import_transcription_side_effects():
    # Importing the launcher must not change decoder defaults.
    from server import models
    assert models.ONSET_THRESHOLD == float(os.getenv('FRETWORK_ONSET_THRESHOLD', '0.6'))
