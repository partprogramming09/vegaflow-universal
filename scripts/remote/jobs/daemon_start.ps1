<#
.SYNOPSIS
    Starts the VegaFlow daemon with the VegaFlow-Start task (desktop session, elevated) and waits for it to run.
#>
$ErrorActionPreference = 'Stop'
Start-ScheduledTask -TaskName 'VegaFlow-Start'
$deadline = (Get-Date).AddSeconds(40)
# The daemon and the GUI are both vegaflow_daemon.exe: tell them apart by the command line (the task runs `--daemon`).
function Get-VfDaemon { Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } | Select-Object -First 1 }
while (-not (Get-VfDaemon) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
$c = Get-VfDaemon
$d = if ($c) { Get-Process -Id $c.ProcessId -ErrorAction SilentlyContinue }
if (-not $d) { throw 'El daemon no arranco con VegaFlow-Start.' }
'daemon pid={0} sesion={1}' -f $d.Id, $d.SessionId
