<#
.SYNOPSIS
    Installs VegaFlow from this package into a folder only administrators can write to.
.DESCRIPTION
    Run from the unzipped package, as administrator. Checks every file against SHA256SUMS, stops and reverts a
    previous install, copies the daemon, keeps an administrator-owned config.json, and (unless -NoShell) adds the
    Add/Remove Programs entry, a Start Menu and public desktop shortcuts, and the 'VegaFlow' scheduled task (daemon, highest
    level) that the window can start without elevating. The task runs at logon only if -Autostart is given.
    -DryRun prints each step and changes nothing.
#>
#requires -RunAsAdministrator
[CmdletBinding()]
param(
    [string]$InstallDir = (Join-Path $env:ProgramFiles 'VegaFlow'),
    [switch]$Autostart,
    # No Add/Remove Programs entry, Start Menu or desktop shortcut or scheduled task (used by the package tests).
    [switch]$NoShell,
    # Allows a folder outside Program Files. Only for a parent folder that no standard user can write: whoever can
    # rename the folder can put their own program where the shortcut and the autostart task point.
    [switch]$AllowOutsideProgramFiles,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'

$uninstallKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VegaFlow'
$shortcut = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\VegaFlow.lnk'
$desktopShortcut = Join-Path $(if ($env:PUBLIC) { $env:PUBLIC } else { Join-Path $env:SystemDrive 'Users\Public' }) 'Desktop\VegaFlow.lnk'
$taskName = 'VegaFlow'
if ($Autostart -and $NoShell) { throw '-Autostart no se puede combinar con -NoShell.' }
$say = if ($DryRun) { '[dry-run] ' } else { '' }
function Step($text) { Write-Host "$say$text" }

# --- 1. The package: every file must match SHA256SUMS -------------------------------------------------------
$sums = Join-Path $PSScriptRoot 'SHA256SUMS'
if (-not (Test-Path $sums)) { throw 'Falta SHA256SUMS: este no es un paquete de VegaFlow completo.' }
$listed = @{}
foreach ($line in Get-Content $sums) {
    if ($line -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') { $listed[$Matches[2]] = $Matches[1].ToUpperInvariant() }
}
foreach ($name in @('vegaflow_daemon.exe', 'uninstall.ps1', 'config/config.json', 'VERSION', 'protect_tree.ps1')) {
    if (-not $listed.ContainsKey($name)) { throw "SHA256SUMS no lista $name." }
}
foreach ($name in $listed.Keys) {
    $path = Join-Path $PSScriptRoot ($name -replace '/', '\')
    if (-not (Test-Path $path)) { throw "Falta $name." }
    if ((Get-FileHash $path -Algorithm SHA256).Hash -ne $listed[$name]) {
        throw "$name no coincide con SHA256SUMS: el paquete está dañado. No se instaló nada. (SHA256SUMS viaja dentro del zip: compara también el zip con su archivo .sha256, que viene por otro lado.)"
    }
}
# The helper that protects the install folder runs as administrator, and this folder is writable by whoever unzipped it:
# run it from the very bytes that were just hashed, never from a second read of the file.
$helperBytes = [System.IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'protect_tree.ps1'))
$helperHash = [System.BitConverter]::ToString([System.Security.Cryptography.SHA256]::Create().ComputeHash($helperBytes)) -replace '-', ''
if ($helperHash -ne $listed['protect_tree.ps1']) { throw 'protect_tree.ps1 no coincide con SHA256SUMS: el paquete está dañado. No se instaló nada.' }
. ([scriptblock]::Create([System.Text.Encoding]::UTF8.GetString($helperBytes).TrimStart([char]0xFEFF)))
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -TotalCount 1).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "VERSION no es MAJOR.MINOR.PATCH: '$version'." }
Step "Paquete $version verificado (SHA-256 de $($listed.Count) archivos)."

