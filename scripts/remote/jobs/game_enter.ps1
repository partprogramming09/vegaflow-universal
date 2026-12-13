<#
.SYNOPSIS
    Opens a game from closed, applies its config with a copy, gets into the world and waits for "ready", guided by a JSON recipe.
.DESCRIPTION
    The recipe is ..\games\<Game>.json (next to this script's folder, in the clone and in the deployed package):
      process, anticheat, launch {kind steam+id | exe+exe_glob under C:\Users\*\}, config [{kind hkcu, key, values}],
      steps [{wait_s} | {click:[x,y]} normalized over the client area | {key:vk}], ready {timeout_s, fps_band}.
    Order: read the recipe (a game with anticheat only accepts hkcu config: registry, never the game's files) -> put back a
    config left by an aborted run (game-<Game>-pending.reg or its .vegaflow.bak, closing the game first) -> close (Action=close
    also restores the config) -> enter: close, export the key, apply the values, launch, run the steps, wait for ready.
    Config stays applied after enter, success or failure; the pending copy becomes game-<Game>-<date>.reg and Action=close
    imports the OLDEST one not yet restored (it holds the true original even after several enters) and marks them .done.
    Ready = process alive + its window in the foreground + non-black dda screenshot + FPS inside fps_band (bench.ps1).
    Last line: "GAME_ENTER <Game> lista" or "GAME_ENTER <Game> fallo <reason>"; exit 0 only with lista.
    -DryRun 1 prints "dry: ..." for each action and closes, launches, writes the registry and sends input to nothing.
    Save-Screen, Test-Locked, Get-FgPid, the Steam launch and Measure-Bench are copied from octo.ps1 (that script keeps
    its own copies; they depend on its script-level state, and it cannot be retested without the laptop).
#>
param(
    [Parameter(Mandatory)][ValidatePattern('^[a-z0-9-]{1,30}$')][string]$Game,
    [Parameter(Mandatory)][ValidateSet('enter', 'close')][string]$Action,
    [ValidateSet('0', '1')][string]$DryRun = '0'
)

$ErrorActionPreference = 'Stop'
$dry = $DryRun -eq '1'
# The runner may run a copy of the scripts folder: look next to it, then in the admin-owned VegaFlow root (deploy copies there too).
$recipePath = @((Join-Path (Join-Path (Split-Path $PSScriptRoot) 'games') "$Game.json"), "C:\ProgramData\VegaFlow\games\$Game.json") |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
$backups = 'C:\ProgramData\VegaFlow\backups'
$pending = "$backups\game-$Game-pending.reg"
$bench = Join-Path $PSScriptRoot 'bench.ps1'
$results = Join-Path (Split-Path $PSScriptRoot) 'bench\results'
$taskName = "VegaFlow-GameEnter-$Game"

Add-Type -Namespace VF -Name GameEnter -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
[DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
'@
# Without it GetClientRect/SetCursorPos work in virtualized coordinates on a scaled display and the clicks land elsewhere.
try { [void][VF.GameEnter]::SetProcessDPIAware() } catch { }

function Get-FgPid { $p = [uint32]0; [void][VF.GameEnter]::GetWindowThreadProcessId([VF.GameEnter]::GetForegroundWindow(), [ref]$p); [int]$p }
function Test-Locked { [bool](Get-Process LogonUI -ErrorAction SilentlyContinue) }

# Saves a dda screenshot; ok means Desktop Duplication saw a non-black screen.
function Save-Screen($name) {
    $o = @(& (Join-Path $PSScriptRoot 'screenshot.ps1') -Name $name 2>&1 | ForEach-Object { "$_" })
    $m = $o | Where-Object { $_ -like 'method=*' } | Select-Object -First 1
    $bk = $o | Where-Object { $_ -like 'black=*' } | Select-Object -First 1
    [pscustomobject]@{ ok = ($m -eq 'method=dda' -and $bk -eq 'black=False'); text = "screen=$name.png $m $bk" }
}

function Measure-Bench($label, $secs) {
    & $bench -Process "$($script:recipe.process).exe" -Label $label -Seconds $secs -WarmupSeconds 5 | Out-Null
    $f = Get-ChildItem $results -Filter "$label-2*.json" | Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $f) { throw "bench.ps1 no dejo resultado para $label." }
    Get-Content $f.FullName -Raw | ConvertFrom-Json
}

# Runs reg.exe without letting its stderr become a terminating error; returns the exit code.
function Invoke-Reg([string[]]$RegArgs) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $null = & reg.exe @RegArgs 2>&1; $LASTEXITCODE } finally { $ErrorActionPreference = $old }
}

