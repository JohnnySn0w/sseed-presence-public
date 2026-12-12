param(
    [ValidateSet('Check', 'Probe', 'Flash')]
    [string]$Action = 'Check'
)
$ErrorActionPreference = 'Stop'
$kitRoot = $PSScriptRoot
$pythonExe = Join-Path $env:LOCALAPPDATA 'Programs/Python/Python310/python.exe'
$cliPath = Join-Path $kitRoot 'client/qix.py'
$wrappedPath = Join-Path $kitRoot 'firmware/h01-cpu-sleep-v9.ufw'
$nativePath = Join-Path $kitRoot 'firmware/h01-cpu-sleep-v9-rcsp.ufw'
$manifest = Get-Content -LiteralPath (Join-Path $kitRoot 'kit-manifest.json') -Raw | ConvertFrom-Json
$logDir = Join-Path $kitRoot 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$logPath = Join-Path $logDir ((Get-Date -Format 'yyyyMMdd-HHmmss') + '-CfwUpdate-' + $Action + '.txt')
Start-Transcript -Path $logPath | Out-Null
try {
    if (-not (Test-Path -LiteralPath $pythonExe)) { throw 'Local Python 3.10 is missing.' }
    foreach ($file in $manifest.files) {
        $filePath = Join-Path $kitRoot $file.path
        if (-not (Test-Path -LiteralPath $filePath -PathType Leaf)) { throw ('Missing kit file: ' + $file.path) }
        if ((Get-FileHash -LiteralPath $filePath -Algorithm SHA256).Hash -ne $file.sha256) {
            throw ('Kit file hash mismatch: ' + $file.path)
        }
    }
    $nativeManifest = Get-Content -LiteralPath ([IO.Path]::ChangeExtension($nativePath, '.json')) -Raw | ConvertFrom-Json
    if ((Get-FileHash -LiteralPath $nativePath -Algorithm SHA256).Hash -ne $nativeManifest.output_sha256) { throw 'Native image provenance hash mismatch.' }
    $env:PYTHONPATH = (Join-Path $kitRoot 'client') + ';' + (Join-Path $kitRoot 'lib')
    $env:PYTHONUTF8 = '1'
    $env:PYTHONDONTWRITEBYTECODE = '1'
    & $pythonExe -c 'import bleak, cryptography, winrt.windows.devices.bluetooth; from qix_ble.update_manager import validate_qix_wrapper; from pathlib import Path; import sys, json, hashlib; wrapped=Path(sys.argv[1]).read_bytes(); validate_qix_wrapper(wrapped); assert len(Path(sys.argv[2]).read_bytes()) > 64' $wrappedPath $nativePath
    if ($LASTEXITCODE -ne 0) { throw 'Offline runtime or candidate validation failed.' }
    Write-Host 'Validated kit: v9 guarded ordinary CPU sleep and entry/exit diagnostics; hardware untested. Native RCSP update.'
    if ($Action -eq 'Check') { Write-Host 'No device connection or firmware write performed.'; return }
    Write-Host 'Turn laptop Bluetooth on. On the CFW badge, open Settings > Update/Actualizar.'
    Write-Host 'Keep Update visible near the laptop. Charge beforehand; if USB switches to charging, unplug and reopen Update.'
    Write-Host 'Disconnect the laptop mouse session and turn phone Bluetooth off.'
    Write-Host 'This local window works independently of Wi-Fi and Codex.'
    & $pythonExe $cliPath rcsp-flash '00:00:5E:00:53:8C' $nativePath --probe-only --timeout 15 --json
    if ($LASTEXITCODE -ne 0) { throw 'Native RCSP probe failed. No firmware payload transfer started. Preserve this log.' }
    if ($Action -eq 'Probe') { Write-Host 'Native RCSP candidate probe accepted. No firmware write performed.'; return }
    Write-Host 'Native OTA has succeeded on this H01. Keep Update visible and the badge sufficiently charged.'
    if ((Read-Host 'To write v9 on the ready, sufficiently charged badge, type FLASH CFW H01') -cne 'FLASH CFW H01') {
        throw 'Cancelled before firmware transfer.'
    }
    & $pythonExe $cliPath rcsp-flash '00:00:5E:00:53:8C' $nativePath --timeout 15 --json
    if ($LASTEXITCODE -ne 0) { throw 'Native CFW update failed. Keep the badge powered and preserve this log.' }
    Write-Host 'Transfer completed. Allow reboot, then compare Settings sleep/wake counters before and after sleeping for 10s; check both-button wake, touch, Back and Update.'
} finally {
    Stop-Transcript | Out-Null
    Write-Host ('Log saved to: ' + $logPath)
}
