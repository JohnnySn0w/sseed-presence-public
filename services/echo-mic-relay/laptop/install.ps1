# Install the echo-mic-relay laptop-side pipeline into a fresh Windows profile.
#
# Puts listen_and_publish.py + run_listener.ps1 into $env:USERPROFILE\echo-mic-relay\
# and registers the EchoMicListener scheduled task (AtLogOn, RunLevel Highest,
# auto-restart on failure). Idempotent: re-running overwrites the scripts
# in-place and re-registers the task.
#
# Prerequisites (not installed by this script):
#   - Python 3.11+ on PATH (Windows Store python is fine).
#   - `pip install paho-mqtt`.
#   - An ssh key in ~\.ssh authorized on root@bridgething.local (BridgeThing
#     images ship passwordless root ssh by default over the USB-net).
#
# Usage:
#   powershell -File install.ps1

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dir = Join-Path $env:USERPROFILE 'echo-mic-relay'

if (-not (Test-Path $dir)) {
    New-Item -ItemType Directory -Path $dir | Out-Null
    Write-Host "created $dir"
}

foreach ($f in @('listen_and_publish.py', 'run_listener.ps1')) {
    $src = if ($f -eq 'listen_and_publish.py') { Join-Path (Split-Path $here) $f } else { Join-Path $here $f }
    Copy-Item -Path $src -Destination $dir -Force
    Write-Host "installed $f"
}

# Scheduled task
$taskName = 'EchoMicListener'
$launcher = Join-Path $dir 'run_listener.ps1'

if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
    Write-Host "removed existing task"
}

$action = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-WindowStyle Hidden -ExecutionPolicy Bypass -File `"$launcher`""
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -RestartInterval (New-TimeSpan -Minutes 1) -RestartCount 999
$principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest

Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Settings $settings -Principal $principal -Description 'Echo mic-publisher listener: relays Car Thing PCM to server mosquitto broker via paho-mqtt (T-3712 pivot).'

Write-Host "installed scheduled task '$taskName'"
Write-Host "start now: Start-ScheduledTask -TaskName $taskName"
Write-Host "tail log:  Get-Content ~\echo-mic-relay\listener.log -Wait"
