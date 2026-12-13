<#
.SYNOPSIS
    Interleaved A/B (ABBA) of the daemon running in the desktop session, using the VegaFlow-Start and VegaFlow-Stop tasks.
.DESCRIPTION
    Like ab_loop.ps1, but the daemon is started by the interactive, elevated scheduled task VegaFlow-Start,
    which runs in session 1 and can see the game (the detector only sees its own session's desktop).
    With the game already open on the desktop, it alternates captures with the daemon off and on, in the order
    A,B / B,A / A,B ... Before each capture it logs the state to ab_runs.log; after each stop it logs whether the
    daemon recorded a game session, and aborts if the running daemon is outside session 1.
.PARAMETER Api
    Label of the open game's API (d3d11 or d3d12); only used to name the captures.
.PARAMETER Sensors
    1 samples the ACPI thermal-zone temperature and CPU performance every 5 s during each capture and
    appends one sens row per capture at the end (power is not measured: the machine exposes no power counters).
.PARAMETER ConfigA
    Comma-separated key=value overrides applied to config.json for condition cfga (e.g. memory_purge=false,uma_memory_guard=false).
    When ConfigA or ConfigB is set, the loop runs an ABBA comparison between two daemon configurations (cfga vs cfgb) instead of daemon off vs on.
.PARAMETER KeepAlive
    1 asks Windows not to sleep or turn the display off while the loop runs (SetThreadExecutionState); released in the finally block.
.PARAMETER ConfigB
    Comma-separated key=value overrides applied to config.json for condition cfgb.
    Leave empty while setting ConfigA to compare ConfigA against the original config.json.
#>
param(
    [Parameter(Mandatory)][string]$Api,
    [int]$Reps = 5,
    [int]$Seconds = 30,
    [string]$Dir = 'C:\ProgramData\VegaFlow',
    [string]$Process = 'drawstress.exe',
    [string]$LabelPrefix = 'task',
    [ValidateSet('none', 'chrome', 'mix')][string]$Load = 'none',
    [ValidateRange(1, 12)][int]$LoadWorkers = 6,
    [ValidateSet('0', '1')][string]$Sensors = '0',
    [ValidateSet('0', '1')][string]$Warmup = '0',
    [string]$ConfigA = '',
    [string]$ConfigB = '',
    [ValidateSet('0', '1')][string]$KeepAlive = '0'
)

$ErrorActionPreference = 'Stop'
$bench = Join-Path $PSScriptRoot 'bench.ps1'
$runsLog = Join-Path $Dir 'ab_runs.log'
# The daemon writes its log in <folder of its .exe>\logs (E2.6); setup_tasks.ps1 installs the .exe in $Dir, so it is here.
# It rotates at 2 MB, so a session is detected by the last-write time, not by the size.
$sessionLog = Join-Path $Dir 'logs\session_reports.log'
# The daemon and an open GUI are both vegaflow_daemon.exe: the daemon is the one started with --daemon (its task does).
function Get-VfDaemon { Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } | Select-Object -First 1 }
function Get-LogStamp { if (Test-Path $sessionLog) { (Get-Item $sessionLog).LastWriteTimeUtc.Ticks } else { 0 } }
$procName = [IO.Path]::GetFileNameWithoutExtension($Process)
$sensRows = [System.Collections.Generic.List[string]]::new()

# Appends a timestamped line to ab_runs.log.
function Write-Run($msg) { Add-Content -Path $runsLog -Value ('{0} {1}' -f (Get-Date -Format o), $msg) }

# Parses comma-separated key=value overrides into typed values (bool, int, or string).
function ConvertFrom-ConfigOverrides([string]$Spec) {
    $map = [ordered]@{}
    if ([string]::IsNullOrWhiteSpace($Spec)) { return $map }
    foreach ($entry in ($Spec -split ',')) {
        $idx = $entry.IndexOf('=')
        if ($idx -le 0) { throw "Override invalido '$entry': se esperaba clave=valor." }
        $key = $entry.Substring(0, $idx).Trim()
        if ([string]::IsNullOrEmpty($key)) { throw "Override invalido '$entry': clave vacia." }
        $raw = $entry.Substring($idx + 1).Trim()
        $intVal = 0
        if ($raw -ieq 'true') { $val = $true }
        elseif ($raw -ieq 'false') { $val = $false }
        elseif ([int]::TryParse($raw, [Globalization.NumberStyles]::Integer, [Globalization.CultureInfo]::InvariantCulture, [ref]$intVal)) { $val = $intVal }
        else { $val = $raw }
        $map[$key] = $val
    }
    return $map
}

