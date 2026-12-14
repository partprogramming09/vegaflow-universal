<#
.SYNOPSIS
    Interleaved A/B (ABBA) of an already-open game: VegaFlow daemon off versus on.
.DESCRIPTION
    With drawstress.exe running on the desktop, repeats -Reps times: one capture with the daemon off
    and another with the daemon on, alternating the order on each repetition (A,B / B,A / A,B ...).
    Before each capture it logs to ab_runs.log whether the daemon is running and the non-stock values.
    After stopping the daemon it logs whether it recorded a game session (session_reports.log).
    When done it prints a table with one row per capture.
.PARAMETER Api
    Label of the open game's API (d3d11 or d3d12); only used to name the captures.
.PARAMETER CooldownSeconds
    Seconds to wait between captures (never before the first one). Default 0 keeps the current behavior.
.PARAMETER MaxForeignCpuPct
    Maximum CPU percent used by everything except the game and vegaflow_daemon, sampled over 3 s before
    each capture. Above it, the script waits and measures again for up to 60 s; if it stays high, it logs
    the capture as noisy and captures anyway. Default 100 disables the check.
#>
param(
    [Parameter(Mandatory)][string]$Api,
    [int]$Reps = 5,
    [int]$Seconds = 30,
    [string]$WorkDir = 'C:\dev\vf-ab',
    [string]$Process = 'drawstress.exe',
    [int]$CooldownSeconds = 0,
    [double]$MaxForeignCpuPct = 100
)

$ErrorActionPreference = 'Stop'
$bench = Join-Path $PSScriptRoot 'bench.ps1'
$ab = Join-Path $WorkDir 'ab_profile.ps1'
$runsLog = Join-Path $WorkDir 'ab_runs.log'
# The daemon writes its log in <folder of its .exe>\logs (E2.6); the daemon runs from $WorkDir, so it is here.
# It rotates at 2 MB, so a session is detected by the last-write time, not by the size.
$sessionLog = Join-Path $WorkDir 'logs\session_reports.log'
function Get-LogStamp { if (Test-Path $sessionLog) { (Get-Item $sessionLog).LastWriteTimeUtc.Ticks } else { 0 } }
$procName = [IO.Path]::GetFileNameWithoutExtension($Process)

# Appends a timestamped line to ab_runs.log.
function Write-Run($msg) { Add-Content -Path $runsLog -Value ('{0} {1}' -f (Get-Date -Format o), $msg) }

# Returns the status-report values that differ from stock, on a single line.
function Get-Drift {
    (& (Join-Path $WorkDir 'tweaks_state.ps1') 2>&1 | Where-Object { $_ -match '\S' -and $_ -notmatch ' ok$' -and $_ -notmatch '^(valor|AMD|  |UserGpu|integridad|admin)' }) -join '; '
}

# Returns the CPU percent used by everything except the game and the daemon, sampled over 3 s.
function Get-ForeignCpuPct {
    $gameBefore = Get-Process $procName -ErrorAction SilentlyContinue | Select-Object -First 1
    $daemonBefore = Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Select-Object -First 1
    $t0 = if ($gameBefore) { $gameBefore.TotalProcessorTime } else { [TimeSpan]::Zero }
    $d0 = if ($daemonBefore) { $daemonBefore.TotalProcessorTime } else { [TimeSpan]::Zero }
    # Raw CIM counters (not Get-Counter paths, which are localized on non-English Windows): idle time delta over elapsed time.
    $q = "SELECT PercentProcessorTime, Timestamp_Sys100NS FROM Win32_PerfRawData_PerfOS_Processor WHERE Name='_Total'"
    $r0 = Get-CimInstance -Query $q
    Start-Sleep -Seconds 3
    $r1 = Get-CimInstance -Query $q
    $dt = [double]($r1.Timestamp_Sys100NS - $r0.Timestamp_Sys100NS)
    $total = if ($dt -gt 0) { 100.0 * (1.0 - [double]($r1.PercentProcessorTime - $r0.PercentProcessorTime) / $dt) } else { 0.0 }
    $gameAfter = Get-Process $procName -ErrorAction SilentlyContinue | Select-Object -First 1
    $daemonAfter = Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Select-Object -First 1
    $t1 = if ($gameAfter) { $gameAfter.TotalProcessorTime } else { $t0 }
    $d1 = if ($daemonAfter) { $daemonAfter.TotalProcessorTime } else { $d0 }
    $own = 100.0 * ([math]::Max(0.0, ($t1 - $t0).TotalSeconds) + [math]::Max(0.0, ($d1 - $d0).TotalSeconds)) / (3.0 * [Environment]::ProcessorCount)
    [math]::Round([math]::Max(0.0, $total - $own), 1)
}

