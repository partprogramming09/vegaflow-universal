<#
.SYNOPSIS
    Closes Octopath Traveler II and puts back the Engine.ini and the daemon config.json that the octo job saved.
.DESCRIPTION
    Stop-Process on the game (a kill, so the game does not write its config on the way out). Then, if the octo job left
    its config copy in C:\ProgramData\VegaFlow\octo, stops the daemon, copies it back over config.json, checks the
    SHA-256 and deletes the copy. Then the same with the Engine.ini snapshot, and removes the daemon's .vegaflow.bak when
    its hash matches the restored Engine.ini. A stale copy must never overwrite a later, legitimate change. Safe to run twice.
#>
$ErrorActionPreference = 'Stop'
$exe = 'Octopath_Traveler2-Win64-Shipping'
$ini = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Octopath_Traveler2\Saved\Config\WindowsNoEditor\Engine.ini'
$snap = 'C:\ProgramData\VegaFlow\octo\Engine.orig.ini'
$cfg = 'C:\ProgramData\VegaFlow\config\config.json'
$cfgOrig = 'C:\ProgramData\VegaFlow\octo\config.orig.json'

$n = @(Get-Process $exe -ErrorAction SilentlyContinue).Count
Get-Process $exe -ErrorAction SilentlyContinue | Stop-Process -Force
$deadline = (Get-Date).AddSeconds(20)
while ((Get-Process $exe -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
if (Get-Process $exe -ErrorAction SilentlyContinue) { throw 'El juego sigue abierto tras Stop-Process.' }
"juego cerrado=$n"

# The daemon and the GUI are both vegaflow_daemon.exe: tell them apart by the command line (the task runs `--daemon`).
function Get-VfDaemon { Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } | Select-Object -First 1 }

if (Test-Path -LiteralPath $cfgOrig) {
    if (Get-VfDaemon) { & (Join-Path $PSScriptRoot 'daemon_stop.ps1') }
    Copy-Item -LiteralPath $cfgOrig -Destination $cfg -Force
    $a = (Get-FileHash -LiteralPath $cfgOrig).Hash
    $b = (Get-FileHash -LiteralPath $cfg).Hash
    if ($a -ne $b) { throw "config.json restaurado no coincide con la copia ($b, copia $a); la copia se conserva en $cfgOrig." }
    Remove-Item -LiteralPath $cfgOrig -Force
    "config=restaurado sha256=$b"
} else {
    "config=sin copia del job (no se toco)"
}

if (Test-Path -LiteralPath $snap) {
    Copy-Item -LiteralPath $snap -Destination $ini -Force
    $a = (Get-FileHash -LiteralPath $snap).Hash
    $b = (Get-FileHash -LiteralPath $ini).Hash
    if ($a -ne $b) { throw "Engine.ini restaurado no coincide con la copia ($b, copia $a); la copia se conserva en $snap." }
    Remove-Item -LiteralPath $snap -Force
    "engine_ini=restaurado sha256=$b"
    $bak = $ini + '.vegaflow.bak'
    if (Test-Path -LiteralPath $bak) {
        if ((Get-FileHash -LiteralPath $bak).Hash -eq $b) { Remove-Item -LiteralPath $bak -Force; 'vegaflow_bak=borrado' }
        else { 'vegaflow_bak=distinto (se conserva)' }
    }
} else {
    "engine_ini=sin copia del job (no se toco) sha256=$((Get-FileHash -LiteralPath $ini).Hash)"
}