function Get-DesktopUser {
    $u = (Get-CimInstance Win32_ComputerSystem).UserName
    if (-not $u) { throw 'no hay usuario con sesion en el escritorio' }
    $u
}

function Get-DesktopSid { (New-Object Security.Principal.NTAccount((Get-DesktopUser))).Translate([Security.Principal.SecurityIdentifier]).Value }

function Get-GameProcess { Get-Process $script:recipe.process -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1 }

function Close-Game($dry_run) {
    if (-not (Get-Process $script:recipe.process -ErrorAction SilentlyContinue)) { return }
    if ($dry_run) { "dry: cerraria $($script:recipe.process)"; return }
    Get-Process $script:recipe.process -ErrorAction SilentlyContinue | Stop-Process -Force
    $deadline = (Get-Date).AddSeconds(20)
    while ((Get-Process $script:recipe.process -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
    if (Get-Process $script:recipe.process -ErrorAction SilentlyContinue) { throw 'el juego sigue abierto tras Stop-Process' }
}

function Restore-Reg($file, $dry_run) {
    if ($dry_run) { "dry: reg import $file"; return }
    if ((Invoke-Reg @('import', $file)) -ne 0) { throw "reg import fallo con $file" }
}

# A config left by an aborted run is the user's real one: put it back before anything else.
function Restore-Orphan($dry_run) {
    $orphan = @($pending, "$pending.vegaflow.bak") | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $orphan) { return }
    "aviso: config huerfana de $Game, la restauro desde $(Split-Path $orphan -Leaf)"
    Close-Game $dry_run
    Restore-Reg $orphan $dry_run
    if (-not $dry_run) { Remove-Item -LiteralPath $orphan -Force }
    else { "dry: borraria $orphan" }
}

function Get-HkcuConfig { @($script:recipe.config | Where-Object { $_.kind -eq 'hkcu' -and $_.values -and @($_.values.PSObject.Properties).Count }) }

# Exports every key to the pending file first, and only then writes the values: a failure never leaves a change without its copy.
function Set-GameConfig($dry_run) {
    $cfgs = @(Get-HkcuConfig)
    if (-not $cfgs.Count) { return }
    $sid = if ($dry_run) { '<SID>' } else { Get-DesktopSid }
    $parts = @()
    foreach ($c in $cfgs) {
        $path = "HKU\$sid\$($c.key)"
        if ($dry_run) { "dry: reg export $path -> $pending"; continue }
        New-Item -ItemType Directory -Force -Path $backups | Out-Null
        $part = "$backups\game-$Game-pending.$($parts.Count).part"
        if ((Invoke-Reg @('export', $path, $part, '/y')) -ne 0) { throw "la clave $($c.key) no existe: abre el juego una vez antes" }
        $parts += $part
    }
    if (-not $dry_run) {
        # Several exports share one file: keep the header once and drop each later header.
        $lines = foreach ($n in 0..($parts.Count - 1)) { $t = @(Get-Content -LiteralPath $parts[$n]); if ($n) { $t | Select-Object -Skip 1 } else { $t } }
        [IO.File]::WriteAllLines($pending, [string[]]@($lines), [Text.Encoding]::Unicode)
        $parts | ForEach-Object { Remove-Item -LiteralPath $_ -Force }
    }
    foreach ($c in $cfgs) {
        $path = "HKU\$sid\$($c.key)"
        foreach ($v in $c.values.PSObject.Properties) {
            if ($dry_run) { "dry: reg add $path /v $($v.Name) /t REG_DWORD /d $($v.Value)"; continue }
            if ((Invoke-Reg @('add', $path, '/v', $v.Name, '/t', 'REG_DWORD', '/d', "$([int]$v.Value)", '/f')) -ne 0) { throw "reg add fallo en $($v.Name)" }
        }
    }
}

# Success or failure, the applied config stays: the pending copy becomes the dated one that close restores.
function Save-Pending($dry_run) {
    if ($dry_run) { if (@(Get-HkcuConfig).Count) { "dry: renombraria $pending a game-$Game-<fecha>.reg" }; return }
    if (Test-Path -LiteralPath $pending) { Rename-Item -LiteralPath $pending -NewName ("game-$Game-{0:yyyyMMdd-HHmmss-fff}.reg" -f (Get-Date)) }
}

function Restore-Saved($dry_run) {
    if (-not @(Get-HkcuConfig).Count) { return }
    $saved = @(Get-ChildItem -LiteralPath $backups -Filter "game-$Game-2*.reg" -ErrorAction SilentlyContinue | Sort-Object Name)
    if (-not $saved.Count) { 'config: nada que restaurar'; return }
    Restore-Reg $saved[0].FullName $dry_run
    foreach ($f in $saved) { if ($dry_run) { "dry: marcaria $($f.Name) como .done" } else { Rename-Item -LiteralPath $f.FullName -NewName "$($f.Name).done" } }
}

function Find-Exe {
    $glob = $script:recipe.launch.exe_glob
    $f = Get-ChildItem -Path (Join-Path 'C:\Users\*' $glob) -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $f) { throw "no encuentro $glob bajo C:\Users\*" }
    $f.FullName
}

