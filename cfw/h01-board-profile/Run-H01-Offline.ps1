param(
    [ValidateSet('Check', 'Probe', 'StockFlash', 'Flash', 'Restore')]
    [string]$Action = 'Check'
)
$ErrorActionPreference = 'Stop'
$kitRoot = $PSScriptRoot
$manifest = Get-Content -LiteralPath (Join-Path $kitRoot 'kit-manifest.json') -Raw | ConvertFrom-Json
$pythonExe = Join-Path $env:LOCALAPPDATA 'Programs/Python/Python310/python.exe'
$cliPath = Join-Path $kitRoot 'client/qix.py'
$firmwarePath = Join-Path $kitRoot 'firmware/h01-discovery-v1.ufw'
if ($Action -eq 'StockFlash') {
    $firmwarePath = Join-Path $kitRoot 'firmware/h01-oem-original.bin'
}
$restorePath = Join-Path $kitRoot 'firmware/h01-oem-restore-native.ufw'
$macAddress = '00:00:5E:00:53:8C'
$logDir = Join-Path $kitRoot 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$logPath = Join-Path $logDir ((Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + $Action + '.txt')
Start-Transcript -Path $logPath | Out-Null
try {
    if (-not (Test-Path -LiteralPath $pythonExe)) { throw 'Local Python 3.10 is missing. No downloads are attempted.' }
    foreach ($file in $manifest.files) {
        $filePath = Join-Path $kitRoot $file.path
        if (-not (Test-Path -LiteralPath $filePath -PathType Leaf)) { throw ('Missing kit file: ' + $file.path) }
        if ((Get-FileHash -LiteralPath $filePath -Algorithm SHA256).Hash -ne $file.sha256) {
            throw ('Kit file hash mismatch: ' + $file.path)
        }
    }
    $env:PYTHONPATH = (Join-Path $kitRoot 'client') + ';' + (Join-Path $kitRoot 'lib')
    $env:PYTHONUTF8 = '1'
    # Use the pinned local libraries only; all device commands are local Bluetooth.
    & $pythonExe -c 'import bleak, cryptography, winrt.windows.devices.bluetooth; from qix_ble.update_manager import validate_qix_wrapper; from pathlib import Path; import sys; validate_qix_wrapper(Path(sys.argv[1]).read_bytes())' $firmwarePath
    if ($LASTEXITCODE -ne 0) { throw 'Offline runtime or firmware validation failed.' }
    Write-Host 'Kit hashes, Python, BLE libraries, and selected image wrapper verified.'
    if ($Action -eq 'Check') {
        Write-Host 'No device connection or firmware write performed.'
        return
    }
    Write-Host 'Keep the badge on USB power near the laptop. Turn phone Bluetooth off.'
    Write-Host 'Keep this window open; Wi-Fi and the Codex chat can disconnect.'
    if ($Action -eq 'Restore') {
        Write-Host 'Restore uses native RCSP OTA (AE00) to return to the included OEM image.'
        Write-Host 'If the custom menu is running, open its Update/Actualizar page first.'
        Write-Host 'BLE restore on this H01 is not yet hardware-verified.'
        if ((Read-Host 'To attempt OEM restore on the powered badge, type RESTORE H01') -cne 'RESTORE H01') {
            throw 'Restore cancelled before any OTA command.'
        }
        & $pythonExe $cliPath rcsp-flash $macAddress $restorePath --probe-only --json
        if ($LASTEXITCODE -ne 0) { throw 'Restore probe rejected; no firmware transfer started.' }
        & $pythonExe $cliPath rcsp-flash $macAddress $restorePath --json
        if ($LASTEXITCODE -ne 0) { throw 'Restore failed. Keep badge powered; preserve this log.' }
        Write-Host 'OEM transfer completed. Confirm the badge boots normally.'
        return
    }
    $batteryOutput = & $pythonExe $cliPath battery $macAddress --json
    if ($LASTEXITCODE -ne 0) { throw 'Battery read failed; no firmware write started.' }
    $battery = ($batteryOutput -join "`n") | ConvertFrom-Json
    if ($null -eq $battery.percent -or $battery.percent -lt 30) {
        throw 'Battery is unknown or below 30%; no firmware write started.'
    }
    Write-Host ('Battery: ' + $battery.percent + '%')
    if ($Action -eq 'Probe') {
        & $pythonExe $cliPath flash $macAddress $firmwarePath --probe-only --oem
        if ($LASTEXITCODE -ne 0) { throw 'Candidate probe failed; no firmware data sent.' }
        Write-Host 'Request header accepted. No firmware data sent; the badge may briefly show updating.'
        return
    }
    $confirmation = 'FLASH H01'
    if ($Action -eq 'StockFlash') {
        $confirmation = 'FLASH STOCK H01'
        Write-Host 'Selected: original H01 OEM firmware V11.1.0.7 (2026-05-14), no custom app.'
        Write-Host 'This writes firmware and tests OEM OTA transfer and reboot. Settings/content may change.'
        Write-Host 'It does not validate CFW board wiring or custom-to-OEM rollback.'
    } else {
        Write-Host 'This is the first H01 CFW boot test: display wiring and audio remain unverified.'
        Write-Host 'The candidate preserves OEM uboot. A blank screen is possible; BLE restore is unverified on this unit.'
    }
    if ((Read-Host ('To write this image now, type ' + $confirmation)) -cne $confirmation) {
        throw 'Flash cancelled before firmware write.'
    }
    # No separate probe here: a probe already passed in preparation. Start one full OTA
    # session; the CLI validates the header again and manages transfer reconnect/resume.
    & $pythonExe $cliPath flash $macAddress $firmwarePath --oem
    if ($LASTEXITCODE -ne 0) {
        throw 'Flash failed. Keep badge powered. Do not repeatedly restart; preserve this log for diagnosis.'
    }
    Write-Host 'Firmware transfer completed. Allow the badge to reboot; check display and buttons.'
    if ($Action -eq 'StockFlash') {
        Write-Host 'Verify normal stock boot and behavior before deciding whether to run FLASH-H01.cmd.'
    }
    Write-Host 'A successful transfer does not prove the board boots correctly.'
} finally {
    Stop-Transcript | Out-Null
    Write-Host ('Log saved to: ' + $logPath)
}
