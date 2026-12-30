"""Small residual adapter on Riley onset, offset and frame posteriors.

The released guitar model stays frozen. The adapter reads the three 88-bin
maps and writes a residual in logit space. Weights live on a local path and
are not in git. When the file is absent the adapter is a no-op, so the
decoder falls back to the released checkpoint.
"""
from __future__ import annotations

import os
from pathlib import Path

import numpy as np

DEFAULT_PATH = Path(__file__).resolve().parents[2] / 'training' / 'runs' / 'goat-amp' / 'adapter.pth'
_loaded = {}


def adapter_enabled() -> bool:
    flag = os.getenv('FRETWORK_RILEY_AMP_ADAPTER', '0')
    return flag == '1'


def adapter_path() -> Path | None:
    custom = os.getenv('FRETWORK_RILEY_AMP_ADAPTER_PATH')
    if custom:
        path = Path(custom)
        return path if path.is_file() else None
    return DEFAULT_PATH if DEFAULT_PATH.is_file() else None


def _build():
    import torch.nn as nn

    class PosteriorAdapter(nn.Module):
        def __init__(self, bins=88, hidden=64):
            super().__init__()
            self.net = nn.Sequential(
                nn.Conv1d(bins * 3, hidden, kernel_size=5, padding=2),
                nn.ReLU(),
                nn.Conv1d(hidden, hidden, kernel_size=5, padding=2),
                nn.ReLU(),
                nn.Conv1d(hidden, bins * 3, kernel_size=1),
            )
            nn.init.zeros_(self.net[-1].weight)
            nn.init.zeros_(self.net[-1].bias)

        def forward(self, onset, offset, frame):
            import torch
            x = torch.cat((onset, offset, frame), dim=-1).transpose(1, 2)
            delta = self.net(x).transpose(1, 2)
            d_on, d_off, d_fr = delta.split(onset.shape[-1], dim=-1)
            def residual(base, delta_):
                logit = torch.logit(base.clamp(1e-4, 1 - 1e-4))
                return torch.sigmoid(logit + delta_)
            return residual(onset, d_on), residual(offset, d_off), residual(frame, d_fr)

    return PosteriorAdapter()


def load_adapter(device='cpu'):
    if not adapter_enabled():
        return None
    path = adapter_path()
    if path is None:
        return None
    key = (str(path), device)
    if key in _loaded:
        return _loaded[key]
    import torch
    model = _build()
    state = torch.load(path, map_location=device, weights_only=False)
    model.load_state_dict(state['model'] if isinstance(state, dict) and 'model' in state else state)
    model.to(device).eval()
    _loaded[key] = model
    return model


def apply_adapter(post, device='cpu'):
    """Return posteriors unchanged when the adapter is off or the weights are missing."""
    model = load_adapter(device)
    if model is None or post is None:
        return post
    import torch
    onset = torch.from_numpy(np.asarray(post['reg_onset_output'], dtype=np.float32))[None]
    offset = torch.from_numpy(np.asarray(post['reg_offset_output'], dtype=np.float32))[None]
    frame = torch.from_numpy(np.asarray(post['frame_output'], dtype=np.float32))[None]
    with torch.no_grad():
        onset, offset, frame = model(onset.to(device), offset.to(device), frame.to(device))
    out = dict(post)
    out['reg_onset_output'] = onset[0].cpu().numpy()
    out['reg_offset_output'] = offset[0].cpu().numpy()
    out['frame_output'] = frame[0].cpu().numpy()
    return out


def clear_adapter_cache():
    _loaded.clear()
