<#
.SYNOPSIS
    Emergency switch: stops the daemon with a clean shutdown, restores the power profile and stock values, and closes drawstress.
#>
$ErrorActionPreference = 'Continue'
$root = 'C:\ProgramData\VegaFlow'

# The one with --daemon: an open GUI is also vegaflow_daemon.exe and has no stop event.
$dc = Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } | Select-Object -First 1
$d = if ($dc) { Get-Process -Id $dc.ProcessId -ErrorAction SilentlyContinue }
if ($d) {
    try {
        $ev = [Threading.EventWaitHandle]::OpenExisting('Global\VegaFlowStop')
        [void]$ev.Set()
        if (-not $d.WaitForExit(20000)) { 'AVISO: el daemon no salio en 20 s' } else { 'daemon parado con cierre limpio' }
    } catch { "AVISO: no se pudo senalar el cierre: $($_.Exception.Message)" }
}
& "$root\vegaflow_daemon.exe" --apu-balanced 2>&1 | ForEach-Object { "apu-balanced: $_" }
Get-Process drawstress -ErrorAction SilentlyContinue | Stop-Process -Force
& "$root\tweaks_state.ps1" -Restore -Apply 2>&1
