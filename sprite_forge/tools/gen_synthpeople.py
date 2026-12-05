#!/usr/bin/env python3
"""Generate synthetic people on a CUDA GPU (sforge.synthpeople): portraits and full-body photos + provenance.

    pip install torch diffusers transformers accelerate safetensors
    python3 tools/gen_synthpeople.py --n 24 --seed 7 --out out/synthpeople [--kinds portrait]

The model downloads from Hugging Face without a token (SDXL base 1.0 is not gated).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import synthpeople as SP  # noqa: E402


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--n", type=int, default=24)
    a.add_argument("--seed", type=int, default=7)
    a.add_argument("--out", default="out/synthpeople")
    a.add_argument("--kinds", default="portrait,body")
    a.add_argument("--steps", type=int, default=40)
    args = a.parse_args()
    SP.generate(SP.sample(args.n, args.seed), args.out, steps=args.steps, kinds=tuple(args.kinds.split(",")))


if __name__ == "__main__":
    main()
