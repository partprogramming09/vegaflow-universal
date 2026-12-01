<#
.SYNOPSIS
    Closes the test-build GUI opened by the gui job. It only matches a C:\dev\vf-run\build\vegaflow_daemon.exe whose command line has --gui, never a daemon or the installed copy.
#>
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$p = @(Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.ExecutablePath -eq $exe -and $_.CommandLine -match '(^|\s|")--gui(-local)?(\s|"|$)' })
$p | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
"gui cerradas=$($p.Count)"
