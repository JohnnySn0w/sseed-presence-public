# echo-mic-relay laptop-side supervised launcher.
#
# Invoked by the EchoMicListener scheduled task at logon. Two responsibilities:
#   1. Nudge the device-side stream on (start_stream.sh is idempotent).
#   2. Keep `python listen_and_publish.py` alive in a supervised restart loop.
#
# Standing (dir = $env:USERPROFILE\echo-mic-relay\) so a user other than
# 'user' can install this without rewriting any paths.

$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $dir
$log = Join-Path $dir 'listener.log'
$errlog = Join-Path $dir 'listener.err.log'
$outlog = Join-Path $dir 'listener.out.log'

function Log($msg) {
  $ts = Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'
  Add-Content -Path $log -Value "[$ts] $msg"
}

Log 'launcher starting'

# Fire the device stream once on launch. start_stream.sh runs its own restart
# loop on device, so we don't retry from here -- a single successful nudge
# leaves the device supervising itself. Best-effort: a failed nudge (device
# unreachable, ssh dropped) doesn't stop the laptop-side listener from coming
# up; the display side is useful regardless of the device's capture state.
try {
  Log 'nudging device stream on'
  $out = ssh -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o BatchMode=yes root@bridgething.local 'bash /var/echo-mic-publish/start_stream.sh' 2>&1
  Log "device nudge: $out"
} catch { Log "device nudge failed: $_" }

# Supervised loop for the listener. Any exit (crash, MQTT drop past retry,
# private network flap) is caught here and restart happens after 5 s.
while ($true) {
  Log 'launching listener'
  try {
    $p = Start-Process -FilePath python -ArgumentList 'listen_and_publish.py' -RedirectStandardError $errlog -RedirectStandardOutput $outlog -NoNewWindow -PassThru -Wait
    Log "listener exited code=$($p.ExitCode)"
  } catch { Log "launcher error: $_" }
  Start-Sleep -Seconds 5
}