# Captures one condition: checks the game is still alive, logs the state and measures with PresentMon.
function Invoke-Capture($cond, $i, $noisy = $false) {
    if (-not (Get-Process $procName -ErrorAction SilentlyContinue)) { throw "$Process ya no esta corriendo." }
    $label = "$cond-$Api-$i"
    $daemon = (Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Measure-Object).Count
    $suffix = if ($noisy) { ' ruidoso' } else { '' }
    Write-Run ("captura label=$label daemon=$daemon desviado=[$(Get-Drift)]$suffix")
    & $bench -Process $Process -Label $label -Seconds $Seconds -WarmupSeconds 5 | Out-Null
}

# Starts the daemon in the background and waits for it to apply its optimizations to the game.
function Start-Daemon {
    # conhost --headless: a hidden powershell still flashes a console that steals the game's foreground.
    Start-Process conhost.exe -WindowStyle Hidden -ArgumentList "--headless powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$ab`" -Start -Dir `"$WorkDir`""
    $deadline = (Get-Date).AddSeconds(30)
    while (-not (Get-Process vegaflow_daemon -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
    if (-not (Get-Process vegaflow_daemon -ErrorAction SilentlyContinue)) { throw 'El daemon no arranco.' }
    Start-Sleep -Seconds 10
}

# Stops the daemon with a clean shutdown and logs whether it recorded a game session.
function Stop-Daemon {
    $before = Get-LogStamp
    & powershell -NoProfile -ExecutionPolicy Bypass -File $ab -Stop -Dir $WorkDir | Out-Null
    $after = Get-LogStamp
    Write-Run ("stop-daemon sesion_registrada=$($after -gt $before)")
    Start-Sleep -Seconds 5
}

Write-Run "inicio api=$Api reps=$Reps seconds=$Seconds"
$firstCapture = $true
for ($i = 1; $i -le $Reps; $i++) {
    $order = if ($i % 2 -eq 1) { @('off', 'on') } else { @('on', 'off') }
    foreach ($cond in $order) {
        if (-not $firstCapture -and $CooldownSeconds -gt 0) { Start-Sleep -Seconds $CooldownSeconds }
        if ($cond -eq 'on') { Start-Daemon }
        $noisy = $false
        if ($MaxForeignCpuPct -lt 100) {
            $foreign = Get-ForeignCpuPct
            $deadline = (Get-Date).AddSeconds(60)
            while ($foreign -gt $MaxForeignCpuPct -and (Get-Date) -lt $deadline) {
                Start-Sleep -Milliseconds ([int](1000 * [math]::Min(5, [math]::Max(1, ($deadline - (Get-Date)).TotalSeconds))))
                $foreign = Get-ForeignCpuPct
            }
            if ($foreign -gt $MaxForeignCpuPct) {
                $noisy = $true
                Write-Run ("captura label=$cond-$Api-$i ruidoso cpu_ajena={0:N1}%" -f $foreign)
            }
        }
        Invoke-Capture $cond $i $noisy
        if ($cond -eq 'on') { Stop-Daemon }
        $firstCapture = $false
    }
}
Write-Run 'fin'
Get-Process $procName -ErrorAction SilentlyContinue | Stop-Process -Force

Get-ChildItem (Join-Path (Split-Path $PSScriptRoot) 'bench\results') -Filter "*-$Api-*.json" |
    Sort-Object LastWriteTime | ForEach-Object {
        $r = Get-Content $_.FullName -Raw | ConvertFrom-Json
        '{0},{1},{2},{3},{4},{5},{6}' -f $r.label, $r.frames, $r.avg_fps, $r.fps_1pct_low, $r.fps_0_1pct_low, $r.frametime_stddev_ms, $r.present_mode
    }
