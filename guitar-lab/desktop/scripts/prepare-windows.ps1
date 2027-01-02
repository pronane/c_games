# Build the Windows runtime that electron-builder packs: embeddable CPython plus
# the Guitar Lab server and studio. Does not download Demucs, Riley, GOAT or user audio.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$PSNativeCommandUseErrorActionPreference = $true

$Desktop = Split-Path -Parent $PSScriptRoot
$Lab = Split-Path -Parent $Desktop
$Stage = Join-Path $Desktop 'stage'
$PythonDir = Join-Path $Stage 'python'
$AppDir = Join-Path $Stage 'app'
$PyVersion = '3.12.10'
$EmbedUrl = "https://www.python.org/ftp/python/$PyVersion/python-$PyVersion-embed-amd64.zip"
$Cache = Join-Path $Desktop '.cache'
New-Item -ItemType Directory -Force -Path $Cache, $Stage | Out-Null

function Get-File([string]$Url, [string]$Out) {
  if (Test-Path $Out) { return }
  Write-Host "Downloading $Url"
  Invoke-WebRequest -Uri $Url -OutFile $Out
}

Write-Host '==> Building the studio'
Push-Location $Lab
try {
  npm ci --no-audit --no-fund --loglevel=error
  if ($LASTEXITCODE -ne 0) { throw 'npm ci failed' }
  npm run build
  if ($LASTEXITCODE -ne 0) { throw 'studio build failed' }
} finally {
  Pop-Location
}

Write-Host '==> Staging application files'
if (Test-Path $Stage) { Remove-Item -LiteralPath $Stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $PythonDir, $AppDir | Out-Null
Copy-Item -Path (Join-Path $Lab 'server') -Destination (Join-Path $AppDir 'server') -Recurse
Copy-Item -Path (Join-Path $Lab 'shared') -Destination (Join-Path $AppDir 'shared') -Recurse
Copy-Item -Path (Join-Path $Lab 'dist') -Destination (Join-Path $AppDir 'dist') -Recurse
Get-ChildItem -Path (Join-Path $AppDir 'server') -Recurse -Directory -Filter '__pycache__' | Remove-Item -Recurse -Force
Get-ChildItem -Path (Join-Path $AppDir 'server') -Recurse -Directory -Filter 'tests' | Remove-Item -Recurse -Force
# Never ship weights, caches or private audio.
foreach ($banned in @('.cache', 'models', '*.th', '*.pth', '*.ckpt', '*.onnx')) {
  Get-ChildItem -Path $AppDir -Recurse -Force -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -like $banned } |
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
}
# Basic Pitch's Apache-2.0 ONNX lives inside site-packages after pip install, not in git.

Write-Host '==> Embeddable Python' $PyVersion
$Zip = Join-Path $Cache "python-$PyVersion-embed-amd64.zip"
Get-File $EmbedUrl $Zip
Expand-Archive -LiteralPath $Zip -DestinationPath $PythonDir -Force
$Pth = Get-ChildItem $PythonDir -Filter 'python*._pth' | Select-Object -First 1
if (-not $Pth) { throw 'Embeddable Python ._pth file is missing.' }
$pthText = Get-Content -LiteralPath $Pth.FullName
$pthText = $pthText | ForEach-Object { if ($_ -eq '#import site') { 'import site' } else { $_ } }
if ($pthText -notcontains 'Lib\site-packages') { $pthText += 'Lib\site-packages' }
if ($pthText -notcontains 'import site') { $pthText += 'import site' }
# Embeddable Python ignores PYTHONPATH; the staged app lives next to this runtime.
if ($pthText -notcontains '..\app') { $pthText += '..\app' }
Set-Content -LiteralPath $Pth.FullName -Value $pthText -Encoding ascii

$Py = Join-Path $PythonDir 'python.exe'
$GetPip = Join-Path $Cache 'get-pip.py'
Get-File 'https://bootstrap.pypa.io/get-pip.py' $GetPip
& $Py $GetPip --no-warn-script-location
if ($LASTEXITCODE -ne 0) { throw 'get-pip failed' }

Write-Host '==> Installing engine packages (CPU PyTorch)'
& $Py -m pip install --disable-pip-version-check --no-warn-script-location -r (Join-Path $Lab 'server\requirements-transcription.txt')
if ($LASTEXITCODE -ne 0) { throw 'transcription requirements failed' }
& $Py -m pip install --disable-pip-version-check --no-warn-script-location --no-deps basic-pitch==0.4.0
if ($LASTEXITCODE -ne 0) { throw 'basic-pitch failed' }
& $Py -m pip install --disable-pip-version-check --no-warn-script-location torch torchaudio --index-url https://download.pytorch.org/whl/cpu
if ($LASTEXITCODE -ne 0) { throw 'CPU torch failed' }
& $Py -m pip install --disable-pip-version-check --no-warn-script-location demucs==4.1.0 cryptography
if ($LASTEXITCODE -ne 0) { throw 'demucs/cryptography failed' }

Write-Host '==> Checking the staged server imports'
Push-Location $AppDir
try {
  & $Py -c "import server.app, server.desktop; print('imports ok')"
  if ($LASTEXITCODE -ne 0) { throw 'staged server import failed' }
} finally {
  Pop-Location
}

# Confirm no Demucs / GOAT / user weights slipped into the stage.
$weights = Get-ChildItem -Path $Stage -Recurse -Include *.th, guitar-fl.pth, guitar-gaps.pth, *.ckpt -ErrorAction SilentlyContinue
if ($weights) { throw ("Refusing to pack model weights: " + ($weights.FullName -join ', ')) }

Write-Host 'Windows runtime staged at' $Stage
