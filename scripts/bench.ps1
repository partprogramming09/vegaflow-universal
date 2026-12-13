<#
.SYNOPSIS
    Measures average FPS, 1% Low and 0.1% Low of a process with PresentMon and saves the result as JSON.
.DESCRIPTION
    Independent of the daemon: it uses PresentMon directly, so it can compare
    "daemon/tweak off" against "on" without the measurement depending on the code being measured.
    1% Low and 0.1% Low use the same definition as FrameTelemetryMonitor: average frametime
    of the slowest 1% (0.1%) of frames, converted to FPS.
.PARAMETER Process
    Name of the executable to measure (e.g. game.exe).
.PARAMETER Label
    Name of the measured condition (e.g. baseline, timer-on, mpo-off).
.PARAMETER Seconds
    Capture duration. Defaults to 60.
.PARAMETER WarmupSeconds
    Initial seconds that are discarded. Defaults to 5.
.PARAMETER PresentMon
    Path to PresentMon.exe (2.x). By default it looks for the PRESENTMON_EXE variable and then the PATH.
.PARAMETER FromCsv
    Analyzes an already-captured PresentMon CSV instead of running PresentMon.
.PARAMETER StartDelaySeconds
    Wait before capturing, to leave time to bring the game to the foreground.
.PARAMETER Compare
    Two JSON result files: prints the difference between the second and the first.
.EXAMPLE
    .\scripts\bench.ps1 -Process game.exe -Label baseline
.EXAMPLE
    .\scripts\bench.ps1 -Compare bench\results\baseline-*.json,bench\results\timer-on-*.json
#>
[CmdletBinding(DefaultParameterSetName = 'Run')]
param(
    [Parameter(ParameterSetName = 'Run', Mandatory)][string]$Process,
    [Parameter(ParameterSetName = 'Run', Mandatory)][string]$Label,
    [Parameter(ParameterSetName = 'Run')][int]$Seconds = 60,
    [Parameter(ParameterSetName = 'Run')][int]$WarmupSeconds = 5,
    [Parameter(ParameterSetName = 'Run')][string]$PresentMon = $env:PRESENTMON_EXE,
    [Parameter(ParameterSetName = 'Run')][string]$FromCsv,
    [Parameter(ParameterSetName = 'Run')][int]$StartDelaySeconds = 0,
    [Parameter(ParameterSetName = 'Compare', Mandatory)][string[]]$Compare
)

$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$ResultsDir = Join-Path $ProjectRoot 'bench\results'

function Get-Lows([double[]]$sorted, [double]$fraction) {
    $n = $sorted.Count
    $idx = [Math]::Min([int][Math]::Floor($fraction * $n), $n - 1)
    $slowest = $sorted[$idx..($n - 1)]
    $mean = ($slowest | Measure-Object -Average).Average
    if ($mean -gt 0) { 1000.0 / $mean } else { 0.0 }
}

function Get-BusyMedianMs([object[]]$rows, [string]$column) {
    # Median of a PresentMon 2.x busy column (MsGPUBusy/MsCPUBusy); 'NA' frames are skipped and
    # fewer than 100 valid frames keeps the field null.
    $v = [double[]]@($rows | Where-Object { $null -ne $_.$column -and $_.$column -ne 'NA' -and $_.$column -ne '' } |
            ForEach-Object { [double]$_.$column })
    if ($v.Count -ge 100) { return [Math]::Round(($v | Sort-Object)[[int][Math]::Floor($v.Count / 2)], 3) }
    return $null
}

if ($PSCmdlet.ParameterSetName -eq 'Compare') {
    if ($Compare.Count -ne 2) { throw 'Compare necesita exactamente dos archivos JSON.' }
    $a = Get-Content (Resolve-Path $Compare[0]) -Raw | ConvertFrom-Json
    $b = Get-Content (Resolve-Path $Compare[1]) -Raw | ConvertFrom-Json
    foreach ($m in 'avg_fps', 'fps_1pct_low', 'fps_0_1pct_low', 'frametime_stddev_ms') {
        $delta = $b.$m - $a.$m
        $pct = if ($a.$m -ne 0) { 100.0 * $delta / $a.$m } else { 0 }
        '{0,-22} {1,10:N2} -> {2,10:N2}   {3,+8:N2} ({4,+6:N1}%)' -f $m, $a.$m, $b.$m, $delta, $pct
    }
    "frames: $($a.frames) -> $($b.frames)   present_mode: $($a.present_mode) -> $($b.present_mode)   clean: $($a.clean) -> $($b.clean)"
    return
}

New-Item -ItemType Directory -Force -Path $ResultsDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$captureStart = $null

if ($FromCsv) {
    $csv = (Resolve-Path $FromCsv).Path
} else {
    if (-not $PresentMon) {
        $cmd = Get-Command 'PresentMon*.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cmd) { $PresentMon = $cmd.Source }
    }
    if (-not $PresentMon -or -not (Test-Path $PresentMon)) {
        throw 'PresentMon.exe no encontrado. Pasa -PresentMon <ruta> o define PRESENTMON_EXE.'
    }

    $csv = Join-Path ([IO.Path]::GetTempPath()) "vegaflow-bench-$stamp.csv"
    if ($StartDelaySeconds -gt 0) { Start-Sleep -Seconds $StartDelaySeconds }
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $captureStart = Get-Date
    & $PresentMon --process_name $Process --output_file $csv --timed $Seconds --terminate_after_timed --no_console_stats --session_name vegaflow-bench --stop_existing_session 2>&1 | Out-Null
    $ErrorActionPreference = $prevEap
    if ($LASTEXITCODE -ne 0) { throw "PresentMon termino con codigo $LASTEXITCODE." }
    if (-not (Test-Path $csv)) { throw "PresentMon no genero datos. El proceso '$Process' debe estar en ejecucion y, si es de sistema, la consola debe ser administrador." }
}

