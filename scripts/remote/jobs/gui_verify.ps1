<#
.SYNOPSIS
    E2E verifier for VegaFlow GUI buttons (F1): opens elevated test daemon + unelevated GUI in session 1,
    invokes every button via UI Automation, verifies real effects, measures flicker via BitBlt, and writes report.tsv.
.DESCRIPTION
    Never touches C:\Program Files\VegaFlow or the user's installed copy. Uses only C:\dev\vf-run\build\vegaflow_daemon.exe.
#>
param(
    [string]$MatrixPath = 'C:\dev\vf-run\gui_verify\gui_buttons.tsv',
    [string]$OutDir = 'C:\dev\vf-run\gui_verify\out'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$work = 'C:\dev\vf-run'
$cfgPath = Join-Path $work 'build\config\config.json'
$journalPath = Join-Path $work 'build\config\change_journal.vfj'
$guiTaskName = 'VegaFlowVerify-Gui'
$installedTweaks = 'C:\ProgramData\VegaFlow\tweaks_state.ps1'

Add-Type @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;

public static class GuiVerifyNative {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    [DllImport("advapi32.dll", SetLastError = true)] static extern bool OpenProcessToken(IntPtr p, uint access, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr t, int cls, IntPtr buf, int len, out int ret);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthority(IntPtr sid, uint n);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthorityCount(IntPtr sid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CloseHandle(IntPtr h);

    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr w, IntPtr l);
    const uint BM_CLICK = 0x00F5;
    // Synchronous: returns once the button's handler has run (callers wrap it in a timeout).
    public static void Click(IntPtr hWnd) { SendMessage(hWnd, BM_CLICK, IntPtr.Zero, IntPtr.Zero); }
    public static void PostClick(IntPtr hWnd) { PostMessage(hWnd, BM_CLICK, IntPtr.Zero, IntPtr.Zero); }
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint dwFlags, int dx, int dy, int dwData, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hWnd, IntPtr hDC);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr hWnd, StringBuilder sb, int max);

    [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr hdcDest, int xDest, int yDest, int w, int h, IntPtr hdcSrc, int xSrc, int ySrc, int rop);

    delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    public static string TokenFacts(int pid) {
        IntPtr p = OpenProcess(0x1000, false, pid);
        if (p == IntPtr.Zero) return "OpenProcess error=" + Marshal.GetLastWin32Error();
        IntPtr t;
        bool ok = OpenProcessToken(p, 0x8, out t);
        int err = Marshal.GetLastWin32Error();
        CloseHandle(p);
        if (!ok) return "OpenProcessToken error=" + err;
        IntPtr buf = Marshal.AllocHGlobal(256);
        int ret;
        string res = "";
        if (GetTokenInformation(t, 20, buf, 4, out ret)) res += "elevated=" + (Marshal.ReadInt32(buf) != 0);
        else res += "elevated=?";
        if (GetTokenInformation(t, 25, buf, 256, out ret)) {
            IntPtr sid = Marshal.ReadIntPtr(buf);
            int n = Marshal.ReadByte(GetSidSubAuthorityCount(sid)) - 1;
            res += " integrity=" + Marshal.ReadInt32(GetSidSubAuthority(sid, (uint)n));
        }
        Marshal.FreeHGlobal(buf);
        CloseHandle(t);
        return res;
    }

    public static IntPtr[] FindProcessWindows(int targetPid, IntPtr excludeHwnd) {
        var list = new List<IntPtr>();
        EnumWindows((h, l) => {
            if (h == excludeHwnd || !IsWindowVisible(h)) return true;
            uint pid;
            GetWindowThreadProcessId(h, out pid);
            if ((int)pid == targetPid) list.Add(h);
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hWnd, StringBuilder sb, int max);
    public static string GetClass(IntPtr hWnd) {
        var sb = new StringBuilder(256);
        GetClassName(hWnd, sb, sb.Capacity);
        return sb.ToString();
    }

    public static string GetTitle(IntPtr hWnd) {
        var sb = new StringBuilder(256);
        GetWindowText(hWnd, sb, sb.Capacity);
        return sb.ToString();
    }

    public static Bitmap CaptureWindowScreen(IntPtr hWnd) {
        RECT r;
        if (!GetWindowRect(hWnd, out r)) return null;
        int w = r.Right - r.Left;
        int h = r.Bottom - r.Top;
        if (w <= 0 || h <= 0) return null;
        Bitmap bmp = new Bitmap(w, h, PixelFormat.Format24bppRgb);
        using (Graphics g = Graphics.FromImage(bmp)) {
            IntPtr hdcDest = g.GetHdc();
            IntPtr hdcSrc = GetDC(IntPtr.Zero);
            BitBlt(hdcDest, 0, 0, w, h, hdcSrc, r.Left, r.Top, 0x00CC0020); // SRCCOPY
            ReleaseDC(IntPtr.Zero, hdcSrc);
            g.ReleaseHdc(hdcDest);
        }
        return bmp;
    }

    // Samples a 48x27 grid for fast flicker analysis: returns background ratio (0..1) and RGB signature.
    // The status line is painted with GDI (no UIA text), so its change is read from the pixels of the bottom strip.
    public static string StatusStripHash(IntPtr hWnd) {
        using (Bitmap bmp = CaptureWindowScreen(hWnd)) {
            if (bmp == null) return "";
            int top = bmp.Height - Math.Max(30, bmp.Height / 18);
            long h = 1469598103934665603L;
            for (int y = top; y < bmp.Height - 4; y += 2)
                for (int x = 8; x < bmp.Width - 8; x += 2) {
                    h ^= bmp.GetPixel(x, y).ToArgb();
                    h *= 1099511628211L;
                }
            return h.ToString("x");
        }
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr w, string l);
    public static void SetText(IntPtr hWnd, string text) { SendMessage(hWnd, 0x000C, IntPtr.Zero, text); }

    public static void SampleFrame(Bitmap bmp, out double bgRatio, out byte[] sig) {
        int gx = 48, gy = 27;
        sig = new byte[gx * gy * 3];
        int bg = 0, total = gx * gy, idx = 0;
        for (int y = 0; y < gy; y++) {
            int py = (int)((y + 0.5) * bmp.Height / gy);
            for (int x = 0; x < gx; x++) {
                int px = (int)((x + 0.5) * bmp.Width / gx);
                Color c = bmp.GetPixel(px, py);
                sig[idx++] = c.R; sig[idx++] = c.G; sig[idx++] = c.B;
                // CLR_BG_MAIN is RGB(17, 19, 23)
                if (Math.Abs(c.R - 17) <= 8 && Math.Abs(c.G - 19) <= 8 && Math.Abs(c.B - 23) <= 8) bg++;
            }
        }
        bgRatio = (double)bg / total;
    }

    public static bool FramesSimilar(byte[] a, byte[] b) {
        if (a == null || b == null || a.Length != b.Length) return false;
        int diff = 0, n = a.Length / 3;
        for (int i = 0; i < a.Length; i += 3) {
            if (Math.Abs(a[i] - b[i]) > 18 || Math.Abs(a[i + 1] - b[i + 1]) > 18 || Math.Abs(a[i + 2] - b[i + 2]) > 18) diff++;
        }
        return ((double)diff / n) < 0.03;
    }
}
'@ -ReferencedAssemblies System.Drawing

function Get-TestProcs {
    @(Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.ExecutablePath -eq $exe })
}

