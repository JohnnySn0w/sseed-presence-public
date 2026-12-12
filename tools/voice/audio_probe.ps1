Write-Output "=== SAPI installed voices ==="
Add-Type -AssemblyName System.Speech
$synth = New-Object System.Speech.Synthesis.SpeechSynthesizer
foreach ($v in $synth.GetInstalledVoices()) {
  $vi = $v.VoiceInfo
  Write-Output ("  " + $vi.Name + "  [" + $vi.Culture + ", " + $vi.Gender + ", " + $vi.Age + "]  enabled=" + $v.Enabled)
}
$synth.Dispose()

Write-Output "=== default-output switch tooling ==="
$m = Get-Module -ListAvailable AudioDeviceCmdlets -ErrorAction SilentlyContinue
if ($m) { Write-Output ("  AudioDeviceCmdlets: " + ($m | Select-Object -First 1 -Expand Version)) } else { Write-Output "  AudioDeviceCmdlets: (not installed)" }
foreach ($t in @("nircmd.exe","SoundVolumeView.exe","svcl.exe")) {
  $c = Get-Command $t -ErrorAction SilentlyContinue
  if ($c) { Write-Output ("  " + $t + " : " + $c.Source) } else { Write-Output ("  " + $t + " : (not found)") }
}

Write-Output "=== bluetoothctl-equivalent: paired BT audio endpoints ==="
Get-PnpDevice -Class MEDIA -ErrorAction SilentlyContinue |
  Where-Object { $_.FriendlyName -match 'Bluetooth|A2DP|Hands-Free|H01' } |
  Select-Object FriendlyName, Status | Format-Table -Auto | Out-String -Width 200
