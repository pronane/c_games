"""MVSep Mega 53 guitar specialist (BS-RoFormer), guitar vs the rest of the mix.

This is the single-stem checkpoint ``bs_mega_53stem_guitar_mvsep.ckpt``
(MVSEP guitar SDR 8.25 dB), not the open 53-stem multi-model whose guitar
stem scores 2.57 dB. Weights download on first use and are checked by SHA-256.
They are not stored in git.

Licence, checked 23 Dec 2026:
* ZFTurbo/Music-Source-Separation-Training is MIT (Copyright 2024 Roman Solovyev).
* The Mega release page does not add a separate weights licence.
* The Hugging Face mirror used for this checkpoint has no licence field.
Treat the weights as published from that MIT repository, and keep Demucs
selectable.

    python -m server.mega_guitar install
    python -m server.mega_guitar check
"""
from __future__ import annotations

import hashlib
import importlib.util
import os
import sys
import urllib.request
from functools import lru_cache
from pathlib import Path

import numpy as np

NAME = 'MVSep Mega 53 guitar'
CHECKPOINT = 'bs_mega_53stem_guitar_mvsep.ckpt'
CONFIG_NAME = 'guitar_config.yaml'
EXPECTED_SHA256 = '9e4524d60cc7eb01eae4048ecda6e3fbf9a9a404e12838f4ed58b8dfb733762d'
EXPECTED_SIZE = 77_617_693
DOWNLOAD_URL = (
    'https://huggingface.co/noblebarkrr/BS-Roformer-MVSep-Mega-53-stems/'
    'resolve/main/v1/bs_mega_53stem_guitar_mvsep.ckpt'
)
SAMPLE_RATE = 44100
# From the published inference config.
CHUNK = 882_000
OVERLAP = 2


def model_dir() -> Path:
    configured = os.getenv('FRETWORK_MEGA_DIR')
    return Path(configured).expanduser() if configured else Path(__file__).resolve().parents[1] / '.cache/models/mega'


def config_path() -> Path:
    return Path(__file__).resolve().parent / 'bs_roformer' / CONFIG_NAME


def _deps_ok():
    needed = ('torch', 'einops', 'rotary_embedding_torch', 'beartype', 'yaml')
    missing = [name for name in needed if importlib.util.find_spec(name) is None]
    return missing


def status():
    """(usable, detail). Never downloads."""
    missing = _deps_ok()
    if missing:
        return False, 'Install Mega guitar runtime packages: ' + ', '.join(missing)
    path = model_dir() / CHECKPOINT
    if not path.is_file():
        return False, f'The {NAME} checkpoint is not installed: python -m server.mega_guitar install'
    if path.stat().st_size != EXPECTED_SIZE:
        return False, f'The {NAME} checkpoint size does not match the pinned file.'
    if _digest(str(path), path.stat().st_size, path.stat().st_mtime_ns) != EXPECTED_SHA256:
        return False, f'The {NAME} checkpoint does not match the pinned SHA-256.'
    return True, f'{NAME} installed.'


@lru_cache(maxsize=4)
def _digest(path, size, mtime):
    digest = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def install():
    """Download the pinned checkpoint. Does not run inference."""
    model_dir().mkdir(parents=True, exist_ok=True)
    dest = model_dir() / CHECKPOINT
    tmp = dest.with_suffix('.part')
    urllib.request.urlretrieve(DOWNLOAD_URL, tmp)
    tmp.replace(dest)
    _digest.cache_clear()
    good, detail = status()
    print(detail)
    return 0 if good else 1


def ensure_weights():
    """Lazy download used by separation. Raises ModelUnavailable on failure."""
    good, detail = status()
    if good:
        return
    if (model_dir() / CHECKPOINT).is_file():
        from .models import ModelUnavailable
        raise ModelUnavailable(detail)
    try:
        code = install()
    except Exception as exc:  # noqa: BLE001 - surface the download failure
        from .models import ModelUnavailable
        raise ModelUnavailable(f'Could not download the {NAME} checkpoint: {exc}') from exc
    if code != 0:
        from .models import ModelUnavailable
        raise ModelUnavailable(status()[1])


