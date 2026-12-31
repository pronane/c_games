"""One Euro filter (Casiez, Roussel, Vogel 2012) for live mocap.

Low lag on fast motion, strong smoothing when a joint is nearly still. Used on
every landmark axis of the live capture loop. Offline Savitzky-Golay in mocap.py
stays the path for recorded files.
"""
from __future__ import annotations

import math

import numpy as np


def _alpha(cutoff, dt):
    tau = 1.0 / (2.0 * math.pi * max(cutoff, 1e-6))
    return 1.0 / (1.0 + tau / max(dt, 1e-6))


class OneEuro:
    """Scalar One Euro filter."""

    def __init__(self, freq=30.0, mincutoff=1.0, beta=0.007, dcutoff=1.0):
        self.freq = float(freq)
        self.mincutoff = float(mincutoff)
        self.beta = float(beta)
        self.dcutoff = float(dcutoff)
        self.reset()

    def reset(self):
        self.x_prev = None
        self.dx_prev = 0.0
        self.t_prev = None

    def __call__(self, x, t=None, freq=None):
        x = float(x)
        if freq is not None:
            self.freq = float(freq)
        if self.x_prev is None:
            self.x_prev = x
            self.t_prev = t
            return x
        if t is not None and self.t_prev is not None:
            dt = max(1e-6, float(t) - float(self.t_prev))
        else:
            dt = 1.0 / max(self.freq, 1e-6)
        dx = (x - self.x_prev) / dt
        a_d = _alpha(self.dcutoff, dt)
        dx_hat = a_d * dx + (1.0 - a_d) * self.dx_prev
        cutoff = self.mincutoff + self.beta * abs(dx_hat)
        a = _alpha(cutoff, dt)
        x_hat = a * x + (1.0 - a) * self.x_prev
        self.x_prev, self.dx_prev, self.t_prev = x_hat, dx_hat, t
        return x_hat


class OneEuroVec:
    """Independent One Euro filters on a flat vector (landmarks x xyz)."""

    def __init__(self, n, freq=30.0, mincutoff=1.0, beta=0.02, dcutoff=1.0):
        self.filters = [OneEuro(freq, mincutoff, beta, dcutoff) for _ in range(int(n))]

    def reset(self):
        for f in self.filters:
            f.reset()

    def __call__(self, values, t=None, freq=None):
        v = np.asarray(values, float).reshape(-1)
        if v.size != len(self.filters):
            raise ValueError("OneEuroVec expected %d values, got %d" % (len(self.filters), v.size))
        out = np.empty_like(v)
        for i, f in enumerate(self.filters):
            out[i] = f(v[i], t=t, freq=freq)
        return out.reshape(np.asarray(values).shape)
