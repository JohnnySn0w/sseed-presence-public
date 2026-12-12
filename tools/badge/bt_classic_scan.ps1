# bt_classic_scan.ps1 -- classic-BT (BR/EDR) inquiry via WinRT, to diagnose why
# H01_Audio won't pair. Lists discoverable classic devices + pairability, then
# attempts a programmatic pair on the H01/Audio target and reports the EXACT
# DevicePairingResultStatus (the "why it fails" answer).
#
# Usage: powershell -ExecutionPolicy Bypass -File bt_classic_scan.ps1 [-Pair]
param([switch]$Pair)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Runtime.WindowsRuntime
[void][Windows.Devices.Enumeration.DeviceInformation, Windows.Devices.Enumeration, ContentType = WindowsRuntime]
[void][Windows.Devices.Bluetooth.BluetoothDevice, Windows.Devices.Bluetooth, ContentType = WindowsRuntime]

function Await($op, $resultType) {
    $asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() |
        Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and
                       $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
    $g = $asTask.MakeGenericMethod($resultType)
    $t = $g.Invoke($null, @($op)); $t.Wait(-1) | Out-Null; $t.Result
}

$sel = [Windows.Devices.Bluetooth.BluetoothDevice]::GetDeviceSelectorFromPairingState($false)
Write-Output "classic-BT (BR/EDR) inquiry (unpaired). querying..."
$devs = Await ([Windows.Devices.Enumeration.DeviceInformation]::FindAllAsync($sel)) ([Windows.Devices.Enumeration.DeviceInformationCollection])
Write-Output ("found " + $devs.Count + " unpaired classic device(s):`n")

foreach ($d in $devs) {
    $pi = $d.Pairing
    $mark = ""
    if ("$($d.Name)" -match "H01|Audio|JL|JieLi") { $mark = "   <<<<< TARGET" }
    Write-Output ("NAME: '" + $d.Name + "'  id=" + $d.Id +
                  "  CanPair=" + $pi.CanPair + " IsPaired=" + $pi.IsPaired +
                  " Protection=" + $pi.ProtectionLevel + $mark)
}

$target = $devs | Where-Object { "$($_.Name)" -match "H01|Audio" } | Select-Object -First 1
if (-not $target) {
    Write-Output "`n(no H01/Audio device in this pass -- rerun during its discovery window)"
    return
}

Write-Output "`n--- target H01_Audio ---"
Write-Output ("Name='" + $target.Name + "' CanPair=" + $target.Pairing.CanPair +
              " IsPaired=" + $target.Pairing.IsPaired)

if ($Pair) {
    Write-Output "`n--- attempting programmatic pair (reports the exact failure reason) ---"
    try {
        $res = Await ($target.Pairing.PairAsync([Windows.Devices.Enumeration.DevicePairingProtectionLevel]::None)) ([Windows.Devices.Enumeration.DevicePairingResult])
        Write-Output ("PAIR RESULT: Status=" + $res.Status + "  ProtectionUsed=" + $res.ProtectionLevelUsed)
    } catch {
        Write-Output ("PAIR THREW: " + $_.Exception.Message)
    }
}
