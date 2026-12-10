<#
.SYNOPSIS
    Turns the mouse wheel over the content area of the test-build GUI and reports the foreground window afterwards.
.DESCRIPTION
    gui-keys has no wheel, and the scroll bugs only show with real WM_MOUSEWHEEL messages. Like gui-keys, it sends
    nothing unless the foreground window belongs to C:\dev\vf-run\build\vegaflow_daemon.exe. The pointer goes to the
    middle of the content area (right of the sidebar), turns the wheel Count times and stays there.
.PARAMETER Direction
    down or up (WinBridge refuses values that start with '-', so the sign is a word).
.PARAMETER Count
    How many notches (120 each), with a short pause between them.
.PARAMETER Frames
    0 (default) or how many screen grabs of the window to take while the wheel turns: one right after each notch,
    with no pause, saved as C:\ProgramData\VegaFlow\screens\wheel-<k>.png. Shows the frames a person sees mid-scroll.
#>
param(
    [Parameter(Mandatory = $true)][ValidateSet('down', 'up')][string]$Direction,
    [int]$Count = 1,
    [int]$Frames = 0
)

$ErrorActionPreference = 'Stop'
$Delta = if ($Direction -eq 'down') { -120 } else { 120 }
if ($Count -lt 1 -or $Count -gt 20 -or $Frames -lt 0 -or $Frames -gt 20) { throw 'Count o Frames fuera de rango.' }
Add-Type -AssemblyName System.Drawing
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$guiProc = Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.ExecutablePath -eq $exe -and $_.CommandLine -match '(^|\s|")--gui(-local)?(\s|"|$)' } | Select-Object -First 1
$gui = if ($guiProc) { Get-Process -Id $guiProc.ProcessId -ErrorAction SilentlyContinue }
if (-not $gui) { throw 'La GUI de prueba no esta abierta.' }

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Wheel {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx, dy; public int data; public uint flags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public MOUSEINPUT mi; }
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern uint SendInput(uint n, INPUT[] i, int size);
    [StructLayout(LayoutKind.Sequential)] struct POINT { public int X, Y; }
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
    // Pid of the window under (x, y): the wheel goes there, not to the foreground window.
    public static uint PidAt(int x, int y) {
        POINT p; p.X = x; p.Y = y; uint pid; GetWindowThreadProcessId(WindowFromPoint(p), out pid); return pid;
    }
    public static uint Turn(int delta) {
        INPUT[] i = new INPUT[1];
        i[0].type = 0;               // INPUT_MOUSE
        i[0].mi.flags = 0x0800;      // MOUSEEVENTF_WHEEL
        i[0].mi.data = delta;
        return SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
    }
}
'@
$fgPid = [uint32]0
$h = [Wheel]::GetForegroundWindow(); $null = [Wheel]::GetWindowThreadProcessId($h, [ref]$fgPid)
if ($fgPid -ne $gui.Id) {
    $null = (New-Object -ComObject WScript.Shell).AppActivate($gui.Id)
    Start-Sleep -Milliseconds 400
    $h = [Wheel]::GetForegroundWindow(); $null = [Wheel]::GetWindowThreadProcessId($h, [ref]$fgPid)
}
if ($fgPid -ne $gui.Id) { throw "La ventana en primer plano no es de la GUI (pid $fgPid): no se envia nada." }
$r = New-Object Wheel+RECT
$null = [Wheel]::GetWindowRect($h, [ref]$r)
if (($r.R - $r.L) -lt 400) { throw 'La ventana de la GUI es demasiado estrecha para apuntar al contenido.' }
# The sidebar takes the left ~310 px; aim at the middle of what is right of it.
$x = [int](($r.L + 320 + $r.R) / 2); $y = [int](($r.T + $r.B) / 2)
$null = [Wheel]::SetCursorPos($x, $y)
Start-Sleep -Milliseconds 150
$sent = 0
$dir = 'C:\ProgramData\VegaFlow\screens'
$w = $r.R - $r.L; $hh = $r.B - $r.T
for ($k = 0; $k -lt $Count; $k++) {
    # Re-check every notch: another window may have taken the focus or covered the pointer.
    $h = [Wheel]::GetForegroundWindow(); $null = [Wheel]::GetWindowThreadProcessId($h, [ref]$fgPid)
    if ($fgPid -ne $gui.Id -or [Wheel]::PidAt($x, $y) -ne $gui.Id) { throw "La GUI dejo de estar en primer plano o bajo el puntero tras $sent pasos: se para." }
    $sent += [Wheel]::Turn($Delta)
    if ($k -lt $Frames) {
        # No pause: grab what the screen shows a few ms after the notch, before the window settles.
        Start-Sleep -Milliseconds 15
        $bmp = New-Object System.Drawing.Bitmap $w, $hh
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
        $g.Dispose(); $bmp.Save((Join-Path $dir "wheel-$k.png"), [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    } else { Start-Sleep -Milliseconds 120 }
}
Start-Sleep -Milliseconds 600
$h2 = [Wheel]::GetForegroundWindow(); $null = [Wheel]::GetWindowThreadProcessId($h2, [ref]$fgPid)
'rueda {0} x{1} en ({2},{3}) a pid={4}; enviados={5}; ahora primer plano pid={6}' -f $Delta, $Count, $x, $y, $gui.Id, $sent, $fgPid
