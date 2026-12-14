<#
.SYNOPSIS
    Opens Octopath Traveler II, loads the autosave and measures it with no one at the laptop, one block per game launch.
.DESCRIPTION
    For each condition in -Conditions (one launch each): closes the game, writes that condition's Engine.ini, opens the game
    through Steam (steam://rungameid via explorer, so it runs as the desktop user and not elevated), waits for the title,
    loads the autosave with Enter (waits of 4, 4, 4 and 50 s, the sequence that worked 4 of 4 times on 2026-11-20), checks
    that the scene loaded and measures with bench.ps1: an optional warm-up capture and -Captures captures of -Seconds.
    Before any key: screen not locked (no LogonUI) and the game window in the foreground. Scene loaded = dda screenshot not
    black, game in the foreground and a 15 s PresentMon check between 15 and 55 FPS (title and menus run at the 60 cap).
    Anything else: saves the screenshot (<tag>-fail.png), closes the game, puts Engine.ini back and fails. It never improvises.
    Conditions (groups of the Unreal preset in src/optimize/steam/engine_presets.cpp, with this laptop's values):
      factory   no [SystemSettings] block (the Engine.ini the job found)
      streaming r.ShaderPipelineCache.Enabled, the 7 r.Streaming.* and r.OneFrameThreadLag (lines 144 and 164-171)
      visual    the 18 quality cuts, r.SceneColorFringeQuality .. r.MaxAnisotropy (lines 172-189)
      vshadow / vlight / vpost  the visual cuts split: the 6 r.Shadow.* lines; translucency volume, volumetric fog, SSR and the 2 AO
                lines (5); the other 7 (fringe, grain, motion blur, depth of field, bloom, anti-aliasing, anisotropy)
      async     r.RDG.AsyncCompute and D3D12.AsyncCompute (lines 190-191)
      full      all 29 lines, as the GUI wrote them on 2026-11-15 (the batch that passed the regression gate)
      fullcap   full + t.MaxFPS=39 (90 % of the 42.9 FPS full average, 2026-12-04): does a cap below the average steady the frames?
      keep      leaves Engine.ini as it is
      fullres85 / fullres75  full + r.ScreenPercentage=85/75 + r.TemporalAA.Upsampling=1, with AntiAliasing=2 (TAA) instead of 1
      fullres85fxaa          full + r.ScreenPercentage=85, FXAA kept, no temporal upsampling
      daemon0 / daemon85fxaa  the daemon on (auto_engine_presets, internal resolution 0 or 85 with FXAA): a priming launch
        lets it write its [VegaFlowUMA] block into Engine.ini, the job checks the block, kills the game and measures the
        next launch, because the game only reads Engine.ini when it starts. The config the job found is saved to
        C:\ProgramData\VegaFlow\octo\config.orig.json and octo_close.ps1 stops the daemon and puts it back; daemon* does
        not mix with the other conditions, and -Leave 1 keeps the daemon on with that config on purpose.
      daemonall85 / daemonall75  the same as daemon85fxaa plus the 'all' arm of F4 (auto_priority_separation,
        auto_game_dvr_off and auto_vram_reporting on), internal resolution 85 or 75.
    -Load chrome starts the shared background Chrome load (bg_load.ps1) around every measured capture, warm-ups included.
    The fullres* and daemon85fxaa scene checks accept up to 59.5 FPS (above that the 60 cap hides any gain, so the block stops).
    -Watch N (daemon* only, diagnostic): after the daemon starts, launches the game and logs Engine.ini once a second for
    N seconds (game running, marker, first line, size, write time, hash), kills and relaunches it and logs N more seconds,
    then closes and restores without measuring.
    -WarmLaunch 1 adds a first launch of the first condition that only takes a wl-... capture (not counted): the cold
    first launch raised the noise from 0.2 % to 1.7 % on 2026-12-04.
    The Engine.ini the job found is saved to C:\ProgramData\VegaFlow\octo\Engine.orig.ini and put back by octo_close.ps1
    at the end, or by the octo-close job when -Leave 1 keeps the game open for another job (ab).
    Labels: <Prefix>-<cond>-bNN[cK] counted captures; wu-<Prefix>-... warm-up and chk-<Prefix>-... load check (not counted).
    Screenshots: C:\ProgramData\VegaFlow\screens\<Prefix>-bNN-title.png, -loaded.png and -fail.png.
    A cancel or timeout kills this script before its finally block: Engine.ini keeps the last variant and the game stays
    open. Run the octo-close job to put both back.
#>
param(
    [Parameter(Mandatory)][ValidatePattern('^(factory|streaming|visual|vshadow|vlight|vpost|async|full|fullcap|keep|fullres85|fullres75|fullres85fxaa|daemon0|daemon85fxaa|daemonall85|daemonall75)(,(factory|streaming|visual|vshadow|vlight|vpost|async|full|fullcap|keep|fullres85|fullres75|fullres85fxaa|daemon0|daemon85fxaa|daemonall85|daemonall75)){0,19}$')][string]$Conditions,
    [Parameter(Mandatory)][ValidatePattern('^[a-z0-9]{1,20}$')][string]$Prefix,
    [ValidateSet('none', 'chrome')][string]$Load = 'none',
    [ValidateRange(0, 5)][int]$Captures = 1,
    [ValidateRange(10, 300)][int]$Seconds = 120,
    [ValidateSet('0', '1')][string]$Warmup = '1',
    [ValidateSet('0', '1')][string]$Leave = '0',
    [ValidateSet('0', '1')][string]$WarmLaunch = '0',
    [ValidateRange(0, 300)][int]$Watch = 0
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'bg_load.ps1')
# The daemon rewrites Engine.ini and config.json on its own: mixing it with the preset conditions would measure two things.
$conds = @($Conditions -split ',')
$daemonConds = @($conds | Where-Object { $_ -like 'daemon*' })
if ($daemonConds.Count -and $daemonConds.Count -ne $conds.Count) { throw "Las condiciones daemon* no se mezclan con otras: $Conditions." }
$hasDaemon = $daemonConds.Count -gt 0
$exe = 'Octopath_Traveler2-Win64-Shipping'
$ini = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Octopath_Traveler2\Saved\Config\WindowsNoEditor\Engine.ini'
$snap = 'C:\ProgramData\VegaFlow\octo\Engine.orig.ini'
$cfg = 'C:\ProgramData\VegaFlow\config\config.json'
$cfgOrig = 'C:\ProgramData\VegaFlow\octo\config.orig.json'
$bench = Join-Path $PSScriptRoot 'bench.ps1'
$results = Join-Path (Split-Path $PSScriptRoot) 'bench\results'
$dll = 'C:\Program Files (x86)\Steam\steamapps\common\Octopath_Traveler2\Octopath_Traveler2\Binaries\Win64\d3d11.dll'

$groups = [ordered]@{
    streaming = @('r.ShaderPipelineCache.Enabled=1', 'r.Streaming.PoolSize=4096', 'r.Streaming.LimitPoolSizeToVRAM=0', 'r.Streaming.FullyLoadUsedTextures=1',
        'r.Streaming.FramesForFullUpdate=1', 'r.Streaming.MaxNumTexturesToStreamPerFrame=120', 'r.Streaming.AmortizeCPUToGPUCopy=0', 'r.Streaming.Boost=1.5',
        'r.OneFrameThreadLag=1')
    visual    = @('r.SceneColorFringeQuality=0', 'r.Tonemapper.GrainQuantization=0', 'r.MotionBlurQuality=0', 'r.DepthOfFieldQuality=0', 'r.BloomQuality=1',
        'r.Shadow.FilterMethod=0', 'r.Shadow.MaxResolution=1024', 'r.Shadow.MaxCSMResolution=1024', 'r.Shadow.CSM.MaxCascades=2', 'r.Shadow.RadiusThreshold=0.05',
        'r.Shadow.DistanceScale=0.6', 'r.TranslucencyLightingVolumeDim=24', 'r.VolumetricFog=0', 'r.SSR.Quality=0', 'r.AmbientOcclusionLevels=0', 'r.AOQuality=0',
        'r.DefaultFeature.AntiAliasing=1', 'r.MaxAnisotropy=4')
    async     = @('r.RDG.AsyncCompute=0', 'D3D12.AsyncCompute=0')
}
$allLines = @($groups.Values | ForEach-Object { $_ })
# The 18 visual cuts split in three tiers (shadows, lighting, post): each tier alone against factory says which cut pays.
$tiers = [ordered]@{
    vshadow = @($groups.visual | Where-Object { $_ -like 'r.Shadow.*' })
    vlight  = @($groups.visual | Where-Object { $_ -match '^r\.(TranslucencyLightingVolumeDim|VolumetricFog|SSR\.Quality|AmbientOcclusionLevels|AOQuality)=' })
}
$tiers.vpost = @($groups.visual | Where-Object { $tiers.vshadow -notcontains $_ -and $tiers.vlight -notcontains $_ })
if (($tiers.vshadow.Count + $tiers.vlight.Count + $tiers.vpost.Count) -ne 18 -or $tiers.vshadow.Count -ne 6 -or $tiers.vlight.Count -ne 5) { throw 'Los grupos visuales deben ser 6 + 5 + 7.' }
if ($allLines.Count -ne 29) { throw "El preset debe tener 29 lineas y tiene $($allLines.Count)." }
# Internal resolution (I1 step 0): full with fewer pixels; TAAU rebuilds the image with temporal AA (AntiAliasing=2).
function Get-ResLines($pct, $taau) {
    $base = if ($taau) { $allLines | ForEach-Object { if ($_ -eq 'r.DefaultFeature.AntiAliasing=1') { 'r.DefaultFeature.AntiAliasing=2' } else { $_ } } } else { $allLines }
    @($base) + "r.ScreenPercentage=$pct" + $(if ($taau) { @('r.TemporalAA.Upsampling=1') } else { @() })
}

Add-Type -Namespace VF -Name Octo -MemberDefinition @'
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
'@

$script:tag = "$Prefix-b00"
$script:presetLines = $allLines
function Get-FgPid { $p = [uint32]0; [void][VF.Octo]::GetWindowThreadProcessId([VF.Octo]::GetForegroundWindow(), [ref]$p); [int]$p }
# The daemon and the GUI are both vegaflow_daemon.exe: tell them apart by the command line (the task runs `--daemon`).
function Get-VfDaemon { Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' } | Select-Object -First 1 }

# The daemon writes this marker first; the block ends with '; [VegaFlowUMA_End]'.
function Test-UmaStart { @(Get-Content -LiteralPath $ini -ErrorAction SilentlyContinue | ForEach-Object { $_.Trim() }) -contains '; [VegaFlowUMA_Start]' }
# Returns the non-empty lines of the block the daemon writes into Engine.ini, or nothing when the block is not there.
function Get-UmaLines {
    $l = @(Get-Content -LiteralPath $ini -ErrorAction SilentlyContinue | ForEach-Object { $_.Trim() })
    $s = [array]::IndexOf($l, '; [VegaFlowUMA_Start]')
    $e = [array]::IndexOf($l, '; [VegaFlowUMA_End]')
    if ($s -lt 0 -or $e -le $s + 1) { return }
    @($l[($s + 1)..($e - 1)] | Where-Object { $_ })
}

# Writes config.json from the job's copy with this block's preset (the daemon reads config.json only when it starts).
function Set-DaemonConfig($cond) {
    $c = Get-Content -LiteralPath $cfgOrig -Raw | ConvertFrom-Json
    $all = $cond -like 'daemonall*'
    $pct = switch ($cond) { 'daemon0' { 0 } 'daemonall75' { 75 } default { 85 } }
    if ($all) {
        $c | Add-Member -NotePropertyName 'auto_priority_separation' -NotePropertyValue $true -Force
        $c | Add-Member -NotePropertyName 'auto_game_dvr_off' -NotePropertyValue $true -Force
        $c | Add-Member -NotePropertyName 'auto_vram_reporting' -NotePropertyValue $true -Force
    }
    $c | Add-Member -NotePropertyName 'auto_engine_presets' -NotePropertyValue $true -Force
    $c | Add-Member -NotePropertyName 'unreal_internal_resolution' -NotePropertyValue $pct -Force
    $c | Add-Member -NotePropertyName 'unreal_resolution_upscaler' -NotePropertyValue 'fxaa' -Force
    [IO.File]::WriteAllText($cfg, ($c | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
    $c
}

# Saves a dda screenshot and returns its summary line; ok means Desktop Duplication saw a non-black screen.
function Save-Screen($name) {
    $o = @(& (Join-Path $PSScriptRoot 'screenshot.ps1') -Name $name 2>&1 | ForEach-Object { "$_" })
    $m = $o | Where-Object { $_ -like 'method=*' } | Select-Object -First 1
    $br = $o | Where-Object { $_ -like 'brightness=*' } | Select-Object -First 1
    $bk = $o | Where-Object { $_ -like 'black=*' } | Select-Object -First 1
    [pscustomobject]@{ ok = ($m -eq 'method=dda' -and $bk -eq 'black=False'); text = "screen=$name.png $m $br $bk" }
}

# Unexpected state: keep the evidence and stop the whole job (the finally block closes the game and restores Engine.ini).
function Stop-Block($why) {
    # A failed capture must not hide why the job stopped.
    $s = try { Save-Screen "$script:tag-fail" } catch { [pscustomobject]@{ text = "screen=sin captura ($($_.Exception.Message))" } }
    throw "$why ($($s.text))"
}

function Test-Locked { [bool](Get-Process LogonUI -ErrorAction SilentlyContinue) }

function Close-Game {
    Get-Process $exe -ErrorAction SilentlyContinue | Stop-Process -Force
    $deadline = (Get-Date).AddSeconds(20)
    while ((Get-Process $exe -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
    if (Get-Process $exe -ErrorAction SilentlyContinue) { throw 'El juego sigue abierto tras Stop-Process.' }
}

# Writes the condition's Engine.ini from the saved original; returns how many preset lines it carries.
function Set-EngineIni($cond) {
    if ($cond -eq 'keep') { return -1 }
    $lines = switch ($cond) {
        'factory' { @() } 'full' { $allLines } 'fullres85' { Get-ResLines 85 $true } 'fullres75' { Get-ResLines 75 $true }
        'fullres85fxaa' { Get-ResLines 85 $false } { $_ -in 'vshadow', 'vlight', 'vpost' } { $tiers[$cond] } 'fullcap' { @($allLines) + 't.MaxFPS=39' } default { $groups[$cond] }
    }
    $script:presetLines = @($lines)
    $text = $script:orig
    if ($lines.Count) { $text = $script:orig.TrimEnd("`r", "`n") + "`r`n`r`n[SystemSettings]`r`n" + ($lines -join "`r`n") + "`r`n" }
    [IO.File]::WriteAllText($ini, $text, (New-Object Text.UTF8Encoding $false))
    $lines.Count
}

# Counts the preset lines present in Engine.ini (to see whether the game kept them when it rewrote the file at start).
function Get-IniPresetCount { @(Get-Content -LiteralPath $ini | Where-Object { $script:presetLines -contains $_.Trim() }).Count }

function Start-Game {
    Start-Process explorer.exe 'steam://rungameid/1971650' | Out-Null
    # Steam can run the game's install script before every launch: 120 s fell short on 2026-12-11.
    $deadline = (Get-Date).AddSeconds(300)
    do {
        Start-Sleep -Seconds 2
        $g = Get-Process $exe -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    } until ($g -or (Get-Date) -gt $deadline)
    if (-not $g) { Stop-Block 'el juego no abrio su ventana en 300 s (Steam pide iniciar sesion, actualiza o muestra un aviso)' }
    $ppid = (Get-CimInstance Win32_Process -Filter "ProcessId=$($g.Id)").ParentProcessId
    $parent = (Get-Process -Id $ppid -ErrorAction SilentlyContinue).ProcessName
    if ($parent -ne 'steam') { Stop-Block "el juego no lo lanzo Steam (padre: '$parent')" }
    $g
}

function Send-Enter($game) {
    if (Test-Locked) { Stop-Block 'pantalla bloqueada (LogonUI)' }
    if ((Get-FgPid) -ne $game.Id) { $null = (New-Object -ComObject WScript.Shell).AppActivate($game.Id); Start-Sleep -Milliseconds 500 }
    if ((Get-FgPid) -ne $game.Id) { Stop-Block "la ventana en primer plano no es el juego (pid $(Get-FgPid))" }
    [VF.Octo]::keybd_event(0x0D, 0x1C, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 80
    [VF.Octo]::keybd_event(0x0D, 0x1C, 2, [UIntPtr]::Zero)
}

# Runs bench.ps1 and returns its JSON result.
function Measure-Bench($label, $secs) {
    & $bench -Process "$exe.exe" -Label $label -Seconds $secs -WarmupSeconds 5 | Out-Null
    $f = Get-ChildItem $results -Filter "$label-2*.json" | Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $f) { throw "bench.ps1 no dejo resultado para $label." }
    Get-Content $f.FullName -Raw | ConvertFrom-Json
}

# A measured capture with the background load around it. The scene check stays without load: the base with Chrome runs
# close to the 15 FPS floor and a false failure would stop the whole job.
function Measure-WithLoad($label, $secs) {
    Start-Load -Load $Load
    try { Measure-Bench $label $secs } finally { Stop-Load }
}

# Every non-daemon condition measures against a machine without VegaFlow; daemon* stops it itself in its block.
if (-not $hasDaemon -and (Get-VfDaemon)) { throw 'El daemon esta corriendo: este job mide con el daemon apagado (paralo con daemon-stop).' }
if (Test-Locked) { throw 'Pantalla bloqueada (LogonUI): inicia sesion en el laptop.' }
"inicio condiciones=$Conditions prefijo=$Prefix capturas=$Captures segundos=$Seconds warmup=$Warmup scskiller=$([bool](Get-Process SCSKiller -ErrorAction SilentlyContinue)) d3d11_dll=$(Test-Path -LiteralPath $dll)"

$ok = $false
$watchDone = $false
if ($Watch -gt 0 -and -not $hasDaemon) { throw '-Watch solo vale con condiciones daemon*.' }
$counted = [System.Collections.Generic.List[string]]::new()
try {
    if (-not (Test-Path -LiteralPath $snap)) {
        Close-Game
        New-Item -ItemType Directory -Force -Path (Split-Path $snap) | Out-Null
        Copy-Item -LiteralPath $ini -Destination $snap
    }
    $script:orig = [IO.File]::ReadAllText($snap)
    if ($script:orig -match '(?m)^\[SystemSettings\]') { throw 'El Engine.ini guardado ya tiene [SystemSettings]: no se sabe cual es el de fabrica.' }
    "engine_ini_original sha256=$((Get-FileHash -LiteralPath $snap).Hash)"
    if ($hasDaemon) {
        if (-not (Test-Path -LiteralPath $cfgOrig)) {
            if (-not (Test-Path -LiteralPath $cfg)) { throw 'No hay config.json del daemon: no se mide sin config.' }
            New-Item -ItemType Directory -Force -Path (Split-Path $cfgOrig) | Out-Null
            Copy-Item -LiteralPath $cfg -Destination $cfgOrig
        }
        "config_original sha256=$((Get-FileHash -LiteralPath $cfgOrig).Hash)"
        try { $null = Get-Content -LiteralPath $cfgOrig -Raw | ConvertFrom-Json } catch { throw "La copia config.orig.json no es JSON valido: $($_.Exception.Message)" }
    }

    $i = 0
    $plan = @($conds)
    if ($WarmLaunch -eq '1') { $plan = @("wl:$($plan[0])") + $plan }
    foreach ($entry in $plan) {
        $warmOnly = $entry.StartsWith('wl:')
        $cond = $entry -replace '^wl:', ''
        $i++
        $script:tag = '{0}-b{1:D2}' -f $Prefix, $i
        if ($cond -like 'daemon*') {
            Close-Game
            if (Get-VfDaemon) { & (Join-Path $PSScriptRoot 'daemon_stop.ps1') }
            $null = Set-EngineIni 'factory'
            $bak = $ini + '.vegaflow.bak'
            if (Test-Path -LiteralPath $bak) {
                if ((Get-FileHash -LiteralPath $bak).Hash -eq (Get-FileHash -LiteralPath $snap).Hash) { Remove-Item -LiteralPath $bak -Force }
                else { Stop-Block 'el .vegaflow.bak no es el Engine.ini original' }
            }
            $c = Set-DaemonConfig $cond
            $allNote = if ($cond -like 'daemonall*') { 'auto_priority_separation=true auto_game_dvr_off=true auto_vram_reporting=true ' } else { '' }
            "daemon_config cond=$cond $($allNote)auto_engine_presets=$($c.auto_engine_presets) unreal_internal_resolution=$($c.unreal_internal_resolution) unreal_resolution_upscaler=$($c.unreal_resolution_upscaler)"
            & (Join-Path $PSScriptRoot 'daemon_start.ps1')
            if ($Watch -gt 0) {
                foreach ($phase in 'cebado', 'relanzado') {
                    if ($phase -eq 'relanzado') { Close-Game; "vigia cierre marcador=$(Test-UmaStart)"; Start-Sleep -Seconds 10 }
                    Start-Process explorer.exe 'steam://rungameid/1971650' | Out-Null
                    $t0 = Get-Date
                    for ($sec = 0; $sec -lt $Watch; $sec++) {
                        $f = Get-Item -LiteralPath $ini -ErrorAction SilentlyContinue
                        $first = (Get-Content -LiteralPath $ini -TotalCount 1 -ErrorAction SilentlyContinue)
                        $h = if ($f) { (Get-FileHash -LiteralPath $ini).Hash.Substring(0, 8) } else { '-' }
                        'vigia {0} t={1,3} juego={2} marcador={3} lineas_uma={4} tam={5} escrito={6:HH:mm:ss.fff} hash={7} bak={8} primera="{9}"' -f `
                            $phase, [int]((Get-Date) - $t0).TotalSeconds, [bool](Get-Process $exe -ErrorAction SilentlyContinue), (Test-UmaStart), @(Get-UmaLines).Count,
                            $f.Length, $f.LastWriteTime, $h, (Test-Path -LiteralPath $bak), $first
                        Start-Sleep -Seconds 1
                    }
                    # Keep the file as it ended the phase, to see whether the game duplicated the block's lines.
                    Copy-Item -LiteralPath $ini -Destination (Join-Path $results "$Prefix-$phase-Engine.ini") -Force
                    "vigia {0} fin marcadores={1} screenpercentage={2} secciones_systemsettings={3}" -f $phase,
                        @(Select-String -LiteralPath $ini -SimpleMatch '; [VegaFlowUMA_Start]').Count,
                        @(Select-String -LiteralPath $ini -Pattern '^r\.ScreenPercentage=').Count,
                        @(Select-String -LiteralPath $ini -SimpleMatch '[SystemSettings]').Count
                }
                $watchDone = $true
                break
            }
            $game = Start-Game
            $deadline = (Get-Date).AddSeconds(60)
            while (-not @(Get-UmaLines).Count -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
            if (-not (Test-UmaStart)) { Stop-Block 'el daemon no escribio el bloque [VegaFlowUMA] en 60 s' }
            $uma = @(Get-UmaLines)
            if (-not $uma.Count) { Stop-Block 'el bloque [VegaFlowUMA] del daemon esta incompleto o vacio' }
            $wantPct = switch ($cond) { 'daemon0' { 0 } 'daemonall75' { 75 } default { 85 } }
            if ($wantPct -gt 0) {
                if ($uma -notcontains "r.ScreenPercentage=$wantPct") { Stop-Block "el bloque del daemon no trae r.ScreenPercentage=${wantPct}: $($uma -join '; ')" }
                if (@($uma | Where-Object { $_ -match '^r\.TemporalAA\.Upsampling' }).Count) { Stop-Block 'el bloque del daemon trae r.TemporalAA.Upsampling y se pidio FXAA' }
            } elseif (@($uma | Where-Object { $_ -match '^r\.ScreenPercentage' }).Count) { Stop-Block "el bloque del daemon trae r.ScreenPercentage con la resolucion interna en 0: $($uma -join '; ')" }
            $script:presetLines = @($uma)
            $written = $uma.Count
            "daemon_cebado cond=$cond lineas=$written | $($uma -join ' ')"
            Close-Game
            if (-not (Test-UmaStart)) { Stop-Block 'el marcador [VegaFlowUMA_Start] desaparecio de Engine.ini al cerrar el juego' }
            Start-Sleep -Seconds 10
            $game = Start-Game
        } else {
            if (Get-VfDaemon) { throw "El daemon esta corriendo: la condicion $cond mide con el daemon apagado." }
            Close-Game
            Start-Sleep -Seconds 10
            $written = Set-EngineIni $cond
            $game = Start-Game
        }
        Start-Sleep -Seconds 45
        $title = Save-Screen "$script:tag-title"
        if (-not $title.ok) { Stop-Block "titulo: la captura no es dda o sale negra" }
        foreach ($wait in 4, 4, 4, 50) { Send-Enter $game; Start-Sleep -Seconds $wait }
        $loaded = Save-Screen "$script:tag-loaded"
        if (-not $loaded.ok) { Stop-Block 'tras cargar: la captura no es dda o sale negra' }
        if ((Get-FgPid) -ne $game.Id) { Stop-Block "tras cargar: la ventana en primer plano no es el juego (pid $(Get-FgPid))" }
        $chk = Measure-Bench "chk-$script:tag-$cond" 20
        $maxFps = if ($cond -like 'fullres*' -or $cond -in 'daemon85fxaa', 'daemonall85', 'daemonall75') { 59.5 } else { 55 }
        if ($chk.avg_fps -lt 15 -or $chk.avg_fps -gt $maxFps) { Stop-Block "tras cargar: $($chk.avg_fps) FPS no es la escena o toca el tope de 60 (15-$maxFps; titulo y menus van a 60)" }
        "bloque=$i cond=$cond pid=$($game.Id) lineas_escritas=$written lineas_tras_arranque=$(Get-IniPresetCount) check_fps=$($chk.avg_fps) modo=$($chk.present_mode) | $($title.text) | $($loaded.text)"
        if ($warmOnly) { $null = Measure-WithLoad "wl-$script:tag-$cond" ($Seconds + 5); continue }
        if ($Warmup -eq '1') { $null = Measure-WithLoad "wu-$script:tag-$cond" ($Seconds + 5) }
        for ($k = 1; $k -le $Captures; $k++) {
            $label = if ($Captures -eq 1) { '{0}-{1}-b{2:D2}' -f $Prefix, $cond, $i } else { '{0}-{1}-b{2:D2}c{3}' -f $Prefix, $cond, $i, $k }
            $r = Measure-WithLoad $label ($Seconds + 5)
            $counted.Add(('{0},{1},{2},{3},{4},{5},{6}' -f $r.label, $r.frames, $r.avg_fps, $r.fps_1pct_low, $r.fps_0_1pct_low, $r.frametime_stddev_ms, $r.present_mode))
        }
    }
    if ($watchDone) { 'vigia terminada: sin medicion' }
    $ok = $true
} catch {
    "FALLO: $($_.Exception.Message)"
} finally {
    Stop-Load
    if (-not ($ok -and $Leave -eq '1')) { & (Join-Path $PSScriptRoot 'octo_close.ps1') }
}
$counted
if (-not $ok) { exit 1 }
'fin'
