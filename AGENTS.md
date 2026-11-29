# Agents in this repository

This repository holds several games and tools. For **Arena FC** (`arena-fc/`) and **Sprite Forge** (`sprite_forge/`), you need only git, Python 3.12 and a GitHub token. CI builds and tests everything that needs Godot or .NET.

- **The full guide is [`arena-fc/AGENTS.md`](arena-fc/AGENTS.md).** It covers local checks, what only CI can check, reading CI with `arena-fc/Tools/ci_status.py`, re-running workflows on demand, and job durations and flakiness.
- **Quick start:**
  ```bash
  git push -u origin my-branch          # then open a draft PR
  python3 arena-fc/Tools/ci_status.py my-branch --wait      # exit 0 = all green
  python3 arena-fc/Tools/ci_status.py my-branch --results   # per-job ci-result JSON
  ```
- **Workflows covered:**
  - `.github/workflows/arena-fc-tests.yml`
  - `.github/workflows/arena-fc-quality.yml`
  - `.github/workflows/sprite-forge-tests.yml`

  All three run on pull requests, including drafts, and on `workflow_dispatch`. Every job uploads a `ci-result-<check>` JSON artifact, even when it fails.
- **Other folders** (fighters, Gaelic and Aussie-rules prototypes, guitar practice) have their own workflows and aren't covered by this guide.
- **Gate changes:** merging a change to how a gate measures needs the owner. The programme is tracked from issue #329.
