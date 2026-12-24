<#
  Guitar Lab - start the app and open it in the browser.
  Default: this computer only (127.0.0.1).
  -Lan: reachable from a phone on the same Wi-Fi.
  -Https: TLS with a local self-signed certificate (needed for the phone microphone).
  Close the window to stop it.
#>
param([int]$Port = 8000, [switch]$NoBrowser, [switch]$Lan, [switch]$Https)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$Root = Split-Path -Parent $PSScriptRoot
$OnWindows = $env:OS -eq 'Windows_NT'
if ($OnWindows) { $Py = Join-Path $Root '.venv\Scripts\python.exe' } else { $Py = Join-Path $Root '.venv/bin/python' }
$Ui = Join-Path $Root 'dist'
$Bind = if ($Lan) { '0.0.0.0' } else { '127.0.0.1' }
$Scheme = if ($Https) { 'https' } else { 'http' }

function Stop-WithMessage([string]$Message) {
  Write-Host $Message -ForegroundColor Red
  exit 1
}
if (-not (Test-Path $Py)) { Stop-WithMessage 'Guitar Lab is not installed yet. Double-click install.bat in this folder first.' }
if (-not (Test-Path (Join-Path $Ui 'index.html'))) { Stop-WithMessage 'The studio has not been built. Run install.bat again.' }

function Health-Url([int]$P) { return "${Scheme}://127.0.0.1:$P/api/health" }
function Is-GuitarLab([int]$P) {
  try {
    if ($Https) {
      if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        $raw = & curl.exe -sk --max-time 2 (Health-Url $P)
        return $raw -match 'Fretwork Python engine'
      }
      return $false
    }
    $r = Invoke-RestMethod -Uri (Health-Url $P) -TimeoutSec 2
    return $r.service -eq 'Fretwork Python engine'
  } catch { return $false }
}
function Is-Free([int]$P) {
  try {
    $listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, $P)
    $listener.Start(); $listener.Stop(); return $true
  } catch { return $false }
}
function Open-Browser([string]$Url) {
  if ($NoBrowser) { return }
  if ($OnWindows) { Start-Process $Url } elseif (Get-Command xdg-open -ErrorAction SilentlyContinue) { Start-Process xdg-open $Url }
}
function Lan-Addresses {
  try {
    return @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
      Where-Object { $_.IPAddress -notlike '127.*' -and $_.PrefixOrigin -ne 'WellKnown' } |
      Select-Object -ExpandProperty IPAddress -Unique)
  } catch { return @() }
}

# Already running? Just open it.
if (Is-GuitarLab $Port) {
  Write-Host "Guitar Lab is already running at ${Scheme}://localhost:$Port"
  Open-Browser "${Scheme}://localhost:$Port"
  exit 0
}
while (-not (Is-Free $Port)) { $Port++ }
$Url = "${Scheme}://localhost:$Port"

try { $Host.UI.RawUI.WindowTitle = 'Guitar Lab - close this window to stop' } catch {}
Write-Host 'Starting Guitar Lab...' -ForegroundColor Cyan
$env:FRETWORK_UI_DIR = $Ui
$env:FRETWORK_LOCAL_APP = '1'   # lets uninstall/update stop it (local requests only)
$env:FRETWORK_LAN = if ($Lan) { '1' } else { '0' }
$env:FRETWORK_HTTPS = if ($Https) { '1' } else { '0' }

$uvicorn = @('-m', 'uvicorn', 'server.app:app', '--host', $Bind, '--port', "$Port", '--log-level', 'warning')
if ($Https) {
  $certOut = & $Py -m server.lan_cert
  if ($LASTEXITCODE -ne 0) { Stop-WithMessage 'Could not create an HTTPS certificate. Install Git for Windows (OpenSSL) and try again.' }
  $lines = @($certOut | Where-Object { $_ })
  if ($lines.Count -lt 2) { Stop-WithMessage 'HTTPS certificate paths were not returned.' }
  $uvicorn += @('--ssl-certfile', $lines[0], '--ssl-keyfile', $lines[1])
}

$proc = Start-Process -FilePath $Py -WorkingDirectory $Root -NoNewWindow -PassThru -ArgumentList $uvicorn

$ready = $false
for ($i = 0; $i -lt 120; $i++) {
  if ($proc.HasExited) { Stop-WithMessage 'Guitar Lab stopped while starting. Run install.bat again; the log is windows\install.log.' }
  if (Is-GuitarLab $Port) { $ready = $true; break }
  Start-Sleep -Milliseconds 500
}
if (-not $ready) { Stop-WithMessage 'Guitar Lab did not start within a minute.' }

Write-Host ''
Write-Host "Guitar Lab is running at $Url" -ForegroundColor Green
if ($Lan) {
  Write-Host 'LAN mode: a phone on the same Wi-Fi can open:' -ForegroundColor Green
  foreach ($ip in Lan-Addresses) {
    Write-Host "  ${Scheme}://${ip}:$Port"
    Write-Host "  ${Scheme}://${ip}:$Port/?phone=1"
  }
  if (-not $Https) {
    Write-Host 'Phone microphone needs HTTPS. Use start-lan-https.bat for recording on the phone.' -ForegroundColor Yellow
  } else {
    Write-Host 'On the phone, accept the certificate warning once so the microphone can open.' -ForegroundColor Yellow
  }
  Write-Host 'If the phone cannot connect, allow inbound TCP 8000 on Private networks in Windows Firewall.'
  Write-Host 'See guitar-lab\PHONE_LAN.md'
} else {
  Write-Host 'This session is only on this computer. For a phone, use start-lan.bat.'
}
Write-Host 'Keep this window open while you use it. Close it to stop Guitar Lab.'
Open-Browser $Url
$proc.WaitForExit()
