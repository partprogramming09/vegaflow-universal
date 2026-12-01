<#
.SYNOPSIS
    Opens the GUI of the test build (C:\dev\vf-run\build, the one `vfdev cross-test` sends) on the desktop (session 1).
.DESCRIPTION
    Runs plain `--gui` (F6.5): the window is a client of the daemon's pipe, runs unelevated and applies nothing itself, so it
    needs no administrator session. The daemon must be started apart (job daemon-start, or an elevated
    `vegaflow_daemon.exe --daemon --observe`); without it the window opens and shows "daemon not active". The GUI and the daemon
    are both vegaflow_daemon.exe, so they are told apart by their command line. Buttons still act through the daemon if pressed:
    the keys job never presses them. It never touches the installed daemon in C:\ProgramData\VegaFlow.
    (The old in-process window is `--gui-local --observe`; it needs administrator.)
#>
param([string]$Mode = 'client')
$ErrorActionPreference = 'Stop'
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
if (-not (Test-Path $exe)) { throw "No existe ${exe}: corre vfdev cross-test antes." }
# Only a GUI of this test build (command line with --gui) is closed first; a daemon of the same exe is left alone.
@(Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.ExecutablePath -eq $exe -and $_.CommandLine -match '(^|\s|")--gui(-local)?(\s|"|$)' }) | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
# Mode=local: the in-process window (administrator session, --observe applies nothing); default: the pipe client.
$guiArgs = if ($Mode -eq 'local') { @('--gui-local', '--observe') } else { @('--gui') }
if ($Mode -eq 'local' -and -not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Mode=local needs an administrator session.' }
$p = Start-Process -FilePath $exe -ArgumentList $guiArgs -WorkingDirectory (Split-Path (Split-Path $exe)) -PassThru
Start-Sleep -Seconds 6
$g = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
if (-not $g) { throw 'La GUI salio al arrancar.' }
'gui pid={0} sesion={1} ventana="{2}"' -f $g.Id, $g.SessionId, $g.MainWindowTitle