# Writes config.json from the saved original plus the condition's overrides (the daemon reads config.json only on startup).
function Set-ConditionConfig($cond) {
    $overrides = if ($cond -eq 'cfga') { $overridesA } else { $overridesB }
    $c = Get-Content -LiteralPath $cfgOrig -Raw | ConvertFrom-Json
    foreach ($kv in $overrides.GetEnumerator()) {
        $c | Add-Member -NotePropertyName $kv.Key -NotePropertyValue $kv.Value -Force
    }
    [IO.File]::WriteAllText($cfg, ($c | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
    $pairs = ($overrides.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' '
    Write-Run ("config cond=$cond" + $(if ($pairs) { " $pairs" } else { ' (original)' }))
}

# Returns the status-report values that differ from stock, on a single line.
function Get-Drift {
    (& (Join-Path $Dir 'tweaks_state.ps1') 2>&1 | Where-Object { $_ -match '\S' -and $_ -notmatch ' ok$' -and $_ -notmatch '^(valor|AMD|  |UserGpu|integridad|admin)' }) -join '; '
}

# Chrome profile folder and busy.html: the user area, not the runner's TEMP (Chrome does not start with WinBridge's protected TEMP).
$loadTemp = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Temp'

# Starts the background load and waits for it to settle. 'chrome': windowless Chrome burning CPU with LoadWorkers workers.
# 'mix': 3 Chrome tabs at a 40% duty cycle (bursts) and 2 processes that endlessly hash system files (like a launcher verifying files).
function Start-Load {
    if ($Load -eq 'none') { return }
    $page = Join-Path $loadTemp 'vf-busy.html'
    Copy-Item (Join-Path $Dir 'tools\busy.html') $page -Force
    $query = if ($Load -eq 'mix') { 'n=3&duty=40' } else { "n=$LoadWorkers" }
    Start-Process 'C:\Program Files\Google\Chrome\Application\chrome.exe' -ArgumentList '--headless=new', '--disable-gpu', '--no-first-run', "--user-data-dir=$(Join-Path $loadTemp 'vf-chrome-load')", "file:///$($page -replace '\\', '/')?$query" | Out-Null
    if ($Load -eq 'mix') {
        1..2 | ForEach-Object {
            Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile', '-Command', '$vfhashloop = 1; while ($true) { Get-ChildItem C:\Windows\System32 -Filter *.dll -File | Select-Object -First 300 | Get-FileHash -Algorithm SHA256 | Out-Null }' | Out-Null
        }
    }
    Start-Sleep -Seconds 8
}

# Closes only the processes Start-Load started: Chrome ones by their profile folder and hashing ones by their marker.
function Stop-Load {
    Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" | Where-Object { $_.CommandLine -match 'vf-chrome-load' } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" | Where-Object { $_.CommandLine -match 'vfhashloop' } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}

# Captures one condition: checks the game is still alive, logs the state and measures with PresentMon, with the background load if requested.
function Invoke-Capture($cond, $i) {
    if (-not (Get-Process $procName -ErrorAction SilentlyContinue)) { throw "$Process ya no esta corriendo." }
    $label = "$LabelPrefix-$cond-$Api-$i"
    $d = Get-VfDaemon
    Write-Run ("captura label=$label load=$Load daemon=$(if ($d) { "sesion$($d.SessionId)" } else { 'apagado' }) desviado=[$(Get-Drift)]")
    Start-Load
    $sampler = $null
    if ($Sensors -eq '1') {
        $sampler = Start-Job {
            while ($true) {
                $t = Get-CimInstance Win32_PerfFormattedData_Counters_ThermalZoneInformation | Select-Object -First 1
                $p = Get-CimInstance Win32_PerfFormattedData_Counters_ProcessorInformation -Filter "Name='_Total'"
                [pscustomobject]@{ temp = $t.HighPrecisionTemperature / 10 - 273.15; perf = [double]$p.PercentProcessorPerformance; mhz = [double]$p.ProcessorFrequency }
                Start-Sleep -Seconds 5
            }
        }
    }
    try { & $bench -Process $Process -Label $label -Seconds $Seconds -WarmupSeconds 5 | Out-Null } finally { Stop-Load }
    if ($sampler) {
        Stop-Job $sampler
        $samples = @(Receive-Job $sampler)
        Remove-Job $sampler -Force
        if ($samples.Count -gt 0) {
            $eff = ($samples | ForEach-Object { $_.mhz * $_.perf / 100 } | Measure-Object -Average).Average
            $sensRows.Add(('sens,{0},n={1},temp_first={2:F1},temp_avg={3:F1},temp_max={4:F1},temp_last={5:F1},perf_avg={6:F0},perf_min={7:F0},mhz_eff_avg={8:F0}' -f `
                $label, $samples.Count, $samples[0].temp, ($samples | Measure-Object temp -Average).Average, ($samples | Measure-Object temp -Maximum).Maximum, `
                $samples[-1].temp, ($samples | Measure-Object perf -Average).Average, ($samples | Measure-Object perf -Minimum).Minimum, $eff))
            # Per-minute average of temperature and performance (12 samples of 5 s), to see the trend over time.
            $minutes = for ($m = 0; $m * 12 -lt $samples.Count; $m++) {
                $b = $samples[($m * 12)..([math]::Min($samples.Count, ($m + 1) * 12) - 1)]
                '{0}:{1:F1}C/{2:F0}%' -f ($m + 1), ($b | Measure-Object temp -Average).Average, ($b | Measure-Object perf -Average).Average
            }
            $sensRows.Add("sensmin,$label,$($minutes -join ' ')")
        }
    }
}

# Launches the VegaFlow-Start task and waits for the daemon to run in session 1 and apply its optimizations.
function Start-Daemon {
    Start-ScheduledTask -TaskName 'VegaFlow-Start'
    $deadline = (Get-Date).AddSeconds(40)
    while (-not (Get-VfDaemon) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
    $d = Get-VfDaemon
    if (-not $d) { throw 'El daemon no arranco con VegaFlow-Start.' }
    if ($d.SessionId -eq 0) { throw 'El daemon corre en la sesion 0: no vera el juego.' }
    Start-Sleep -Seconds 10
}

# Waits for the VegaFlow-Start and VegaFlow-Stop tasks to stop running; returns false if the limit is exceeded.
function Wait-TasksIdle($seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        $busy = @('VegaFlow-Start', 'VegaFlow-Stop') | Where-Object { (Get-ScheduledTask -TaskName $_).State -eq 'Running' }
        if (-not $busy) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

# Launches the VegaFlow-Stop task, waits for the tasks to finish and logs whether it recorded a game session.
function Stop-Daemon {
    $before = Get-LogStamp
    Start-ScheduledTask -TaskName 'VegaFlow-Stop'
    Start-Sleep -Seconds 2
    if (-not (Wait-TasksIdle 90)) { throw 'Las tareas de arranque y parada siguen corriendo tras 90 s.' }
    if (Get-VfDaemon) { throw 'El daemon sigue corriendo tras VegaFlow-Stop.' }
    $after = Get-LogStamp
    Write-Run ("stop-daemon sesion_registrada=$($after -gt $before)")
    Start-Sleep -Seconds 5
}

$overridesA = ConvertFrom-ConfigOverrides $ConfigA
$overridesB = ConvertFrom-ConfigOverrides $ConfigB
$configMode = -not ([string]::IsNullOrWhiteSpace($ConfigA) -and [string]::IsNullOrWhiteSpace($ConfigB))
$cfg = Join-Path $Dir 'config\config.json'
$cfgOrig = Join-Path $Dir 'config\config.ab-orig.json'

# If the game is not open and it is drawstress, opens it with game.ps1 (the remote runner installs it next to this script).
if (-not (Get-Process $procName -ErrorAction SilentlyContinue)) {
    $game = Join-Path $PSScriptRoot 'game.ps1'
    if ($procName -ne 'drawstress' -or -not (Test-Path $game)) { throw "$Process no esta abierto." }
    & $game -Api $Api | Out-Null
}
# A backup left by an aborted run holds the true config: put it back first, in any mode, so nothing measures on a leftover config.
if (Test-Path -LiteralPath $cfgOrig) {
    Copy-Item -LiteralPath $cfgOrig -Destination $cfg -Force
    Remove-Item -LiteralPath $cfgOrig -Force
    Write-Run 'aviso: config huerfana restaurada'
}
if ($configMode) { Copy-Item -LiteralPath $cfg -Destination $cfgOrig -Force }
Write-Run "inicio api=$Api reps=$Reps seconds=$Seconds prefijo=$LabelPrefix warmup=$Warmup configA=[$ConfigA] configB=[$ConfigB]"
try {
    if ($KeepAlive -eq '1') {
        Add-Type -Namespace VF -Name Power -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint flags);'
        # ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED, in decimal: PowerShell reads 0x80000003 as a negative Int32.
        [void][VF.Power]::SetThreadExecutionState([uint32]2147483651)
    }
    # Warm-up capture: it does not count (its label does not match the final summary pattern).
    if ($Warmup -eq '1') {
        if ($configMode) {
            Set-ConditionConfig 'cfga'
            Start-Daemon
        }
        Start-Load
        try { & $bench -Process $Process -Label "$LabelPrefix-warmup" -Seconds $Seconds -WarmupSeconds 5 | Out-Null } finally {
            Stop-Load
            if ($configMode) { Stop-Daemon }
        }
    }
    for ($i = 1; $i -le $Reps; $i++) {
        $order = if ($configMode) {
            if ($i % 2 -eq 1) { @('cfga', 'cfgb') } else { @('cfgb', 'cfga') }
        } else {
            if ($i % 2 -eq 1) { @('off', 'on') } else { @('on', 'off') }
        }
        foreach ($cond in $order) {
            if ($configMode) {
                # Restart the daemon per condition because hot-reload does not revert already-applied tweaks.
                Set-ConditionConfig $cond
                Start-Daemon
                Invoke-Capture $cond $i
                Stop-Daemon
            } else {
                if ($cond -eq 'on') { Start-Daemon }
                Invoke-Capture $cond $i
                if ($cond -eq 'on') { Stop-Daemon }
            }
        }
    }
} finally {
    Stop-Load
    if (Get-VfDaemon) { Start-ScheduledTask -TaskName 'VegaFlow-Stop'; Start-Sleep -Seconds 15 }
    if ($configMode -and (Test-Path -LiteralPath $cfgOrig)) {
        Copy-Item -LiteralPath $cfgOrig -Destination $cfg -Force
        Remove-Item -LiteralPath $cfgOrig -Force
    }
    if ($procName -eq 'drawstress') { Get-Process $procName -ErrorAction SilentlyContinue | Stop-Process -Force }
    if ($KeepAlive -eq '1' -and ('VF.Power' -as [type])) { [void][VF.Power]::SetThreadExecutionState([uint32]2147483648) }
    Write-Run 'fin'
}

Get-ChildItem (Join-Path (Split-Path $PSScriptRoot) 'bench\results') -Filter "$LabelPrefix-*-$Api-*.json" |
    Sort-Object LastWriteTime | ForEach-Object {
        $r = Get-Content $_.FullName -Raw | ConvertFrom-Json
        '{0},{1},{2},{3},{4},{5},{6}' -f $r.label, $r.frames, $r.avg_fps, $r.fps_1pct_low, $r.fps_0_1pct_low, $r.frametime_stddev_ms, $r.present_mode
    }
$sensRows