@lru_cache(maxsize=1)
def _model():
    import torch
    import yaml
    from .bs_roformer import BSRoformer
    cfg = yaml.safe_load(config_path().read_text())
    model_cfg = dict(cfg['model'])
    for key in ('freqs_per_bands', 'multi_stft_resolutions_window_sizes'):
        if key in model_cfg:
            model_cfg[key] = tuple(model_cfg[key])
    model = BSRoformer(**model_cfg)
    state = torch.load(model_dir() / CHECKPOINT, map_location='cpu', weights_only=False)
    if isinstance(state, dict) and 'state_dict' in state:
        state = state['state_dict']
    elif isinstance(state, dict) and 'state' in state:
        state = state['state']
    model.load_state_dict(state, strict=True)
    model.eval()
    device = 'cuda' if torch.cuda.is_available() else 'cpu'
    return model.to(device), device


def _window(chunk, fade):
    import torch
    window = torch.ones(chunk)
    if fade > 0:
        window[:fade] = torch.linspace(0, 1, fade)
        window[-fade:] = torch.linspace(1, 0, fade)
    return window


def _demix(model, device, audio_ct):
    """Overlap-add separation. audio_ct is (channels, time) float32."""
    import torch
    mix = torch.as_tensor(audio_ct, dtype=torch.float32)
    chunk = CHUNK
    step = chunk // OVERLAP
    fade = chunk // 10
    border = chunk - step
    length = mix.shape[-1]
    window = _window(chunk, fade)
    if length > 2 * border and border > 0:
        mix = torch.nn.functional.pad(mix, (border, border), mode='reflect')
    result = torch.zeros_like(mix)
    counter = torch.zeros(mix.shape[-1])
    model_device = next(model.parameters()).device
    with torch.inference_mode():
        i = 0
        while i < mix.shape[-1]:
            part = mix[:, i:i + chunk]
            seg = part.shape[-1]
            pad_mode = 'reflect' if seg > chunk // 2 else 'constant'
            if seg < chunk:
                part = torch.nn.functional.pad(part, (0, chunk - seg), mode=pad_mode)
            out = model(part.unsqueeze(0).to(model_device)).cpu()[0]
            if out.ndim == 3:
                out = out[0]
            w = window.clone()
            if fade and i == 0:
                w[:fade] = 1
            if fade and i + step >= mix.shape[-1]:
                w[-fade:] = 1
            result[:, i:i + seg] += out[:, :seg] * w[:seg]
            counter[i:i + seg] += w[:seg]
            i += step
    guitar = (result / counter.clamp_min(1e-8)).numpy()
    if length > 2 * border and border > 0:
        guitar = guitar[:, border:-border]
    return guitar.astype(np.float32)


def separate(audio, sr):
    """Guitar stem and residual (mix minus guitar). ({stem: (n, 2)}, 44100, provenance)."""
    import librosa
    ensure_weights()
    y = np.asarray(audio, dtype=np.float32)
    y = y[:, None] if y.ndim == 1 else y
    y = np.repeat(y, 2, axis=1) if y.shape[1] == 1 else y[:, :2]
    if sr != SAMPLE_RATE:
        y = np.stack([librosa.resample(y[:, c], orig_sr=sr, target_sr=SAMPLE_RATE) for c in range(2)], axis=1)
    model, device = _model()
    guitar_ct = _demix(model, device, y.T)
    n = min(y.shape[0], guitar_ct.shape[1])
    guitar = guitar_ct[:, :n].T
    mix = y[:n]
    residual = (mix - guitar).astype(np.float32)
    stems = {
        'guitar': guitar,
        'other': residual,
        'bass': np.zeros_like(guitar),
        'drums': np.zeros_like(guitar),
        'vocals': np.zeros_like(guitar),
        'piano': np.zeros_like(guitar),
    }
    provenance = {
        'model': NAME,
        'sources': sorted(stems),
        'device': device,
        'warning': None,
        'checkpoint': CHECKPOINT,
        'sha256': EXPECTED_SHA256,
        'quality': 'MVSEP guitar SDR 8.25 dB on the specialist checkpoint; BabySlakh A/B in RESULTS.md.',
        'residual': True,
    }
    return stems, SAMPLE_RATE, provenance


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'install':
        raise SystemExit(install())
    ok, detail = status()
    print(detail)
    raise SystemExit(0 if ok else 1)
