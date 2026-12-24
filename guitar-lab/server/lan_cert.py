"""Self-signed HTTPS certificate for Guitar Lab on a home LAN.

Phone browsers only allow the microphone (and PWA install) on HTTPS, except on
localhost. This writes a certificate for this computer's LAN addresses. The
phone will warn once; accept it to use the mic.
"""
from __future__ import annotations

import argparse
import datetime as dt
import ipaddress
import os
import shutil
import subprocess
import sys
from pathlib import Path

from .companion import lan_addresses

ROOT = Path(__file__).resolve().parents[1]
CERT_DIR = Path(os.getenv('FRETWORK_LAN_CERT_DIR', ROOT / '.cache' / 'lan'))


def cert_paths(folder: Path | None = None) -> tuple[Path, Path]:
    folder = folder or CERT_DIR
    return folder / 'cert.pem', folder / 'key.pem'


def _openssl() -> str | None:
    found = shutil.which('openssl')
    if found:
        return found
    for candidate in (
        r'C:\Program Files\Git\usr\bin\openssl.exe',
        r'C:\Program Files\OpenSSL-Win64\bin\openssl.exe',
    ):
        if Path(candidate).is_file():
            return candidate
    return None


def _san() -> str:
    names = ['DNS:localhost', 'IP:127.0.0.1']
    for ip in lan_addresses():
        try:
            ipaddress.ip_address(ip)
        except ValueError:
            continue
        names.append(f'IP:{ip}')
    return ','.join(names)


def ensure_cert(folder: Path | None = None, force: bool = False) -> tuple[Path, Path]:
    folder = folder or CERT_DIR
    cert, key = cert_paths(folder)
    if cert.is_file() and key.is_file() and not force:
        return cert, key
    openssl = _openssl()
    if not openssl:
        raise RuntimeError(
            'HTTPS needs OpenSSL. Install Git for Windows (includes openssl) or OpenSSL, then try again. '
            'HTTP LAN mode still works for the remote; the phone microphone needs HTTPS.'
        )
    folder.mkdir(parents=True, exist_ok=True)
    cmd = [
        openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-sha256', '-days', '825', '-nodes',
        '-keyout', str(key), '-out', str(cert),
        '-subj', '/CN=Guitar Lab LAN',
        '-addext', f'subjectAltName={_san()}',
    ]
    # LibreSSL / older OpenSSL may not support -addext; fall back to a config file.
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        conf = folder / 'openssl.cnf'
        conf.write_text(
            '[req]\n distinguished_name = dn\n x509_extensions = v3\n prompt = no\n'
            '[dn]\n CN = Guitar Lab LAN\n'
            f'[v3]\n subjectAltName = {_san()}\n',
            encoding='utf-8',
        )
        cmd = [
            openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-sha256', '-days', '825', '-nodes',
            '-keyout', str(key), '-out', str(cert), '-config', str(conf),
        ]
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(result.stderr.strip() or 'OpenSSL could not create a certificate.')
    try:
        os.chmod(key, 0o600)
    except OSError:
        pass
    return cert, key


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description='Create a LAN HTTPS certificate for Guitar Lab.')
    parser.add_argument('--dir', type=Path, default=CERT_DIR)
    parser.add_argument('--force', action='store_true')
    args = parser.parse_args(argv)
    cert, key = ensure_cert(args.dir, force=args.force)
    print(cert)
    print(key)
    return 0


if __name__ == '__main__':
    sys.exit(main())