function Start-GameProcess($dry_run) {
    $l = $script:recipe.launch
    if ($l.kind -eq 'steam') {
        if ($dry_run) { "dry: explorer.exe steam://rungameid/$($l.id)"; return }
        Start-Process explorer.exe "steam://rungameid/$($l.id)" | Out-Null
        return
    }
    if ($dry_run) { "dry: tarea interactiva $taskName ejecuta $($l.exe_glob) como el usuario del escritorio, la inicia y la borra"; return }
    $exe = Find-Exe
    $user = Get-DesktopUser
    $act = New-ScheduledTaskAction -Execute $exe -WorkingDirectory (Split-Path $exe)
    $pr = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
    $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
    Register-ScheduledTask -TaskName $taskName -Action $act -Principal $pr -Settings $set -Force | Out-Null
    Start-ScheduledTask -TaskName $taskName
}

function Get-ClientBox($proc) {
    $r = New-Object VF.GameEnter+RECT
    $p = New-Object VF.GameEnter+POINT
    if (-not [VF.GameEnter]::GetClientRect($proc.MainWindowHandle, [ref]$r)) { throw 'GetClientRect fallo' }
    if (-not [VF.GameEnter]::ClientToScreen($proc.MainWindowHandle, [ref]$p)) { throw 'ClientToScreen fallo' }
    [pscustomobject]@{ x = $p.X; y = $p.Y; w = $r.Right - $r.Left; h = $r.Bottom - $r.Top }
}

# $proc defaults to the game; a click step may name another window, such as a launcher whose Play button starts the game.
function Wait-GameWindow($secs, $proc = $script:recipe.process) {
    $deadline = (Get-Date).AddSeconds($secs)
    do {
        $g = Get-Process $proc -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
        if ($g) { return $g }; Start-Sleep -Seconds 2
    } while ((Get-Date) -lt $deadline)
    throw "$proc no abrio su ventana en $secs s"
}

