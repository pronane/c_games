# Launch the packaged (or staged) server and hit /api/health. Does not download models.
param(
  [string]$Python = '',
  [string]$AppRoot = '',
  [int]$TimeoutSec = 90
)
$ErrorActionPreference = 'Stop'
$Desktop = Split-Path -Parent $PSScriptRoot
if (-not $Python) { $Python = Join-Path $Desktop 'stage\python\python.exe' }
if (-not $AppRoot) { $AppRoot = Join-Path $Desktop 'stage\app' }
if (-not (Test-Path $Python)) { throw "Python runtime not found: $Python" }
if (-not (Test-Path (Join-Path $AppRoot 'server\desktop.py'))) { throw "Staged app not found: $AppRoot" }

$Data = Join-Path $env:TEMP ("guitar-lab-smoke-" + [guid]::NewGuid().ToString('n'))
New-Item -ItemType Directory -Force -Path $Data | Out-Null
$Ready = Join-Path $Data 'ready.url'
$Ui = Join-Path $AppRoot 'dist'
$env:FRETWORK_PACKAGED = '1'
$env:PYTHONPATH = $AppRoot
$env:FRETWORK_UI_DIR = $Ui
$env:FRETWORK_DATA_DIR = $Data
# Embeddable Python ignores PYTHONPATH; keep the app directory on sys.path via ._pth.
$Pth = Get-ChildItem (Split-Path -Parent $Python) -Filter 'python*._pth' | Select-Object -First 1
if ($Pth) {
  $pthText = @(Get-Content -LiteralPath $Pth.FullName)
  if ($pthText -notcontains '..\app') {
    $pthText += '..\app'
    Set-Content -LiteralPath $Pth.FullName -Value $pthText -Encoding ascii
  }
}

$proc = Start-Process -FilePath $Python -ArgumentList @(
  '-m', 'server.desktop', '--http', '--host', '127.0.0.1', '--ui', $Ui, '--data', $Data, '--ready-file', $Ready
) -WorkingDirectory $AppRoot -PassThru -WindowStyle Hidden

try {
  $url = $null
  for ($i = 0; $i -lt ($TimeoutSec * 5); $i++) {
    if ($proc.HasExited) { throw "Packaged server exited early with code $($proc.ExitCode)." }
    if (Test-Path $Ready) { $url = (Get-Content -LiteralPath $Ready -Raw).Trim(); break }
    Start-Sleep -Milliseconds 200
  }
  if (-not $url) { throw 'Packaged server did not write a ready URL.' }
  $health = $null
  for ($i = 0; $i -lt ($TimeoutSec * 5); $i++) {
    if ($proc.HasExited) { throw "Packaged server exited before health succeeded (code $($proc.ExitCode))." }
    try {
      $health = Invoke-RestMethod -Uri ($url.TrimEnd('/') + '/api/health') -TimeoutSec 2
      if ($health.service -eq 'Fretwork Python engine') { break }
    } catch {}
    Start-Sleep -Milliseconds 200
  }
  if (-not $health -or $health.service -ne 'Fretwork Python engine') {
    throw 'Health endpoint did not return the Guitar Lab engine.'
  }
  if ($health.models.separation.weights_verified) {
    throw 'Smoke test expected Demucs weights to be absent from the packaged app.'
  }
  Write-Host "Smoke test passed at $url"
} finally {
  if (-not $proc.HasExited) {
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    Get-Process -Name python -ErrorAction SilentlyContinue |
      Where-Object { $_.Path -eq $Python } |
      Stop-Process -Force -ErrorAction SilentlyContinue
  }
  Remove-Item -LiteralPath $Data -Recurse -Force -ErrorAction SilentlyContinue
}