# --- 2. The target folder ---------------------------------------------------------------------------------
if ($InstallDir -notmatch '^[A-Za-z]:\\') { throw "InstallDir debe ser una ruta absoluta con unidad (C:\...): $InstallDir" }
$InstallDir = [System.IO.Path]::GetFullPath($InstallDir).TrimEnd('\')
$programFiles = @($env:ProgramW6432, $env:ProgramFiles, ${env:ProgramFiles(x86)}) | Where-Object { $_ } | ForEach-Object { $_.TrimEnd('\') + '\' }
if (-not $AllowOutsideProgramFiles -and -not ($programFiles | Where-Object { $InstallDir.StartsWith($_, [System.StringComparison]::OrdinalIgnoreCase) })) {
    throw "InstallDir debe estar dentro de Program Files (la carpeta de arriba debe ser solo de administradores). Usa -AllowOutsideProgramFiles solo si lo es."
}
$root = [System.IO.Path]::GetPathRoot($InstallDir).TrimEnd('\')
if ($InstallDir -eq $root -or $InstallDir -ieq $env:SystemRoot -or $InstallDir -ieq $env:ProgramFiles -or $InstallDir -ieq $env:ProgramData) {
    throw "InstallDir no puede ser $InstallDir (usa una subcarpeta propia)."
}
$exe = Join-Path $InstallDir 'vegaflow_daemon.exe'
$manifestPath = Join-Path $InstallDir 'install.json'
# install.json marks a folder as ours (it is written before the first file is copied, so a run that died halfway
# can be repeated or uninstalled).
$existing = Test-Path -LiteralPath $manifestPath
# A folder left by `uninstall.ps1 -KeepConfig` holds only config\ and is fine to install into again. A link
# named config or logs is not: icacls and the uninstaller would act on its target.
$foreign = @(Get-ChildItem -LiteralPath $InstallDir -Force -ErrorAction SilentlyContinue | Where-Object {
        $_.Name -notin @('config', 'logs') -or ($_.Attributes -band [System.IO.FileAttributes]::ReparsePoint)
    })
if ((Test-Path -LiteralPath $InstallDir) -and -not $existing -and $foreign.Count -gt 0) {
    throw "$InstallDir existe, no está vacía y no es una instalación de VegaFlow. No se toca."
}
# Measured on Windows: `icacls /T` follows a junction and would reset or re-own files outside this folder. A folder that another account
# prepared (for example under ProgramData, with a fake install.json) must hold no link at all: refuse before any permission is touched.
function Find-Link([string]$Path) {
    foreach ($item in @(Get-ChildItem -LiteralPath $Path -Force -ErrorAction Stop)) {
        if ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) { $item.FullName }
        elseif ($item.PSIsContainer) { Find-Link $item.FullName }
    }
}
if (Test-Path -LiteralPath $InstallDir) {
    if ((Get-Item -LiteralPath $InstallDir -Force).Attributes -band [System.IO.FileAttributes]::ReparsePoint) { throw "$InstallDir es un enlace. No se sigue: se rechaza la instalación." }
    $links = @(Find-Link $InstallDir)
    if ($links.Count -gt 0) { throw "$InstallDir contiene un enlace ($($links[0])). No se sigue: se rechaza la instalación." }
}

# --- 3. A previous install: stop it and hand the system back before replacing files -------------------------
if ($existing -and (Test-Path -LiteralPath $exe)) {
    $running = @(Get-Process -Name 'vegaflow_daemon' -ErrorAction SilentlyContinue | Where-Object { $_.Path -ieq $exe })
    if ($running.Count -gt 0) {
        Step "Paro $($running.Count) proceso(s) de VegaFlow de la instalación anterior."
        if (-not $DryRun) { $running | Stop-Process -Force; $running | ForEach-Object { $null = $_.WaitForExit(10000) } }
    }
    Step 'Devuelvo los cambios pendientes de la instalación anterior (--restore-registry).'
    if (-not $DryRun) {
        & $exe --restore-registry | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "--restore-registry de la instalación anterior terminó con código $LASTEXITCODE. No se reemplazó nada." }
    }
}

# --- 4. The files ------------------------------------------------------------------------------------------
$configDst = Join-Path $InstallDir 'config\config.json'
# An existing config.json survives only if an administrator already owned it: one planted by another account
# before the install must not become trusted (the daemon applies the same rule when it reads it).
$keepConfig = $false
if (Test-Path -LiteralPath $configDst) {
    $ownerSid = (Get-Acl $configDst).GetOwner([System.Security.Principal.SecurityIdentifier]).Value
    $keepConfig = $ownerSid -in @('S-1-5-18', 'S-1-5-32-544')
}
Step "Instalo en $InstallDir$(if ($keepConfig) { ' (conservo config.json)' })."
if (-not $DryRun) {
    New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
    # Owner Administrators and a protected DACL (SYSTEM and Administrators full, Users read) on the folder, then the same owner and the
    # inherited DACL on everything below, all through open handles that never follow a link (protect_tree.ps1): `icacls /T` walks by path
    # and follows a junction another account creates after Find-Link. This also drops any ACE a foreign account left (F3.5).
    Protect-VegaTree -Path $InstallDir
    # The manifest goes first: from here on, a run that dies halfway leaves a folder that uninstall.ps1 accepts.
    $manifest = [ordered]@{
        version      = $version
        installed_at = (Get-Date).ToString('o')
        files        = @('vegaflow_daemon.exe', 'uninstall.ps1', 'VERSION', 'install.json')
    }
    $manifest | ConvertTo-Json | Set-Content -LiteralPath $manifestPath -Encoding UTF8
    New-Item -ItemType Directory -Force -Path (Join-Path $InstallDir 'config'), (Join-Path $InstallDir 'logs') | Out-Null
    Copy-Item (Join-Path $PSScriptRoot 'vegaflow_daemon.exe') $exe -Force
    Copy-Item (Join-Path $PSScriptRoot 'uninstall.ps1') (Join-Path $InstallDir 'uninstall.ps1') -Force
    Copy-Item (Join-Path $PSScriptRoot 'VERSION') (Join-Path $InstallDir 'VERSION') -Force
    if (-not $keepConfig) { Copy-Item (Join-Path $PSScriptRoot 'config\config.json') $configDst -Force }
    # Owner Administrators: the daemon reads config.json only when no other account owns or can write the folder.
    Protect-VegaTree -Path $InstallDir

    # The package folder is writable by whoever unzipped it: check the copies in the protected folder, which are the
    # ones that run as administrator, before the first one is executed.
    foreach ($name in @('vegaflow_daemon.exe', 'uninstall.ps1', 'VERSION')) {
        if ((Get-FileHash -LiteralPath (Join-Path $InstallDir $name) -Algorithm SHA256).Hash -ne $listed[$name]) {
            throw "$name cambió mientras se copiaba. Se aborta antes de ejecutarlo."
        }
    }

    $reported = (& $exe --version) -join ' '
    if ($reported -notmatch ('^VegaFlow Universal ' + [regex]::Escape($version) + '$')) {
        throw "El daemon instalado dice '$reported' y el paquete es $version."
    }
    Step "Comprobado: $reported."
}

# --- 5. Windows integration (optional) ---------------------------------------------------------------------
if (-not $NoShell) {
    Step 'Registro la entrada de Agregar o quitar programas y los accesos del menú Inicio y del escritorio.'
    if (-not $DryRun) {
        New-Item -Path $uninstallKey -Force | Out-Null
        $uninstallCmd = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$InstallDir\uninstall.ps1`""
        $props = @{
            DisplayName = 'VegaFlow Universal'; DisplayVersion = $version; Publisher = 'VegaFlow'
            InstallLocation = $InstallDir; UninstallString = $uninstallCmd; DisplayIcon = $exe
        }
        foreach ($k in $props.Keys) { Set-ItemProperty -Path $uninstallKey -Name $k -Value $props[$k] }
        New-ItemProperty -Path $uninstallKey -Name NoModify -Value 1 -PropertyType DWord -Force | Out-Null
        New-ItemProperty -Path $uninstallKey -Name NoRepair -Value 1 -PropertyType DWord -Force | Out-Null

        $sh = New-Object -ComObject WScript.Shell
        $lnk = $sh.CreateShortcut($shortcut)
        $lnk.TargetPath = $exe; $lnk.Arguments = '--gui'; $lnk.WorkingDirectory = $InstallDir
        $lnk.Description = 'VegaFlow Universal'; $lnk.Save()

        # Same target on the public desktop (all users); the folder may be missing on a stripped-down system.
        $desktopDir = Split-Path $desktopShortcut -Parent
        if (-not (Test-Path -LiteralPath $desktopDir)) { New-Item -ItemType Directory -Path $desktopDir -Force | Out-Null }
        # The public desktop is writable by any user: never save through a planted link or folder.
        $planted = Get-Item -LiteralPath $desktopShortcut -Force -ErrorAction SilentlyContinue
        if ($planted -and ($planted.PSIsContainer -or ($planted.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
            if ($planted.PSIsContainer -and -not ($planted.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Hay una carpeta en $desktopShortcut; bórrala y repite." }
            Remove-Item -LiteralPath $desktopShortcut -Force
        }
        $dlnk = $sh.CreateShortcut($desktopShortcut)
        $dlnk.TargetPath = $exe; $dlnk.Arguments = '--gui'; $dlnk.WorkingDirectory = $InstallDir
        $dlnk.Description = 'VegaFlow Universal'; $dlnk.Save()
    }
    $other = Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
    if ($other -and -not ($other.Actions | Where-Object { $_.Execute -ieq $exe })) {
        throw "Ya existe una tarea '$taskName' que no es de VegaFlow. No se reemplaza."
    }
    Step "Registro la tarea '$taskName' (nivel más alto, solo el daemon)$(if ($Autostart) { ' y la programo al iniciar sesión' } else { '; la ventana la lanza sin pedir permisos' })."
    if (-not $DryRun) {
        $action = New-ScheduledTaskAction -Execute $exe -Argument '--daemon' -WorkingDirectory $InstallDir
        $principal = New-ScheduledTaskPrincipal -GroupId 'S-1-5-32-545' -RunLevel Highest
        # Priority 4 is the normal one; the default (7) would lower the daemon's CPU and IO priority.
        $settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -Priority 4
        $register = @{ TaskName = $taskName; Action = $action; Principal = $principal; Settings = $settings; Force = $true }
        if ($Autostart) { $register.Trigger = New-ScheduledTaskTrigger -AtLogOn }
        Register-ScheduledTask @register | Out-Null
        # A Highest task started from a Medium process gives "Access denied" unless interactive users can read and run it:
        # admins and SYSTEM keep full control, interactive users can only read and start it (not change its action).
        $svc = New-Object -ComObject Schedule.Service; $svc.Connect()
        $svc.GetFolder('\').GetTask($taskName).SetSecurityDescriptor('D:(A;;FA;;;BA)(A;;FA;;;SY)(A;;GRGX;;;IU)', 0)
    }
}

Step "Listo: VegaFlow $version en $InstallDir. Para quitarlo: $InstallDir\uninstall.ps1"
