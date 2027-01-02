# Gaelic Football 3D desktop packages

The game-specific release packages are native **Windows x64** and **Linux x64**
archives. They contain the game executable, the runtime assets actually used by
the game, controller mappings, font license/provenance, a launch script, and a
per-build manifest with file hashes, source commit, version, bundled libraries,
and package sizes. Source animation files in `assets/source/`, developer tools,
and review media are not shipped.

## Build and package

- **Windows x64:** install MSYS2 UCRT64 `gcc`, `raylib`, and `glfw` as described
  in `README.md`; run `build_release.bat package`. Set `MSYS2_ROOT` or
  `RAYLIB_DIR` for a non-default installation. This emits a ZIP under `dist/`
  and runs the packaged simulation smoke check.
- **Linux x64:** install GCC, GNU Make, Python 3, raylib and its GLFW/X11/OpenGL
  development dependencies; run `make package-linux-x64`. `RAYLIB_DIR` may point
  at a non-system raylib prefix. The archive bundles raylib/GLFW shared
  libraries when they are dynamically linked. It relies on the target system's
  glibc, X11, OpenGL/Mesa, and desktop audio/display services.
- `make package-windows-x64` packages an already-built Windows x64 executable
  and MSYS2 UCRT64 runtime DLLs; it does not cross-compile.
- `python tools/smoke_desktop_package.py --platform windows-x64|linux-x64
  --root <extracted-package>` verifies every listed file, checks runtime assets
  from the package directory, and runs a seeded 60-tick headless simulation
  from the user's home directory (outside the package). It does not initialize
  a graphics window.

Packages are extract-and-run, not installers. Extract the archive, then run
`run_release.bat` or `./run_release.sh`. From a terminal, pass normal game
arguments after the script name. No compiler or checkout is needed to run a
package. The default window is resizable, 1280x720, with vsync; the existing
in-game graphics tier can be changed through Settings. Keyboard/mouse and
controller support remain the same as the source game.
For a CPU-vs-CPU match, append `--demo` to the launch script (for example,
`run_release.bat --demo` or `./run_release.sh --demo`). This starts the match
directly with the CPU controlling both sides; without the flag, normal launch
keeps the existing 1P-vs-AI menu flow.

Install by extracting to any user-writable folder. Uninstall by deleting that
folder; user data is intentionally retained. User settings, controller
calibration/remaps, and season progress live outside the install directory:

- Windows: `%LOCALAPPDATA%\\GaelicFootball3D`
- Linux: `$XDG_DATA_HOME/gaelic-football-3d`, or
  `$HOME/.local/share/gaelic-football-3d`

Set `GAELIC_FOOTBALL_HOME` to use another writable directory. On first launch,
the game migrates any adjacent legacy `settings.txt`, `pad_settings.txt`, and
`gaelic_season.sav` files when a same-named user-data file does not already
exist.

## Package evidence and limitations

The archive has a sibling `.manifest.json` containing archive and per-file
SHA-256 hashes, installed bytes, compressed bytes, build metadata, and the
source commit (or `unknown` when built outside Git). `.sha256` is provided for
the archive. The controller database identifies SDL_GameControllerDB as its
source; the Barlow font and its SIL Open Font License are both included. Player
asset ownership and source provenance are included in
`assets/models/MODEL_PROVENANCE.md`.

The smoke check is intentionally headless. It does not establish a clean-VM
graphical launch, full AI-v-AI or human-v-AI match, controller behavior,
audio/display-driver compatibility, or installer behavior. Linux shared
library compatibility must be assessed on the intended distribution; Windows
packages include the MSYS2 raylib/GLFW runtime DLLs but still use Windows system
libraries. No such clean-machine or full-match evidence is claimed by this
packaging change.
