"""Packaged Guitar Lab launcher: pick a free port, serve the studio, print the URL.

Used by the Windows desktop shell and by CI smoke tests. Does not download models.
"""
from __future__ import annotations

import argparse
import os
import socket
import sys
from pathlib import Path


def default_data_dir() -> Path:
    configured = os.getenv('FRETWORK_DATA_DIR')
    if configured:
        return Path(configured).expanduser()
    if os.name == 'nt':
        base = os.getenv('LOCALAPPDATA') or str(Path.home() / 'AppData' / 'Local')
        return Path(base) / 'Guitar Lab'
    return Path.home() / '.local' / 'share' / 'guitar-lab'


def configure_packaged_env(ui_dir: Path | None = None, data_dir: Path | None = None) -> Path:
    """Point caches at a writable folder. Safe to call more than once."""
    data = Path(data_dir) if data_dir else default_data_dir()
    data.mkdir(parents=True, exist_ok=True)
    os.environ.setdefault('FRETWORK_DATA_DIR', str(data))
    os.environ.setdefault('FRETWORK_DEMUCS_REPO', str(data / 'models' / 'demucs'))
    os.environ.setdefault('FRETWORK_MEGA_DIR', str(data / 'models' / 'mega'))
    os.environ.setdefault('FRETWORK_ROFORMER_DIR', str(data / 'models' / 'roformer'))
    os.environ.setdefault('FRETWORK_CHORD_MODEL_DIR', str(data / 'models' / 'chords'))
    os.environ.setdefault('FRETWORK_LAN_CERT_DIR', str(data / 'lan'))
    os.environ.setdefault('HF_HOME', str(data / 'huggingface'))
    os.environ.setdefault('TORCH_HOME', str(data / 'torch'))
    os.environ.setdefault('FRETWORK_LOCAL_APP', '1')
    os.environ.setdefault('FRETWORK_ALLOW_MODEL_DOWNLOAD', '1')
    os.environ.setdefault('FRETWORK_ALLOW_MODEL_INSTALL', '1')
    if ui_dir:
        os.environ['FRETWORK_UI_DIR'] = str(ui_dir)
    elif not os.getenv('FRETWORK_UI_DIR'):
        guess = Path(__file__).resolve().parents[1] / 'dist'
        if (guess / 'index.html').is_file():
            os.environ['FRETWORK_UI_DIR'] = str(guess)
    return data


def free_port(host: str = '127.0.0.1') -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind((host, 0))
        sock.listen(1)
        return int(sock.getsockname()[1])


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description='Start the packaged Guitar Lab server.')
    parser.add_argument('--host', default=None, help='Bind address. Default: 0.0.0.0 when LAN is on, else 127.0.0.1.')
    parser.add_argument('--port', type=int, default=0, help='Port, or 0 to pick a free one.')
    parser.add_argument('--ui', type=Path, default=None)
    parser.add_argument('--data', type=Path, default=None)
    parser.add_argument('--lan', action='store_true', help='Listen on the LAN for the phone companion.')
    parser.add_argument('--http', action='store_true', help='Do not enable HTTPS even if a certificate can be made.')
    parser.add_argument('--ready-file', type=Path, default=None, help='Write the studio URL here when the port is chosen.')
    args = parser.parse_args(argv)

    packaged = os.getenv('FRETWORK_PACKAGED') == '1' or args.lan or args.data or args.ui
    if packaged or os.getenv('FRETWORK_PACKAGED') == '1':
        os.environ['FRETWORK_PACKAGED'] = '1'
        configure_packaged_env(args.ui, args.data)
    elif args.ui:
        os.environ['FRETWORK_UI_DIR'] = str(args.ui)

    lan = args.lan or os.getenv('FRETWORK_LAN') == '1'
    os.environ['FRETWORK_LAN'] = '1' if lan else os.environ.get('FRETWORK_LAN', '0')
    host = args.host or ('0.0.0.0' if lan else '127.0.0.1')
    bind_probe = '127.0.0.1' if host in ('0.0.0.0', '::') else host
    port = args.port or free_port(bind_probe)

    ssl_cert = ssl_key = None
    https = False
    if lan and not args.http:
        try:
            from .lan_cert import ensure_cert
            ssl_cert, ssl_key = ensure_cert()
            https = True
        except Exception as exc:
            print(f'HTTPS certificate was not created ({exc}). Phone remote still works over HTTP; the phone microphone needs HTTPS.', flush=True)
    os.environ['FRETWORK_HTTPS'] = '1' if https else '0'

    scheme = 'https' if https else 'http'
    local_url = f'{scheme}://127.0.0.1:{port}'
    print(f'GUITAR_LAB_READY {local_url}', flush=True)
    if args.ready_file:
        args.ready_file.write_text(local_url + '\n', encoding='utf-8')

    import uvicorn
    uvicorn.run(
        'server.app:app',
        host=host,
        port=port,
        log_level='warning',
        ssl_certfile=str(ssl_cert) if ssl_cert else None,
        ssl_keyfile=str(ssl_key) if ssl_key else None,
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
