@echo off
rem Builds gaelic_football.exe with MSYS2 UCRT64 gcc + raylib and runs it.
rem   Build only (CI / #827): set BUILD_ONLY=1 or pass the build argument.
rem   Install once (in an "MSYS2 UCRT64" shell):
rem     pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-raylib mingw-w64-ucrt-x86_64-glfw
rem   Override locations with: set MSYS2_ROOT=D:\msys64   or   set RAYLIB_DIR=C:\raylib
setlocal
pushd "%~dp0"

if not defined MSYS2_ROOT set "MSYS2_ROOT=C:\msys64"
set "GCC="
if exist "%MSYS2_ROOT%\ucrt64\bin\gcc.exe" set "GCC=%MSYS2_ROOT%\ucrt64\bin\gcc.exe"
if not defined GCC for /f "delims=" %%G in ('where gcc 2^>nul') do if not defined GCC set "GCC=%%G"
if not defined GCC (
    echo ERROR: gcc not found. Install MSYS2 UCRT64 gcc, or set MSYS2_ROOT.
    popd & exit /b 1
)
for %%G in ("%GCC%") do set "GCC_BIN=%%~dpG"
set "PATH=%GCC_BIN%;%PATH%"
if not defined RAYLIB_DIR for %%P in ("%GCC_BIN%..") do set "RAYLIB_DIR=%%~fP"

if not exist "%RAYLIB_DIR%\include\raylib.h" (
    echo ERROR: raylib.h not found in "%RAYLIB_DIR%\include".
    echo Run: pacman -S mingw-w64-ucrt-x86_64-raylib   or set RAYLIB_DIR.
    popd & exit /b 1
)

echo Using "%GCC%"  with raylib in "%RAYLIB_DIR%"
if not exist build mkdir build
set "RSP=%~dp0build\gaelic_football_sources.rsp"
> "%RSP%" (
echo src/main.c
echo src/contact_ik.c
echo src/game.c
echo src/shared_adapter.c
echo src/motion_match.c
echo src/motion_cache.c
echo src/action_motion.c
echo src/release_visual.c
echo src/ai_adapter.c
echo ../shared/sports_core/ai_intent.c
echo ../shared/sports_core/ai_intent_ml.c
echo ../shared/sports_core/ai_acceptance.c
echo src/ball_presentation.c
echo ../shared/gaa/gaa_common.c
echo ../shared/gaa/gaa_kernel.c
echo ../shared/gaa/gaa_season.c
echo ../shared/gaa/gaa_match_settings.c
echo ../shared/gaa/pad_common.c
echo ../shared/gaa/frame_governor.c
echo ../shared/gaa/motion_sidecar.c
echo ../shared/arena_motion/arena_motion.c
echo ../shared/arena_motion/learned_match.c
echo ../shared/arena_motion/capture_harness.c
echo ../shared/sports_core/goal_defence.c
echo ../shared/sports_core/gaelic_keeper.c
echo ../shared/sports_core/sports_sim_adapter.c
echo ../shared/sports_core/ball_physics.c
echo ../shared/sports_core/contest_impulse.c
echo ../shared/sports_core/broadcast_director.c
echo ../shared/sports_core/lower_third.c
echo ../shared/sports_core/set_piece.c
echo ../shared/sports_core/period_break.c
echo ../shared/netplay/c/netplay.c
echo ../shared/netplay/c/netplay_ws.c
)
"%GCC%" -std=c99 -O2 -DNDEBUG -Wall -Wextra -ffp-contract=off ^
    -I"%RAYLIB_DIR%\include" -Isrc -I..\shared\gaa -I..\shared\sports_core -I..\shared\arena_motion -I..\shared\netplay\c @"%RSP%" ^
    -L"%RAYLIB_DIR%\lib" -lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lwinhttp -lm ^
    -static-libgcc -o gaelic_football.exe
if errorlevel 1 (
    echo ERROR: Build failed. If glfw is missing run: pacman -S mingw-w64-ucrt-x86_64-glfw
    popd & exit /b 1
)
rem MSYS2's raylib uses GLFW as a DLL, so copy the runtime DLLs next to the exe.
for %%D in (glfw3.dll libwinpthread-1.dll libraylib.dll) do if exist "%RAYLIB_DIR%\bin\%%D" copy /y "%RAYLIB_DIR%\bin\%%D" . >nul
if /i "%~1"=="build" goto build_only
if /i "%~1"=="package" goto package_release
if /i "%BUILD_ONLY%"=="1" goto build_only
echo Build complete. Starting the game...
gaelic_football.exe
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%

:build_only
echo Build complete. Build-only - not launching.
popd
exit /b 0

:package_release
python tools\package_desktop.py --platform windows-x64 --binary gaelic_football.exe --out dist --raylib-dir "%RAYLIB_DIR%" --smoke
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
