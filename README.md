# c_games

Multi-sport game programme: **Gaelic Football 3D**, **Hurling 3D**, **Aussie
Rules 3D** and **Arena FC**, built on shared motion (AME / Sprite Forge),
rules, AI and acceptance systems.

| entry point | what it is |
|---|---|
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | execution roadmap and dependency index (#783) |
| [`shared/acceptance/README.md`](shared/acceptance/README.md) | shared acceptance schemas and validation (#1007) |
| [`docs/architecture/`](docs/architecture/) | motion contracts, baselines, CI evidence contract |
| [`Gaelic_Football_3d/`](Gaelic_Football_3d/) · [`Hurling_3d/`](Hurling_3d/) | the C games (raylib; `make test`, `make test-motion-model`, `make test-full-match`) |
| [`aussies_rules_3d/`](aussies_rules_3d/) | Aussie Rules TypeScript runtime (`npm test`, `npm run scenarios`) |
| [`arena-fc/`](arena-fc/) | Arena FC (Godot 4 / C#) |
| [`sprite_forge/`](sprite_forge/) | character and motion sidecar pipeline |

Determinism policy: match goldens and state hashes are byte-exact across
platforms, compilers and libm (see the games' READMEs and #989); thresholds
are never weakened to make a build green.