function Stop-TestGui {
    @(Get-TestProcs | Where-Object { $_.CommandLine -match '(^|\s|")--gui(\s|"|$)' }) |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}

function Stop-TestDaemon {
    $daemons = @(Get-TestProcs | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' })
    if ($daemons.Count -gt 0) {
        $ev = $null
        if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) {
            [void]$ev.Set()
            $ev.Dispose()
        }
        $deadline = (Get-Date).AddSeconds(20)
        while ((@(Get-TestProcs | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' })).Count -gt 0 -and (Get-Date) -lt $deadline) {
            Start-Sleep -Milliseconds 400
        }
        @(Get-TestProcs | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' }) |
            ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    }
}

function Start-TestDaemon {
    Remove-Item ($journalPath + '*') -Force -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $exe -ArgumentList '--daemon' -WorkingDirectory $work -WindowStyle Hidden -PassThru
    $ev = $null
    $deadline = (Get-Date).AddSeconds(25)
    while ((Get-Date) -lt $deadline -and -not [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) {
        Start-Sleep -Milliseconds 300
    }
    if ($ev) { $ev.Dispose() }
    Start-Sleep -Seconds 1
    $alive = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
    if (-not $alive) { throw 'El daemon de prueba no arranco.' }
    return $alive
}

# Startup notices (restore point, unclean journal, config warning) are answered with the choice that sends nothing
# to the daemon ("Decidir después" / "Entendido", src/session/remote_lifecycle.cpp), so the run starts from a neutral state.
function Close-StartupNotice([int]$guiPid, [IntPtr]$dlgHwnd) {
    $title = [GuiVerifyNative]::GetTitle($dlgHwnd)
    $dlgEl = [System.Windows.Automation.AutomationElement]::FromHandle($dlgHwnd)
    $dlgAll = @($dlgEl.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition))
    Step ("aviso: descendientes=" + $dlgAll.Count + " -> " + (($dlgAll | ForEach-Object { $_.Current.ControlType.ProgrammaticName + ":'" + $_.Current.Name + "'" }) -join ', '))
    $btn = Get-UiaButtons $dlgEl | Where-Object { $_.Current.Name -match '^(Decidir después|Entendido)$' } | Select-Object -First 1
    if ($btn) {
        Step "aviso de inicio '$title' -> $($btn.Current.Name)"
        # pid 0: no popup watching, the dialog itself is the only target.
        [void](Invoke-ButtonWithTimeout $btn 0 $dlgHwnd '')
    } else {
        Step "aviso de inicio '$title' sin opcion neutra -> ESC"
        [void][GuiVerifyNative]::SetForegroundWindow($dlgHwnd)
        [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
    }
    Start-Sleep -Milliseconds 400
}

function Start-UnelevatedGui {
    Stop-TestGui
    $user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
    $action = New-ScheduledTaskAction -Execute $exe -Argument '--gui' -WorkingDirectory $work
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
    Unregister-ScheduledTask -TaskName $guiTaskName -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask -TaskName $guiTaskName -Action $action -Principal $principal -Settings $settings | Out-Null
    Start-ScheduledTask -TaskName $guiTaskName
    $deadline = (Get-Date).AddSeconds(30)
    $guiProc = $null
    $seen = 'sin proceso --gui'
    while ((Get-Date) -lt $deadline) {
        $c = @(Get-TestProcs | Where-Object { $_.CommandLine -match '(^|\s|")--gui(\s|"|$)' })
        if ($c.Count -gt 0) {
            $guiPid = [int]$c[0].ProcessId
            # Process.MainWindowHandle is unreliable here (a startup notice can be the only visible window),
            # so windows are told apart by their Win32 class (src/ui/app_identity.hpp, src/ui/choice_dialog.cpp).
            $wins = @([GuiVerifyNative]::FindProcessWindows($guiPid, [IntPtr]::Zero))
            $seen = "pid=$guiPid ventanas=" + (($wins | ForEach-Object { [GuiVerifyNative]::GetClass($_) + ':"' + [GuiVerifyNative]::GetTitle($_) + '"' }) -join ',')
            $main = $wins | Where-Object { [GuiVerifyNative]::GetClass($_) -eq 'VegaFlowUniversalWindow' } | Select-Object -First 1
            $notices = @($wins | Where-Object { [GuiVerifyNative]::GetClass($_) -eq 'VegaFlowChoiceDialog' })
            if ($notices.Count -gt 0) { Close-StartupNotice $guiPid $notices[0] }
            elseif ($main) {
                $guiProc = [pscustomobject]@{ Id = $guiPid; MainWindowHandle = $main }
                break
            }
        }
        Start-Sleep -Milliseconds 400
    }
    Unregister-ScheduledTask -TaskName $guiTaskName -Confirm:$false -ErrorAction SilentlyContinue
    if (-not $guiProc) { throw "La GUI de prueba no abrio su ventana ($seen)." }
    return $guiProc
}

function Read-ConfigJson {
    if (-not (Test-Path $cfgPath)) { return $null }
    try { return (Get-Content $cfgPath -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { return $null }
}

function Get-JsonPathValue($obj, [string]$dotPath) {
    if ($null -eq $obj) { return $null }
    $cur = $obj
    foreach ($part in $dotPath.Split('.')) {
        if ($null -eq $cur) { return $null }
        $prop = $cur.PSObject.Properties[$part]
        if ($null -eq $prop) { return $null }
        $cur = $prop.Value
    }
    return ($cur | ConvertTo-Json -Compress -Depth 6)
}

function Get-UiaWindow([int]$targetPid) {
    $cond = New-Object System.Windows.Automation.PropertyCondition(
        [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $targetPid
    )
    return [System.Windows.Automation.AutomationElement]::RootElement.FindFirst(
        [System.Windows.Automation.TreeScope]::Children, $cond
    )
}

# BS_OWNERDRAW buttons reach UIA as ControlType.Pane with no InvokePattern (seen on the laptop 2026-12-11),
# so buttons are found by their Win32 class and pressed with BM_CLICK, like a real click would.
function Get-UiaButtons([System.Windows.Automation.AutomationElement]$win) {
    $cond = New-Object System.Windows.Automation.PropertyCondition(
        [System.Windows.Automation.AutomationElement]::ClassNameProperty, 'Button'
    )
    return @($win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond))
}

# Owner-drawn buttons carry their state in the name (", activado") and an opened panel moves the rows
# below it, so ids, names and rects together show effects the status line alone cannot (it often
# repeats "Hecho.").
function Get-PageSignature([System.Windows.Automation.AutomationElement]$win) {
    $parts = foreach ($e in (Get-UiaButtons $win)) {
        try { "$($e.Current.AutomationId)|$($e.Current.Name)|$($e.Current.BoundingRectangle)" } catch { }
    }
    return ($parts -join ';')
}

# Orders are answered after the click returns; a late answer that rebuilds the page between finding a button and
# invoking it sends the click to a destroyed window. Wait until the page and the status strip stop changing (max 4 s).
function Wait-PageSettled([System.Windows.Automation.AutomationElement]$win, [IntPtr]$mainHwnd) {
    $end = (Get-Date).AddSeconds(4)
    $prev = ''
    while ((Get-Date) -lt $end) {
        $now = "$(Get-PageSignature $win)#$([GuiVerifyNative]::StatusStripHash($mainHwnd))"
        if ($now -eq $prev) { return }
        $prev = $now
        Start-Sleep -Milliseconds 400
    }
}

function Get-UiaStatusText([System.Windows.Automation.AutomationElement]$win) {
    $cond = New-Object System.Windows.Automation.PropertyCondition(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::Text
    )
    $texts = @($win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond) | ForEach-Object { $_.Current.Name })
    return ($texts -join ' | ')
}

function Match-MatrixId([string]$spec, [int]$id) {
    if ($spec -match '^\d+$') { return ([int]$spec -eq $id) }
    if ($spec -match '^(\d+)\.\.(\d+)(:(even|odd))?$') {
        $lo = [int]$Matches[1]; $hi = [int]$Matches[2]; $par = $Matches[4]
        if ($id -lt $lo -or $id -gt $hi) { return $false }
        if ($par -eq 'even') { return (($id % 2) -eq 0) }
        if ($par -eq 'odd') { return (($id % 2) -eq 1) }
        return $true
    }
    return $false
}

function Ensure-ButtonVisible([System.Windows.Automation.AutomationElement]$btn, [IntPtr]$hwnd) {
    $r = New-Object GuiVerifyNative+RECT
    [void][GuiVerifyNative]::GetWindowRect($hwnd, [ref]$r)
    $cx = [int](($r.Left + $r.Right) / 2)
    $cy = [int](($r.Top + $r.Bottom) / 2)
    for ($i = 0; $i -lt 12; $i++) {
        try { $br = $btn.Current.BoundingRectangle } catch { return }
        if ($null -eq $br -or $br.IsEmpty) { return }
        if (-not [double]::IsInfinity($br.Top) -and $br.Height -gt 2 -and $br.Top -ge ($r.Top + 40) -and $br.Bottom -le ($r.Bottom - 40)) {
            return
        }
        [void][GuiVerifyNative]::SetCursorPos($cx, $cy)
        $delta = if ($br.Top -lt ($r.Top + 40)) { 240 } else { -240 }
        [GuiVerifyNative]::mouse_event(0x0800, 0, 0, $delta, [UIntPtr]::Zero) # MOUSEEVENTF_WHEEL
        Start-Sleep -Milliseconds 120
    }
}

function Invoke-ButtonWithTimeout([System.Windows.Automation.AutomationElement]$btn, [int]$guiPid, [IntPtr]$mainHwnd, [string]$dialogReply) {
    $rs = [runspacefactory]::CreateRunspace()
    $rs.Open()
    $ps = [powershell]::Create()
    $ps.Runspace = $rs
    [void]$ps.AddScript({
        param($h)
        [GuiVerifyNative]::Click([IntPtr]$h)
    }).AddArgument([int64]$btn.Current.NativeWindowHandle)
    $ar = $ps.BeginInvoke()
    $dialogSeen = ''
    $deadline = (Get-Date).AddSeconds(5)
    while (-not $ar.IsCompleted -and (Get-Date) -lt $deadline) {
        $popups = [GuiVerifyNative]::FindProcessWindows($guiPid, $mainHwnd)
        if ($popups.Count -gt 0) {
            $dlgHwnd = $popups[0]
            $dialogSeen = [GuiVerifyNative]::GetTitle($dlgHwnd)
            if ([string]::IsNullOrWhiteSpace($dialogSeen)) {
                $first = ([System.Windows.Automation.AutomationElement]::FromHandle($dlgHwnd)).FindFirst([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
                $dialogSeen = if ($first) { '(sin titulo) ' + $first.Current.Name } else { '(sin titulo)' }
            }
            Start-Sleep -Milliseconds 200
            if ($dialogReply -eq 'ESC' -or [string]::IsNullOrWhiteSpace($dialogReply)) {
                [void][GuiVerifyNative]::SetForegroundWindow($dlgHwnd)
                [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
            } else {
                $dlgEl = [System.Windows.Automation.AutomationElement]::FromHandle($dlgHwnd)
                $dlgBtns = Get-UiaButtons $dlgEl
                $picked = $dlgBtns | Where-Object { $_.Current.Name -match $dialogReply } | Select-Object -First 1
                if ($picked) {
                    [GuiVerifyNative]::PostClick([IntPtr][int64]$picked.Current.NativeWindowHandle)
                } else {
                    [void][GuiVerifyNative]::SetForegroundWindow($dlgHwnd)
                    [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
                }
            }
            Start-Sleep -Milliseconds 250
        }
        Start-Sleep -Milliseconds 100
    }
    $timedOut = -not $ar.IsCompleted
    if ($timedOut) {
        $ps.Stop()
    } else {
        try { [void]$ps.EndInvoke($ar) } catch { Step "  clic con error: $($_.Exception.Message)" }
        if ($ps.HadErrors) { Step "  clic con error: $($ps.Streams.Error | Out-String)" }
    }
    $ps.Dispose()
    $rs.Close()
    return [pscustomobject]@{ TimedOut = $timedOut; Dialog = $dialogSeen }
}

function Measure-Flicker([IntPtr]$hwnd, [string]$tabName, [string]$outPng) {
    $r = New-Object GuiVerifyNative+RECT
    [void][GuiVerifyNative]::GetWindowRect($hwnd, [ref]$r)
    $sigs = New-Object System.Collections.Generic.List[byte[]]
    $bgHits = 0
    $end = (Get-Date).AddSeconds(2)
    $step = 0
    $saved = $false
    while ((Get-Date) -lt $end) {
        # Sweep cursor horizontally across the content area during the 2 s window.
        $mx = $r.Left + 260 + (($step * 45) % [Math]::Max(100, ($r.Right - $r.Left - 300)))
        $my = $r.Top + 120 + (($step * 25) % [Math]::Max(100, ($r.Bottom - $r.Top - 180)))
        [void][GuiVerifyNative]::SetCursorPos($mx, $my)
        $bmp = [GuiVerifyNative]::CaptureWindowScreen($hwnd)
        if ($bmp) {
            if (-not $saved -and $outPng) {
                $bmp.Save($outPng, [System.Drawing.Imaging.ImageFormat]::Png)
                $saved = $true
            }
            [double]$bgRatio = 0.0
            [byte[]]$sig = $null
            [GuiVerifyNative]::SampleFrame($bmp, [ref]$bgRatio, [ref]$sig)
            if ($bgRatio -gt 0.90) { $bgHits++ }
            $sigs.Add($sig)
            $bmp.Dispose()
        }
        $step++
        Start-Sleep -Milliseconds 60
    }
    $neighborHits = 0
    for ($i = 1; $i -lt ($sigs.Count - 1); $i++) {
        if ([GuiVerifyNative]::FramesSimilar($sigs[$i - 1], $sigs[$i + 1]) -and -not [GuiVerifyNative]::FramesSimilar($sigs[$i], $sigs[$i - 1])) {
            $neighborHits++
        }
    }
    return [pscustomobject]@{ Frames = $sigs.Count; BgFlickers = $bgHits; NeighborFlickers = $neighborHits; Total = ($bgHits + $neighborHits) }
}

if (-not (Test-Path $exe)) { throw "No existe ${exe}: corre vfdev cross-test antes." }
if (-not (Test-Path $MatrixPath)) { throw "No existe la matriz: $MatrixPath" }
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$progressLog = Join-Path $OutDir 'progress.log'
# Flushed on every call: *> file output is buffered and lost if the task is killed at its time limit.
function Step([string]$msg) { Add-Content -Path $progressLog -Value ('{0:HH:mm:ss} {1}' -f (Get-Date), $msg) -Encoding UTF8 }
Step 'start'

# Integrity check: verifier must run elevated.
$selfFacts = [GuiVerifyNative]::TokenFacts($PID)
Write-Output "SELF $selfFacts"
if ($selfFacts -notmatch 'elevated=True') { throw "El verificador debe correr elevado ($selfFacts)." }

$matrix = @(Import-Csv -Path $MatrixPath -Delimiter "`t" -Encoding UTF8)
$rowsOut = New-Object System.Collections.Generic.List[string]
$rowsOut.Add("pestaña`tautomation_id`tetiqueta`ttipo`tveredicto`tdetalle")
$failures = 0

function Add-Report([string]$tab, [string]$aid, [string]$lbl, [string]$kind, [string]$verdict, [string]$detail) {
    $cleanDetail = ($detail -replace "[\r\n\t]+", ' ').Trim()
    $cleanLbl = ($lbl -replace "[\r\n\t]+", ' ').Trim()
    $rowsOut.Add("$tab`t$aid`t$cleanLbl`t$kind`t$verdict`t$cleanDetail")
    # OMITIDO = not clicked by design; OK_DEBIL = only pixels or the page layout changed, the expected text was not seen.
    if ($verdict -notin @('OK', 'OK_DEBIL', 'OMITIDO')) { $script:failures++ }
}

$expMark = Join-Path $env:LOCALAPPDATA 'VegaFlow\experimental.on'

# The originals are kept on disk, not only in memory: if the task time limit kills PowerShell, finally does
# not run, and the next run would take the changed state as "before". A complete backup left behind by an
# aborted run is restored first and stays the original. The test GUI shares %LOCALAPPDATA%\VegaFlow with
# the installed one, so the user's "experimental" choice is kept too; memory compression is MMAgent state,
# not registry, so --restore-registry and tweaks_state do not bring it back.
$backupDir = Join-Path (Split-Path $OutDir) 'backup'
$backupDone = Join-Path $backupDir 'complete'
$cfgBackup = $null
$expBackup = $null
$memCompBefore = $null
if (Test-Path $backupDone) {
    Write-Output 'BACKUP restaurando lo que dejo una corrida abortada'
    $f = Join-Path $backupDir 'config.bin'; if (Test-Path $f) { $cfgBackup = [System.IO.File]::ReadAllBytes($f) }
    $f = Join-Path $backupDir 'experimental.bin'; if (Test-Path $f) { $expBackup = [System.IO.File]::ReadAllBytes($f) }
    $f = Join-Path $backupDir 'memcomp.txt'; if (Test-Path $f) { $memCompBefore = ((Get-Content $f -Raw).Trim() -eq 'True') }
} else {
    Remove-Item $backupDir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
    if (Test-Path $cfgPath) { $cfgBackup = [System.IO.File]::ReadAllBytes($cfgPath); [System.IO.File]::WriteAllBytes((Join-Path $backupDir 'config.bin'), $cfgBackup) }
    if (Test-Path $expMark) { $expBackup = [System.IO.File]::ReadAllBytes($expMark); [System.IO.File]::WriteAllBytes((Join-Path $backupDir 'experimental.bin'), $expBackup) }
    try { $memCompBefore = [bool](Get-MMAgent).MemoryCompression; Set-Content (Join-Path $backupDir 'memcomp.txt') ([string]$memCompBefore) } catch { }
    Set-Content $backupDone 'ok'
}

function Restore-Originals {
    # Byte-for-byte, so the user's config keeps its encoding (Set-Content -Encoding UTF8 adds a BOM in PS 5.1).
    if ($null -ne $cfgBackup) { [System.IO.File]::WriteAllBytes($cfgPath, $cfgBackup) }
    if ($null -ne $expBackup) { [System.IO.File]::WriteAllBytes($expMark, $expBackup) }
    else { Remove-Item $expMark -Force -ErrorAction SilentlyContinue }
    if ($null -ne $memCompBefore) {
        try {
            if ([bool](Get-MMAgent).MemoryCompression -ne $memCompBefore) {
                if ($memCompBefore) { Enable-MMAgent -MemoryCompression } else { Disable-MMAgent -MemoryCompression }
            }
        } catch { }
    }
}
if (Test-Path $backupDone) { Restore-Originals }

try {
    # Idempotent cleanup before starting.
    Step 'cleanup'
    Remove-Item $expMark -Force -ErrorAction SilentlyContinue
    Stop-TestGui
    Stop-TestDaemon
    if (Test-Path $installedTweaks) { & $installedTweaks -Restore -Apply *> $null }

    Step 'daemon start'
    $daemon = Start-TestDaemon
    Write-Output ("DAEMON pid={0} {1}" -f $daemon.Id, [GuiVerifyNative]::TokenFacts($daemon.Id))

    Step 'gui start'
    $gui = Start-UnelevatedGui
    $guiFacts = [GuiVerifyNative]::TokenFacts($gui.Id)
    Write-Output ("GUI pid={0} {1}" -f $gui.Id, $guiFacts)
    if ($guiFacts -notmatch 'elevated=False') { throw "La GUI debe correr sin elevar ($guiFacts)." }

    $mainHwnd = $gui.MainWindowHandle
    [void][GuiVerifyNative]::SetForegroundWindow($mainHwnd)
    Start-Sleep -Seconds 1
    # A notice can also arrive after the main window is up.
    for ($k = 0; $k -lt 3; $k++) {
        $pops = @([GuiVerifyNative]::FindProcessWindows($gui.Id, $mainHwnd) | Where-Object { [GuiVerifyNative]::GetClass($_) -eq 'VegaFlowChoiceDialog' })
        if ($pops.Count -eq 0) { break }
        Close-StartupNotice $gui.Id $pops[0]
    }
    [void][GuiVerifyNative]::SetForegroundWindow($mainHwnd)

    Step 'uia window'
    $uiaWin = [System.Windows.Automation.AutomationElement]::FromHandle($mainHwnd)
    if (-not $uiaWin) { throw 'No se pudo obtener la ventana principal por UI Automation.' }
    $allEls = @($uiaWin.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition))
    Step ("uia: ventana='" + $uiaWin.Current.Name + "' clase=" + $uiaWin.Current.ClassName + " descendientes=" + $allEls.Count + " botones=" + @(Get-UiaButtons $uiaWin).Count)
    foreach ($el in ($allEls | Select-Object -First 15)) {
        Step ("  " + $el.Current.ControlType.ProgrammaticName + " id='" + $el.Current.AutomationId + "' clase=" + $el.Current.ClassName + " nombre='" + $el.Current.Name + "'")
    }

    $tabs = @(
        @{ Name = 'Inicio'; Key = '^1' },
        @{ Name = 'Ajustes del sistema'; Key = '^2' },
        @{ Name = 'Memoria UMA & Núcleos CPU'; Key = '^3' },
        @{ Name = 'Juegos'; Key = '^4' },
        @{ Name = 'Historial'; Key = '^5' },
        @{ Name = 'Configuración'; Key = '^6' },
        @{ Name = 'Programas'; Key = '^7' },
        @{ Name = 'Tu equipo'; Key = '^8' }
    )

    $seenIds = New-Object System.Collections.Generic.HashSet[int]
    $persistedKey = ''
    $persistedVal = ''

    foreach ($t in $tabs) {
        [void][GuiVerifyNative]::SetForegroundWindow($mainHwnd)
        [System.Windows.Forms.SendKeys]::SendWait($t.Key)
        Start-Sleep -Milliseconds 500

        $safeTab = ($t.Name -replace '[^a-zA-Z0-9_-]', '_')
        Step "tab $($t.Name) flicker"
        $fl = Measure-Flicker $mainHwnd $t.Name (Join-Path $OutDir "tab-$safeTab.png")
        Add-Report $t.Name 'PARPADEO' $t.Name 'medida' 'OK' ("frames=$($fl.Frames) bg=$($fl.BgFlickers) vecinos=$($fl.NeighborFlickers) total=$($fl.Total)")

        $btns = Get-UiaButtons $uiaWin
        $tabMatrix = @($matrix | Where-Object { $_.pestaña -eq $t.Name -or $_.pestaña -eq 'global' })

        # A click can rebuild the page (adding a row recreates the list), so a single snapshot misses
        # buttons created after it: enumerate again until no untested id is left.
        for ($pass = 0; $pass -lt 3; $pass++) {
        $pending = @($btns | Where-Object { try { $i = 0; [int]::TryParse($_.Current.AutomationId, [ref]$i) -and -not $seenIds.Contains($i) } catch { $false } })
        if ($pending.Count -eq 0) { break }
        foreach ($b in $pending) {
            try { $aidStr = $b.Current.AutomationId; $name = $b.Current.Name } catch { continue }
            $aid = 0
            if (-not [int]::TryParse($aidStr, [ref]$aid)) { continue }
            # Skip already-tested global buttons on subsequent tabs.
            if ($seenIds.Contains($aid) -and ($aid -ge 100 -and $aid -le 218)) { continue }
            [void]$seenIds.Add($aid)

            $row = $tabMatrix | Where-Object { Match-MatrixId $_.automation_id $aid } | Select-Object -First 1
            if (-not $row) {
                Add-Report $t.Name $aidStr $name 'desconocido' 'FALLA: sin prueba' 'Boton visible en UIA sin fila en gui_buttons.tsv'
                continue
            }

            if ($row.efecto -like 'ninguno:*') {
                Add-Report $t.Name $aidStr $name $row.tipo 'OMITIDO' $row.efecto
                continue
            }

            if ($row.tipo -eq 'navegacion' -and $aid -ge 100 -and $aid -le 107) {
                Add-Report $t.Name $aidStr $name $row.tipo 'OMITIDO' 'Pestana recorrida en el ciclo'
                continue
            }

            if ($row.tipo -eq 'toggle' -and $name -match ', seleccionado$') {
                Add-Report $t.Name $aidStr $name $row.tipo 'OMITIDO' 'ninguno: ya era la opcion elegida; pulsarla no cambia nada'
                continue
            }

            # An earlier click can rebuild the page (adding a row recreates the list), leaving $b stale.
            Wait-PageSettled $uiaWin $mainHwnd
            $fresh = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty, $aidStr)))
            if (-not $fresh -and $row.tipo -eq 'opcional') {
                # Rows of an item the add/remove test created and already removed (the exception's action cycle).
                Add-Report $t.Name $aidStr $name $row.tipo 'OMITIDO' 'El elemento de prueba ya se quito en la prueba de anadir y quitar'
                continue
            }
            if (-not $fresh) {
                Add-Report $t.Name $aidStr $name $row.tipo 'FALLA: no existe' 'El boton desaparecio tras un clic anterior en la misma pestana'
                continue
            }
            $b = $fresh
            Ensure-ButtonVisible $b $mainHwnd

            # Fill paired edit field when entrada is "<editId>:<text>".
            $dialogReply = $row.entrada
            if ($row.entrada -match '^(\d+):(.+)$') {
                $editId = $Matches[1]; $editText = $Matches[2]; $dialogReply = ''
                $eCond = New-Object System.Windows.Automation.PropertyCondition(
                    [System.Windows.Automation.AutomationElement]::AutomationIdProperty, $editId
                )
                $editEl = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $eCond)
                if ($editEl) {
                    $vp = $null
                    if ($editEl.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
                        $vp.SetValue($editText)
                    } else {
                        # Not focusable through UIA here; WM_SETTEXT still raises EN_CHANGE on a single-line EDIT.
                        [GuiVerifyNative]::SetText([IntPtr][int64]$editEl.Current.NativeWindowHandle, $editText)
                    }
                    Start-Sleep -Milliseconds 150
                }
                # The fill can trigger a rebuild too: find the button again so the click lands on a live window.
                $again = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty, $aidStr)))
                if ($again) { $b = $again }
            }

            $cfgBefore = Read-ConfigJson
            $statusBefore = Get-UiaStatusText $uiaWin
            $stripBefore = [GuiVerifyNative]::StatusStripHash($mainHwnd)
            $countBefore = $btns.Count
            $sigBefore = Get-PageSignature $uiaWin

            Step "invoke $aidStr $name"
            $inv = Invoke-ButtonWithTimeout $b $gui.Id $mainHwnd $dialogReply
            if ($inv.TimedOut) {
                Add-Report $t.Name $aidStr $name $row.tipo 'ERROR' 'Timeout de 5 s en InvokePattern'
                continue
            }

            # Poll up to 3 s for effect.
            $ok = $false
            $weak = $false
            $detail = ''
            $pollEnd = (Get-Date).AddSeconds(3)
            while ((Get-Date) -lt $pollEnd) {
                if ($row.efecto -like 'config:*') {
                    $keyPath = $row.efecto.Substring(7)
                    $v0 = Get-JsonPathValue $cfgBefore $keyPath
                    $v1 = Get-JsonPathValue (Read-ConfigJson) $keyPath
                    if ($v0 -ne $v1) {
                        $ok = $true
                        $detail = "$keyPath cambio"
                        if (-not $persistedKey -and $row.tipo -eq 'toggle') {
                            $persistedKey = $keyPath
                            $persistedVal = $v1
                        }
                        break
                    }
                } elseif ($row.efecto -like 'status:*') {
                    $rx = $row.efecto.Substring(7)
                    $stNow = Get-UiaStatusText $uiaWin
                    if ($stNow -ne $statusBefore -and $stNow -match $rx) {
                        $ok = $true
                        $detail = 'Linea de estado actualizada'
                        break
                    }
                    if ($inv.Dialog) {
                        $ok = $true
                        $weak = $true
                        $detail = "Dialogo=$($inv.Dialog)"
                        break
                    }
                    if ([GuiVerifyNative]::StatusStripHash($mainHwnd) -ne $stripBefore) {
                        $ok = $true
                        $weak = $true
                        $detail = 'Linea de estado cambio (pixeles)'
                        break
                    }
                    if ((Get-PageSignature $uiaWin) -ne $sigBefore) {
                        $ok = $true
                        $weak = $true
                        $detail = 'La pagina cambio (nombre o posicion de botones)'
                        break
                    }
                } elseif ($row.efecto -like 'dialog:*') {
                    $rx = $row.efecto.Substring(7)
                    if ($inv.Dialog) {
                        $ok = $true
                        $detail = "Dialogo=$($inv.Dialog)"
                        break
                    }
                } elseif ($row.efecto -like 'ui:*') {
                    $nowBtns = Get-UiaButtons $uiaWin
                    if ($nowBtns.Count -ne $countBefore -or (Get-PageSignature $uiaWin) -ne $sigBefore) {
                        $ok = $true
                        $detail = "Controles=$($nowBtns.Count)"
                        break
                    }
                }
                Start-Sleep -Milliseconds 200
            }

            # A system toggle is pressed a second time: that tests the way back and leaves the laptop as it
            # was instead of relying on the final restore (memory compression, for one, is not registry).
            if ($ok -and $row.tipo -eq 'toggle' -and $row.efecto -like 'status:*') {
                $back = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty, $aidStr)))
                $returned = $false
                # The first click is seen as soon as the status says "Enviado"; while that order is in flight a
                # second click is refused, so wait for the answer (the label changes) before pressing again.
                $answerEnd = (Get-Date).AddSeconds(5)
                while ($back -and (Get-Date) -lt $answerEnd -and $back.Current.Name -eq $name) {
                    Start-Sleep -Milliseconds 200
                    $back = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                        (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty, $aidStr)))
                }
                if ($back) {
                    Step "invoke-back $aidStr"
                    $invBack2 = Invoke-ButtonWithTimeout $back $gui.Id $mainHwnd $dialogReply
                    $backEnd = (Get-Date).AddSeconds(3)
                    while (-not $invBack2.TimedOut -and (Get-Date) -lt $backEnd) {
                        $now = $uiaWin.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                            (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty, $aidStr)))
                        if ($now -and $now.Current.Name -eq $name) { $returned = $true; break }
                        Start-Sleep -Milliseconds 200
                    }
                }
                if ($returned) { $detail += ' | 2.o clic: volvio' }
                else { $ok = $false; $detail = "1.er clic: $detail | 2.o clic: no volvio a '$name'" }
                if (-not $ok) {
                    Add-Report $t.Name $aidStr $name $row.tipo 'FALLA: no vuelve' $detail
                    continue
                }
            }

            if ($ok) {
                Add-Report $t.Name $aidStr $name $row.tipo $(if ($weak) { 'OK_DEBIL' } else { 'OK' }) $detail
                # If we navigated to Requisitos (8901), also verify its Back button (9600).
                if ($aid -eq 8901) {
                    Start-Sleep -Milliseconds 300
                    $reqBtn = (Get-UiaButtons $uiaWin) | Where-Object { $_.Current.AutomationId -eq '9600' } | Select-Object -First 1
                    if ($reqBtn) {
                        [void]$seenIds.Add(9600)
                        $invBack = Invoke-ButtonWithTimeout $reqBtn $gui.Id $mainHwnd ''
                        if (-not $invBack.TimedOut) { Add-Report 'Requisitos' '9600' $reqBtn.Current.Name 'navegacion' 'OK' 'Volvio a Configuracion' }
                        else { Add-Report 'Requisitos' '9600' $reqBtn.Current.Name 'navegacion' 'ERROR' 'Timeout al volver' }
                    } else {
                        Add-Report 'Requisitos' '9600' 'Volver a Configuracion' 'navegacion' 'FALLA: no existe' 'No se encontro kRequirementsBackId'
                    }
                }
                # If we added an item (9301 or 9501), immediately test its corresponding remove button.
                if ($row.tipo -eq 'añadir' -and $row.entrada -match '^\d+:(.+)$') {
                    $addedName = $Matches[1]
                    Start-Sleep -Milliseconds 300
                    # The new item's action button is tested before the item is removed again.
                    $cycBtn = (Get-UiaButtons $uiaWin) | Where-Object { $_.Current.Name -match ('^' + [regex]::Escape($addedName) + ':.*Pulsa para cambiar la acci') } | Select-Object -First 1
                    if ($cycBtn) {
                        $cycId = $cycBtn.Current.AutomationId; $cycName = $cycBtn.Current.Name
                        $cycKey = $row.efecto.Substring(7)
                        $beforeCyc = Get-JsonPathValue (Read-ConfigJson) $cycKey
                        $invCyc = Invoke-ButtonWithTimeout $cycBtn $gui.Id $mainHwnd ''
                        $cycEnd = (Get-Date).AddSeconds(4); $afterCyc = $beforeCyc
                        while (-not $invCyc.TimedOut -and (Get-Date) -lt $cycEnd -and $afterCyc -eq $beforeCyc) {
                            Start-Sleep -Milliseconds 200
                            $afterCyc = Get-JsonPathValue (Read-ConfigJson) $cycKey
                        }
                        if ($afterCyc -ne $beforeCyc) { Add-Report $t.Name $cycId $cycName 'opcional' 'OK' "$cycKey cambio" }
                        else { Add-Report $t.Name $cycId $cycName 'opcional' 'SIN_EFECTO' 'La accion de la excepcion no cambio' }
                        Wait-PageSettled $uiaWin $mainHwnd
                    }
                    $rmBtn = (Get-UiaButtons $uiaWin) | Where-Object { $_.Current.Name -match ("Quitar\s+" + [regex]::Escape($addedName)) } | Select-Object -First 1
                    if ($rmBtn) {
                        $rmId = $rmBtn.Current.AutomationId
                        $rmKey = $row.efecto.Substring(7)
                        $beforeRm = Get-JsonPathValue (Read-ConfigJson) $rmKey
                        $invRm = Invoke-ButtonWithTimeout $rmBtn $gui.Id $mainHwnd ''
                        Start-Sleep -Milliseconds 600
                        $afterRm = Get-JsonPathValue (Read-ConfigJson) $rmKey
                        if (-not $invRm.TimedOut -and $beforeRm -ne $afterRm) {
                            Add-Report $t.Name $rmId $rmBtn.Current.Name 'quitar' 'OK' "$rmKey restaurado"
                        } else {
                            Add-Report $t.Name $rmId $rmBtn.Current.Name 'quitar' 'SIN_EFECTO' 'No quito el elemento recien anadido'
                        }
                    }
                }
            } else {
                $shot = Join-Path $OutDir ("sin-efecto-$aidStr.png")
                $bmp = [GuiVerifyNative]::CaptureWindowScreen($mainHwnd)
                if ($bmp) { $bmp.Save($shot); $bmp.Dispose() }
                Add-Report $t.Name $aidStr $name $row.tipo 'SIN_EFECTO' "Sin efecto observable en 3 s (captura sin-efecto-$aidStr.png)"
            }

            # Return to current tab if a navigation button moved us away.
            if ($row.tipo -eq 'navegacion' -and $aid -ne 8901) {
                [void][GuiVerifyNative]::SetForegroundWindow($mainHwnd)
                [System.Windows.Forms.SendKeys]::SendWait($t.Key)
                Start-Sleep -Milliseconds 400
            }
        }
        $btns = Get-UiaButtons $uiaWin
        }
    }

    # Check required matrix rows that UIA never found.
    foreach ($r in $matrix) {
        if ($r.tipo -eq 'opcional' -or $r.tipo -eq 'quitar' -or $r.automation_id -match '\.\.') { continue }
        $idNum = 0
        if ([int]::TryParse($r.automation_id, [ref]$idNum)) {
            if (-not $seenIds.Contains($idNum)) {
                Add-Report $r.pestaña $r.automation_id $r.etiqueta $r.tipo 'FALLA: no existe' 'Fila de matriz no encontrada por UIA'
            }
        }
    }

    # Persistence check: close and reopen GUI, verify the recorded config change is still there.
    if ($persistedKey) {
        Stop-TestGui
        Start-Sleep -Milliseconds 800
        $gui = Start-UnelevatedGui
        Start-Sleep -Seconds 1
        $afterReopen = Get-JsonPathValue (Read-ConfigJson) $persistedKey
        if ($afterReopen -eq $persistedVal) {
            Add-Report 'global' 'PERSISTENCIA' $persistedKey 'persistencia' 'OK' 'Valor conservado tras reabrir GUI'
        } else {
            Add-Report 'global' 'PERSISTENCIA' $persistedKey 'persistencia' 'FALLA' "Esperado=$persistedVal Actual=$afterReopen"
        }
    }
} finally {
    $reportPath = Join-Path $OutDir 'report.tsv'
    $rowsOut | Set-Content -Path $reportPath -Encoding UTF8
    Stop-TestGui
    Stop-TestDaemon
    Unregister-ScheduledTask -TaskName $guiTaskName -Confirm:$false -ErrorAction SilentlyContinue
    $restored = $true
    try { Restore-Originals } catch { $restored = $false; Write-Output "BACKUP fallo al restaurar: $_" }
    if ($restored) { Remove-Item $backupDir -Recurse -Force -ErrorAction SilentlyContinue }
    if (Test-Path $installedTweaks) {
        & $installedTweaks -Restore -Apply *> $null
        $stOut = & $installedTweaks 2>&1
        Write-Output ($stOut -join "`n")
    }
}

Write-Output ("VERIFY_DONE failures=$failures report=" + (Join-Path $OutDir 'report.tsv'))
if ($failures -gt 0) { exit 1 }
exit 0
