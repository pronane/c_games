"""GOAT amp training helpers refuse held-out items and fall back without weights."""
import numpy as np
import pytest

from benchmarks.goat.split import HeldOutItem
from server.riley.adapter import adapter_enabled, apply_adapter, clear_adapter_cache
from training.goat_amp_data import TRAIN_ITEMS, build
from training.goat_fx import STYLES, render


def test_effect_chains_cover_the_requested_styles_and_stay_finite():
    rng = np.random.default_rng(0)
    sr = 16000
    t = np.arange(sr) / sr
    y = (0.2 * np.sin(2 * np.pi * 196 * t)).astype(np.float32)
    assert set(STYLES) >= {'clean', 'reverb', 'overdrive', 'heavy', 'delay', 'chorus', 'phaser', 'wah', 'multi'}
    for style in STYLES:
        out = render(y, sr, rng, style)
        assert out.shape == y.shape
        assert np.isfinite(out).all()
        assert float(np.abs(out).max()) > 1e-4


def test_builder_refuses_official_test_items(tmp_path):
    with pytest.raises(HeldOutItem):
        build(tmp_path, tmp_path / 'out', items=(4, 35))


def test_train_items_are_the_development_four():
    assert TRAIN_ITEMS == (4, 5, 46, 101)


def test_adapter_is_a_noop_when_weights_are_absent(monkeypatch):
    clear_adapter_cache()
    monkeypatch.delenv('FRETWORK_RILEY_AMP_ADAPTER', raising=False)
    monkeypatch.setenv('FRETWORK_RILEY_AMP_ADAPTER_PATH', '/no/such/adapter.pth')
    post = {
        'reg_onset_output': np.full((4, 88), 0.2, np.float32),
        'reg_offset_output': np.full((4, 88), 0.1, np.float32),
        'frame_output': np.full((4, 88), 0.3, np.float32),
    }
    assert adapter_enabled() is False
    out = apply_adapter(post)
    assert out is post
    monkeypatch.setenv('FRETWORK_RILEY_AMP_ADAPTER', '1')
    assert adapter_enabled() is True
    same = apply_adapter(post)
    np.testing.assert_array_equal(same['reg_onset_output'], post['reg_onset_output'])
    clear_adapter_cache()
