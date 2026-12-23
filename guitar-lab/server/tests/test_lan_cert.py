from pathlib import Path

import pytest

from server.lan_cert import _openssl, ensure_cert


@pytest.mark.skipif(_openssl() is None, reason='OpenSSL is not installed')
def test_ensure_cert_writes_pem(tmp_path: Path):
    cert, key = ensure_cert(tmp_path)
    assert cert.is_file() and key.is_file()
    text = cert.read_text()
    assert 'BEGIN CERTIFICATE' in text
    assert 'BEGIN' in key.read_text()
    again, _ = ensure_cert(tmp_path)
    assert again == cert