function Send-Click($nx, $ny, $proc = $script:recipe.process) {
    if (Test-Locked) { throw 'pantalla bloqueada (LogonUI)' }
    $g = Wait-GameWindow 60 $proc
    $b = Get-ClientBox $g
    "  ventana $proc caja=$($b.x),$($b.y),$($b.w)x$($b.h)"
    [void][VF.GameEnter]::SetCursorPos([int]($b.x + $nx * $b.w), [int]($b.y + $ny * $b.h))
    Start-Sleep -Milliseconds 100
    [VF.GameEnter]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 80
    [VF.GameEnter]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
}

# Measured 2026-12-13: without focus the key does not reach Endfield; a click on the client area gives it focus.
function Send-Key([int]$vk) {
    if (Test-Locked) { throw 'pantalla bloqueada (LogonUI)' }
    $g = Wait-GameWindow 60
    if ((Get-FgPid) -ne $g.Id) {
        Send-Click 0.5 0.5
        Start-Sleep -Milliseconds 500
    }
    if ((Get-FgPid) -ne $g.Id) { throw "la ventana en primer plano no es el juego (pid $(Get-FgPid))" }
    $scan = [byte][VF.GameEnter]::MapVirtualKey([uint32]$vk, 0)
    [VF.GameEnter]::keybd_event([byte]$vk, $scan, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 80
    [VF.GameEnter]::keybd_event([byte]$vk, $scan, 2, [UIntPtr]::Zero)
}

function Invoke-Steps($dry_run) {
    $n = 0
    foreach ($s in $script:recipe.steps) {
        $n++
        $names = @($s.PSObject.Properties.Name)
        if ($names -contains 'wait_s') { if ($dry_run) { "dry: paso $n espera $($s.wait_s) s" } else { "paso $n espera $($s.wait_s) s"; Start-Sleep -Seconds ([int]$s.wait_s) } }
        elseif ($names -contains 'click') {
            $w = if ($names -contains 'window') { [string]$s.window } else { $script:recipe.process }
            if ($dry_run) { "dry: paso $n clic en $($s.click -join ',') de $w" } else { "paso $n clic en $($s.click -join ',') de $w"; Send-Click ([double]$s.click[0]) ([double]$s.click[1]) $w }
        }
        elseif ($names -contains 'key') { if ($dry_run) { "dry: paso $n tecla vk=$($s.key)" } else { "paso $n tecla vk=$($s.key)"; Send-Key ([int]$s.key) } }
        else { throw "paso $n desconocido: $($s | ConvertTo-Json -Compress)" }
    }
}

function Wait-Ready($dry_run) {
    $r = $script:recipe.ready
    if ($dry_run) { "dry: esperaria hasta $($r.timeout_s) s: proceso vivo, ventana en primer plano, captura dda no negra y FPS entre $($r.fps_band[0]) y $($r.fps_band[1])"; return }
    $deadline = (Get-Date).AddSeconds([int]$r.timeout_s)
    $why = 'sin comprobar'
    $try = 0
    do {
        $try++
        $g = Get-GameProcess
        if (-not $g) { $why = 'el proceso no tiene ventana' }
        elseif (Test-Locked) { $why = 'pantalla bloqueada (LogonUI)' }
        elseif ((Get-FgPid) -ne $g.Id) { $why = "la ventana en primer plano no es el juego (pid $(Get-FgPid))" }
        else {
            $s = Save-Screen "game-$Game-ready"
            if (-not $s.ok) { $why = "captura negra o no dda ($($s.text))" }
            else {
                $b = Measure-Bench "chk-game-$Game-$try" 15
                if ($b.avg_fps -ge $r.fps_band[0] -and $b.avg_fps -le $r.fps_band[1]) { "ready fps=$($b.avg_fps) $($s.text)"; return }
                $why = "$($b.avg_fps) FPS fuera de la banda $($r.fps_band[0])-$($r.fps_band[1])"
            }
        }
        Start-Sleep -Seconds 5
    } while ((Get-Date) -lt $deadline)
    throw "no llego a lista en $($r.timeout_s) s: $why"
}

$ok = $false
$reason = ''
$entered = $false
try {
    if (-not $recipePath) { throw "no hay receta games\$Game.json" }
    $script:recipe = Get-Content -LiteralPath $recipePath -Raw | ConvertFrom-Json
    if ($script:recipe.process -notmatch '^[A-Za-z0-9_.-]{1,60}$') { throw 'receta: process invalido' }
    if ($script:recipe.anticheat -and @($script:recipe.config | Where-Object { $_.kind -ne 'hkcu' }).Count) { throw 'receta: un juego con anticheat solo admite config hkcu (nunca archivos del juego)' }
    foreach ($c in $script:recipe.config) {
        if ($c.kind -ne 'hkcu') { throw "receta: config kind '$($c.kind)' no soportado" }
        if ($c.key -notmatch '^[A-Za-z0-9_ \\.-]{1,200}$' -or $c.key -match '^\\|\.\.') { throw 'receta: clave hkcu invalida' }
        foreach ($v in $c.values.PSObject.Properties) { if ($v.Name -notmatch '^[A-Za-z0-9_.-]{1,80}$' -or ($v.Value -isnot [int] -and $v.Value -isnot [long])) { throw "receta: valor invalido $($v.Name)" } }
    }
    foreach ($s in $script:recipe.steps) { if ($s.PSObject.Properties.Name -contains 'window' -and "$($s.window)" -notmatch '^[A-Za-z0-9_.-]{1,60}$') { throw 'receta: window invalido' } }
    $kind = $script:recipe.launch.kind
    if ($kind -eq 'steam') { if ($script:recipe.launch.id -notmatch '^[0-9]{1,10}$') { throw 'receta: id de Steam invalido' } }
    elseif ($kind -eq 'exe') { if ($script:recipe.launch.exe_glob -match '\.\.' -or $script:recipe.launch.exe_glob -match '^[A-Za-z]:|^\\') { throw 'receta: exe_glob invalido' } }
    else { throw "receta: launch kind '$kind' no soportado" }
    if ($Action -eq 'enter' -and -not $dry -and (Test-Locked)) { throw 'pantalla bloqueada (LogonUI): inicia sesion en el laptop' }
    "inicio juego=$Game accion=$Action dry=$dry"

    Restore-Orphan $dry
    if ($Action -eq 'close') {
        Close-Game $dry
        Restore-Saved $dry
        $ok = $true
    } else {
        Close-Game $dry
        $entered = $true
        Set-GameConfig $dry
        Start-GameProcess $dry
        # Steam may run an install script first (octo.ps1 waited up to 300 s): the steps count from the window, not from the launch.
        # An exe launcher is different: its steps count from the launch (Endfield's 110 s include the launcher).
        if ($script:recipe.launch.kind -eq 'steam') { if ($dry) { 'dry: esperaria la ventana del juego (hasta 300 s) antes de los pasos' } else { $null = Wait-GameWindow 300 } }
        Invoke-Steps $dry
        Wait-Ready $dry
        $ok = $true
    }
} catch {
    $reason = ("$($_.Exception.Message)" -replace '\s+', ' ').Trim()
    if ($Action -eq 'enter' -and -not $dry -and $script:recipe) {
        try { $s = Save-Screen "game-$Game-fail"; "fallo: $($s.text)" } catch { "fallo: sin captura ($($_.Exception.Message))" }
    }
} finally {
    if ($entered) { try { Save-Pending $dry } catch { "aviso: no pude renombrar el .reg pending: $($_.Exception.Message)" } }
    if (-not $dry -and $script:recipe -and $script:recipe.launch.kind -eq 'exe') { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue }
}
if ($ok) { if ($dry) { 'dry-run: no se ejecuto nada' }; "GAME_ENTER $Game lista"; exit 0 }
"GAME_ENTER $Game fallo $reason"
exit 1
