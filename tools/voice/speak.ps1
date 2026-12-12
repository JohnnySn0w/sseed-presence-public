# speak.ps1 -- synth-voice pipeline for the badge presence bridge persona.
# Synthesizes TEXT to a WAV via Windows SAPI, then plays it. Once the badge is
# paired as a Bluetooth A2DP audio device and selected as default output, this
# streams the bridge persona's voice to the badge speaker. Playback-to-default;
# device routing is done by selecting the badge as the default output device.
param(
  [Parameter(Mandatory = $true)][string]$Text,
  [string]$OutWav = "C:\Users\<user>\tts_out.wav",
  [string]$Voice = "",          # substring match on a SAPI voice name; empty = default
  [int]$Rate = 0,               # -10..10
  [switch]$NoPlay               # synth only, do not play (for headless validation)
)

Add-Type -AssemblyName System.Speech
$synth = New-Object System.Speech.Synthesis.SpeechSynthesizer
$synth.Rate = $Rate
if ($Voice -ne "") {
  $match = $synth.GetInstalledVoices() | Where-Object { $_.VoiceInfo.Name -like "*$Voice*" -and $_.Enabled } | Select-Object -First 1
  if ($match) { $synth.SelectVoice($match.VoiceInfo.Name); Write-Output ("voice: " + $match.VoiceInfo.Name) }
  else { Write-Output ("voice '$Voice' not found; using default") }
}

$synth.SetOutputToWaveFile($OutWav)
$synth.Speak($Text)
$synth.SetOutputToNull()
$synth.Dispose()

$fi = Get-Item $OutWav
Write-Output ("wrote " + $fi.FullName + "  (" + $fi.Length + " bytes)")

if (-not $NoPlay) {
  $player = New-Object System.Media.SoundPlayer $OutWav
  $player.PlaySync()
  Write-Output "played to default output device"
}