$rows = Import-Csv $csv | Where-Object {
    $t = if ($null -ne $_.TimeInMs) { [double]$_.TimeInMs / 1000.0 } else { [double]$_.TimeInSeconds }
    $t -ge $WarmupSeconds -and $_.MsBetweenPresents -ne 'NA'
}
if ($rows.Count -lt 100) { throw "Solo $($rows.Count) cuadros tras el calentamiento: medicion invalida." }

$frametimes = [double[]]($rows | ForEach-Object { [double]$_.MsBetweenPresents } | Where-Object { $_ -gt 0 })
$sorted = $frametimes | Sort-Object
$mean = ($frametimes | Measure-Object -Average).Average
$variance = ($frametimes | ForEach-Object { ($_ - $mean) * ($_ - $mean) } | Measure-Object -Average).Average
$modes = $rows | Group-Object PresentMode | Sort-Object Count -Descending

# Stutters: frames that take more than 2 times the median, per minute of capture.
$medianFt = $sorted[[int][Math]::Floor($sorted.Count / 2)]
$hitches = @($frametimes | Where-Object { $_ -gt 2 * $medianFt }).Count
$minutes = ($frametimes | Measure-Object -Sum).Sum / 60000.0

# Time between on-screen image changes (MsBetweenDisplayChange); 0 is a frame that was not displayed.
$display = [double[]]@($rows | Where-Object { $_.MsBetweenDisplayChange -and $_.MsBetweenDisplayChange -ne 'NA' } |
        ForEach-Object { [double]$_.MsBetweenDisplayChange } | Where-Object { $_ -gt 0 })
$displayStd = $null; $displayLate = $null
if ($display.Count -ge 100) {
    $dMean = ($display | Measure-Object -Average).Average
    $displayStd = [Math]::Round([Math]::Sqrt((($display | ForEach-Object { ($_ - $dMean) * ($_ - $dMean) } | Measure-Object -Average).Average)), 3)
    $dMedian = ($display | Sort-Object)[[int][Math]::Floor($display.Count / 2)]
    $displayLate = [Math]::Round(100.0 * @($display | Where-Object { $_ -gt 1.5 * $dMedian }).Count / $display.Count, 3)
}

$gpuBusyMs = Get-BusyMedianMs $rows 'MsGPUBusy'
$cpuBusyMs = Get-BusyMedianMs $rows 'MsCPUBusy'

# Failure events during the capture: 4101 (graphics driver reset), 1000 and 1001 (application crash or error report), 141 and 117 (LiveKernelEvent).
$errors = $null
if ($captureStart) {
    $errors = @(Get-WinEvent -FilterHashtable @{ LogName = 'System', 'Application'; Id = 1000, 1001, 4101, 141, 117; StartTime = $captureStart } -ErrorAction SilentlyContinue |
            ForEach-Object { if ($_.Id -eq 1000) { '1000:' + $_.Properties[0].Value } else { '{0}:{1}' -f $_.Id, $_.ProviderName } })
}

$result = [ordered]@{
    label               = $Label
    process             = $Process
    timestamp           = (Get-Date).ToString('o')
    seconds             = $Seconds
    warmup_seconds      = $WarmupSeconds
    frames              = $frametimes.Count
    avg_fps             = [Math]::Round(1000.0 / $mean, 2)
    fps_1pct_low        = [Math]::Round((Get-Lows $sorted 0.99), 2)
    fps_0_1pct_low      = [Math]::Round((Get-Lows $sorted 0.999), 2)
    frametime_stddev_ms = [Math]::Round([Math]::Sqrt($variance), 3)
    present_mode        = $modes[0].Name
    present_mode_share  = [Math]::Round($modes[0].Count / $rows.Count, 3)
    clean               = (($modes[0].Count / $rows.Count) -ge 0.99)
    hitches_2x_median   = $hitches
    hitches_per_min     = [Math]::Round($hitches / $minutes, 2)
    display_frames      = $display.Count
    display_stddev_ms   = $displayStd
    display_late_pct    = $displayLate
    gpu_busy_ms_median  = $gpuBusyMs
    cpu_busy_ms_median  = $cpuBusyMs
    errors              = $errors
    windows_build       = [Environment]::OSVersion.Version.ToString()
}

$out = Join-Path $ResultsDir "$Label-$stamp.json"
# PS 5.1 writes a UTF-8 BOM with -Encoding UTF8, which breaks Python/JSON tools on the Mac.
[IO.File]::WriteAllText($out, ($result | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))
if (-not $FromCsv) { Move-Item $csv (Join-Path $ResultsDir "$Label-$stamp.csv") -Force -ErrorAction SilentlyContinue }

$result | ConvertTo-Json
"Guardado en $out"
