@echo off
rem Build and package the native MSYS2 UCRT64 Windows x64 release.
setlocal
pushd "%~dp0"
if not defined MSYS2_ROOT set "MSYS2_ROOT=C:\msys64"
set "GCC_BIN=%MSYS2_ROOT%\ucrt64\bin"
if not exist "%GCC_BIN%\gcc.exe" (
    for /f "delims=" %%G in ('where gcc 2^>nul') do if not defined GCC_FOUND (
        set "GCC_FOUND=%%G"
    )
)
if defined GCC_FOUND for %%G in ("%GCC_FOUND%") do set "GCC_BIN=%%~dpG"
if not exist "%GCC_BIN%\gcc.exe" (
    echo ERROR: Install MSYS2 UCRT64 gcc or set MSYS2_ROOT.
    popd
    exit /b 1
)
if not defined RAYLIB_DIR for %%P in ("%GCC_BIN%\..") do set "RAYLIB_DIR=%%~fP"
if not defined PYTHON set "PYTHON=python"

call "%~dp0build_release.bat" build
if errorlevel 1 (
    popd
    exit /b 1
)

"%PYTHON%" tools\package_desktop.py --platform windows-x64 ^
    --binary hurling_3d.exe --dll-dir "%GCC_BIN%" --dll-dir "%RAYLIB_DIR%\bin" ^
    --objdump "%GCC_BIN%\objdump.exe" --output dist --compiler "MSYS2 UCRT64 gcc" ^
    --raylib-version "%RAYLIB_VERSION%" --smoke
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
