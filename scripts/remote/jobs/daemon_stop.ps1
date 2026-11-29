<#
.SYNOPSIS
    Stops the VegaFlow daemon with a clean shutdown (VegaFlow-Stop task) and waits for it to exit.
#>
$ErrorActionPreference = 'Stop'
Start-ScheduledTask -TaskName 'VegaFlow-Stop'
$deadline = (Get-Date).AddSeconds(40)
# Only the daemon (`--daemon`) is waited for: an open GUI is also vegaflow_daemon.exe and stays open.
function Get-VfDaemon { Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } }
while ((Get-VfDaemon) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
if (Get-VfDaemon) { throw 'El daemon no salio tras VegaFlow-Stop.' }
'daemon parado'
