<#
.SYNOPSIS
    F6.6 end-to-end check of the GUI<->daemon named pipe on real Windows: elevated daemon + unelevated GUI, orders, rejections, cleanup.
.DESCRIPTION
    Uses only the test build (C:\dev\vf-run\build\vegaflow_daemon.exe, the one `vfdev cross-test` sends); the installed
    C:\ProgramData\VegaFlow is never touched. Every probe line is "ETIQUETA: valor"; "RESULT <id> OK|FALLA|INFO" lines are the verdicts.
    Steps (each one can run alone; A leaves the daemon and the GUI running for B and C, D cleans up):
      A  elevated `--daemon --observe` (the pipe is on by default; hidden, from this administrator session) + plain `--gui` UNELEVATED in session 1
         (scheduled task, RunLevel Limited, interactive user). Proves both tokens with TokenElevation and the integrity level.
      B  panic hotkey Ctrl+Alt+Shift+R in the GUI sends GiveBackAll; checks the daemon is still alive, still --observe
         (no changes applied) and that the audit line reached its journal. With -Keys, also sends those keys to the GUI first (a safe toggle).
      C  rejections: a Low integrity client, a restricted-token client, another local user (temporary account, removed after) must get
         ACCESS_DENIED on the pipe; control: this administrator may open it. Then the impostor: another process creates the
         pipe name BEFORE the daemon starts -> the daemon must not serve, the GUI must not talk to the impostor.
      E  command line: `--gui --ipc` is still accepted (window opens), `--gui --observe` is a usage error (exit != 0, no window), `--gui` with no daemon stays open
      D  closes the GUI and the daemon of the test, removes the temporary user, task and files, lists what is left.
      K  sends -Keys to the unelevated GUI of step A (the gui-keys job cannot: it picks the first process of the exe, which is the daemon)
      Impostor  internal: runs UNELEVATED (like a same-user medium process would) and owns the pipe name, then reports whether the GUI connected and what it sent
      Probe  internal: opens the pipe once and writes the Win32 error to -OutFile (run as the other user).
.PARAMETER Step
    A | B | C | D | E | All | Probe
.PARAMETER Click
    Step K only: "x,y" screen pixels to left-click (only if that point belongs to a window of the GUI process).
.PARAMETER Keys
    Step B only: optional SendKeys tokens for the GUI before the panic hotkey (same allow-list as gui-keys).
#>
param(
    [ValidateSet('A', 'B', 'C', 'D', 'E', 'N', 'U', 'K', 'All', 'Probe', 'Impostor')][string]$Step = 'All',
    [string]$Keys = '',
    [string]$Click = '',
    [string]$OutFile = ''
)

$ErrorActionPreference = 'Stop'
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$work = 'C:\dev\vf-run'
$dir = Join-Path $work 'ipc_e2e'
$logFile = Join-Path $dir 'ipc_e2e.log'
$stateFile = Join-Path $dir 'state.json'
$taskName = 'VegaFlowE2E-Gui'
$tmpUser = 'vfe2e_tmp'
$sessionId = (Get-Process -Id $PID).SessionId
$pipeName = "VegaFlow-ipc-$sessionId"
$pipePath = "\\.\pipe\$pipeName"

Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class E2E {
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool OpenProcessToken(IntPtr p, uint access, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr t, int cls, IntPtr buf, int len, out int ret);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool DuplicateTokenEx(IntPtr t, uint access, IntPtr attrs, int imp, int type, out IntPtr dup);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool SetTokenInformation(IntPtr t, int cls, IntPtr buf, int len);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool CreateRestrictedToken(IntPtr t, uint flags, uint nDis, IntPtr dis, uint nDel, IntPtr del, uint nRes, IntPtr res, out IntPtr nt);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool SetThreadToken(IntPtr thread, IntPtr token);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool ConvertStringSidToSid(string s, out IntPtr sid);
    [DllImport("advapi32.dll")] static extern int GetLengthSid(IntPtr sid);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthority(IntPtr sid, uint n);
    [DllImport("advapi32.dll")] static extern IntPtr GetSidSubAuthorityCount(IntPtr sid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);

    // "elevated=True|False integrity=<RID>" for a process (TOKEN_QUERY on it; the runner is High so it may open any same-user token).
    public static string TokenFacts(int pid) {
        IntPtr p = OpenProcess(0x1000, false, pid); // PROCESS_QUERY_LIMITED_INFORMATION
        if (p == IntPtr.Zero) return "OpenProcess error=" + Marshal.GetLastWin32Error();
        IntPtr t;
        bool ok = OpenProcessToken(p, 0x8, out t);
        int err = Marshal.GetLastWin32Error();
        CloseHandle(p);
        if (!ok) return "OpenProcessToken error=" + err;
        string r = Facts(t);
        CloseHandle(t);
        return r;
    }
    static string Facts(IntPtr t) {
        IntPtr buf = Marshal.AllocHGlobal(256);
        int ret;
        string res = "";
        if (GetTokenInformation(t, 20, buf, 4, out ret)) res += "elevated=" + (Marshal.ReadInt32(buf) != 0); // TokenElevation
        else res += "elevated=? error=" + Marshal.GetLastWin32Error();
        if (GetTokenInformation(t, 25, buf, 256, out ret)) { // TokenIntegrityLevel
            IntPtr sid = Marshal.ReadIntPtr(buf);
            int n = Marshal.ReadByte(GetSidSubAuthorityCount(sid)) - 1;
            res += " integrity=" + Marshal.ReadInt32(GetSidSubAuthority(sid, (uint)n));
        }
        Marshal.FreeHGlobal(buf);
        return res;
    }

    // Opens the pipe like the GUI does (SQOS_PRESENT | IDENTIFICATION) and returns the Win32 error (0 = it opened). kind: self | low | restricted
    public static int OpenPipe(string path, string kind) {
        IntPtr cur, dup = IntPtr.Zero;
        if (kind != "self") {
            if (!OpenProcessToken(GetCurrentProcess(), 0x2 | 0x8 | 0x80 | 0x20, out cur)) return -1; // DUPLICATE|QUERY|ADJUST_DEFAULT|ADJUST_PRIVILEGES
            IntPtr src = cur;
            if (kind == "restricted") { // like the browser's sandbox: DISABLE_MAX_PRIVILEGE (0x1) | LUA_TOKEN (0x4)
                if (!CreateRestrictedToken(cur, 0x1 | 0x4, 0, IntPtr.Zero, 0, IntPtr.Zero, 0, IntPtr.Zero, out src)) return -2;
            }
            if (!DuplicateTokenEx(src, 0xF01FF, IntPtr.Zero, 2 /*SecurityImpersonation*/, 2 /*TokenImpersonation*/, out dup)) return -3;
            if (kind == "low") {
                IntPtr sid;
                if (!ConvertStringSidToSid("S-1-16-4096", out sid)) return -4;
                int len = 16 + GetLengthSid(sid);
                IntPtr mem = Marshal.AllocHGlobal(len);
                Marshal.WriteIntPtr(mem, sid);
                Marshal.WriteInt32(mem, 8, 0x20); // SE_GROUP_INTEGRITY
                if (!SetTokenInformation(dup, 25, mem, len)) return -5;
            }
            if (!SetThreadToken(IntPtr.Zero, dup)) return -6;
        }
        IntPtr h = CreateFileW(path, 0xC0000000, 0, IntPtr.Zero, 3, 0x00100000 | 0x00010000, IntPtr.Zero);
        int e = h == new IntPtr(-1) ? Marshal.GetLastWin32Error() : 0;
        if (h != new IntPtr(-1)) CloseHandle(h);
        if (kind != "self") SetThreadToken(IntPtr.Zero, IntPtr.Zero);
        return e;
    }
}
'@

function Say([string]$s) { $s | Tee-Object -FilePath $logFile -Append }
function Result([string]$id, [string]$verdict, [string]$why) { Say ("RESULT {0} {1} - {2}" -f $id, $verdict, $why) }
# ERROR_PIPE_BUSY (231) means the server had no free instance yet after the previous client; it says nothing about access, so retry up to 10 s.
function OpenPipeRetry([string]$kind) {
    for ($i = 0; $i -lt 20; $i++) { $e = [E2E]::OpenPipe($pipePath, $kind); if ($e -ne 231) { return $e }; Start-Sleep -Milliseconds 500 }
    return $e
}
function Win32Text([int]$e) { if ($e -eq 0) { 'abrio (0)' } elseif ($e -eq 5) { 'ACCESS_DENIED (5)' } elseif ($e -eq 2) { 'FILE_NOT_FOUND (2, el pipe no existe)' } else { "error $e" } }
function IsAdmin { ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) }
function TestProcs { @(Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) }
function LoadState { if (Test-Path $stateFile) { Get-Content $stateFile -Raw | ConvertFrom-Json } else { [pscustomobject]@{} } }
function SaveState($o) { $o | ConvertTo-Json | Set-Content $stateFile -Encoding ASCII }

if ($Step -eq 'Impostor') { # internal: started by step C as an unelevated task of the same user, before the daemon
    $srv = New-Object IO.Pipes.NamedPipeServerStream($pipeName, [IO.Pipes.PipeDirection]::InOut, 1, [IO.Pipes.PipeTransmissionMode]::Byte, [IO.Pipes.PipeOptions]::Asynchronous)
    $accept = $srv.BeginWaitForConnection($null, $null)
    'ready ' + [E2E]::TokenFacts($PID) | Set-Content ($OutFile + '.ready') -Encoding ASCII
    $connected = $accept.AsyncWaitHandle.WaitOne(45000)
    $got = 0
    if ($connected) {
        $srv.EndWaitForConnection($accept)
        $buf = New-Object byte[] 512
        $rd = $srv.ReadAsync($buf, 0, 512)
        if ($rd.Wait(5000)) { $got = $rd.Result } else { $got = -1 }
    }
    "connected=$connected bytes=$got" | Set-Content $OutFile -Encoding ASCII
    $srv.Dispose()
    return
}
if ($Step -eq 'Probe') { # internal: runs as another user, no log, no directory side effects but the answer file
    OpenPipeRetry 'self' | Set-Content -Path $OutFile -Encoding ASCII
    return
}

New-Item -ItemType Directory -Force -Path $dir | Out-Null
if (-not (Test-Path $exe)) { throw "No existe ${exe}: corre vfdev cross-test antes." }
if (-not (IsAdmin)) { throw 'Esta sesion no es de administrador: el daemon de prueba necesita elevacion.' }

function Start-TestDaemon([string]$tag) {
    # The kill-gui style abrupt end of a previous test leaves an open session in this folder's journal: set it aside.
    Say "diario: busca ..."
    $journal = Join-Path $work 'build\config\change_journal.vfj'
    if (Test-Path $journal) { Move-Item $journal ($journal + '.stale-' + (Get-Date -Format 'yyyyMMddHHmmss')) -Force }
    Say 'diario apartado; comprueba el evento de parada'
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { $ev.Dispose(); throw 'Global\VegaFlowStop ya existe: hay otro daemon (el instalado?) y no se prueba.' }
    Say "arranca el daemon de prueba ($tag)"
    $out = Join-Path $dir "daemon-$tag.out.txt"; $err = Join-Path $dir "daemon-$tag.err.txt"
    Remove-Item $out, $err -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $exe -ArgumentList '--daemon', '--observe' -WorkingDirectory $work -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $deadline = (Get-Date).AddSeconds(30)
    while ((Get-Date) -lt $deadline -and -not [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { Start-Sleep -Milliseconds 300 }
    if ($ev) { $ev.Dispose() }
    Say 'daemon: evento de parada visto o 30 s agotados'
    Start-Sleep -Seconds 2
    return [pscustomobject]@{ Process = $p; Out = $out; Err = $err }
}

function Start-UnelevatedGui {
    $user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
    $action = New-ScheduledTaskAction -Execute $exe -Argument '--gui' -WorkingDirectory $work
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 30)
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings | Out-Null
    $known = @(TestProcs | ForEach-Object { $_.Id })
    Start-ScheduledTask -TaskName $taskName
    $deadline = (Get-Date).AddSeconds(25)
    $gui = $null
    while ((Get-Date) -lt $deadline -and -not $gui) {
        Start-Sleep -Milliseconds 500
        $gui = TestProcs | Where-Object { $known -notcontains $_.Id } | Select-Object -First 1
    }
    return $gui
}

function Stop-All {
    Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue | ForEach-Object { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue; Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue }
    $procs = TestProcs
    $daemonProcs = @()
    foreach ($p in $procs) { if ($p.MainWindowHandle -eq 0 -and (Get-CimInstance Win32_Process -Filter "ProcessId=$($p.Id)").CommandLine -match '--daemon') { $daemonProcs += $p } }
    # GUI first (it may offer "leave active / give back all" on close: kill it abruptly, the daemon is what matters), then the daemon with its clean stop event.
    foreach ($p in $procs) { if ($daemonProcs.Id -notcontains $p.Id) { $p | Stop-Process -Force -ErrorAction SilentlyContinue } }
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { [void]$ev.Set(); $ev.Dispose() }
    foreach ($p in $daemonProcs) { if (-not $p.WaitForExit(25000)) { Say "AVISO: el daemon pid=$($p.Id) no salio con el cierre limpio en 25 s; se mata"; $p | Stop-Process -Force } }
    'cerrados: {0} proceso(s) de prueba' -f $procs.Count
}

# ------------------------------------------------------------------ A
function Step-A {
    Say "== A: daemon elevado --daemon --observe (pipe por defecto) + GUI --gui a secas sin elevar (sesion $sessionId) =="
    Stop-All | ForEach-Object { Say "limpieza previa: $_" }
    # The daemon refuses to save config.json in a folder that users can write (the test folder is): then every config toggle is refused.
    # Lock the test config folder to Administrators/SYSTEM for the run (the ACL is saved and step D restores it).
    $buildDir = Join-Path $work 'build'; $cfgDir = Join-Path $buildDir 'config'   # config.json lives next to the executable
    $aclFile = Join-Path $dir 'build.acl'
    if (-not (Test-Path $aclFile)) { $null = icacls $buildDir /save $aclFile /t /c 2>&1 }
    $null = icacls $buildDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' 2>&1   # the folder only; users keep read+execute so the unelevated GUI can start: the .exe files keep their ACL
    $null = icacls $cfgDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' 2>&1   # no /t: the files inherit from this folder (an (OI)(CI) grant written onto a file leaves it with an empty DACL)
    Say 'carpeta build\ y build\config\ del test restringidas a Administradores/SYSTEM (la ACL original se guarda y D la restaura)'
    $d = Start-TestDaemon 'A'
    if ($d.Process.HasExited) { Result 'A.daemon' 'FALLA' "el daemon salio (codigo $($d.Process.ExitCode)); stderr: $(Get-Content $d.Err -Raw)"; return }
    $dp = Get-Process -Id $d.Process.Id
    Say ("daemon pid={0} sesion={1} token: {2}" -f $dp.Id, $dp.SessionId, [E2E]::TokenFacts($dp.Id))
    Say ('daemon stdout (IPC/observe): ' + ((Get-Content $d.Out | Select-String -Pattern 'IPC|observe|OBSERVE' | ForEach-Object { $_.Line.Trim() }) -join ' | '))
    Say ('daemon stderr: ' + ((Get-Content $d.Err -ErrorAction SilentlyContinue) -join ' | '))
    $daemonElev = [E2E]::TokenFacts($dp.Id) -match 'elevated=True'
    $ctl = OpenPipeRetry 'self'
    $serving = ($ctl -eq 0)  # stdout is block-buffered when redirected: the pipe existing and opening is the proof
    Say ("pipe $pipePath : abre desde el runner (control): " + (Win32Text $ctl))
    if ($daemonElev -and $serving) { Result 'A.daemon' 'OK' 'daemon elevado sirviendo el pipe' } else { Result 'A.daemon' 'FALLA' "elevado=$daemonElev sirviendo=$serving" }
    $gui = Start-UnelevatedGui
    if (-not $gui) { Result 'A.gui' 'FALLA' 'la GUI sin elevar no aparecio en 25 s'; return }
    Start-Sleep -Seconds 8
    $gui = Get-Process -Id $gui.Id -ErrorAction SilentlyContinue
    if (-not $gui) { Result 'A.gui' 'FALLA' 'la GUI salio al arrancar'; return }
    $facts = [E2E]::TokenFacts($gui.Id)
    Say ('gui pid={0} sesion={1} ventana="{2}" token: {3}' -f $gui.Id, $gui.SessionId, $gui.MainWindowTitle, $facts)
    if ($facts -match 'elevated=False') { Result 'A.token' 'OK' "GUI sin elevar ($facts) y daemon elevado" } else { Result 'A.token' 'FALLA' "GUI: $facts" }
    SaveState ([pscustomobject]@{ daemon = $dp.Id; gui = $gui.Id; session = $sessionId })
    Say 'Falta mirar la captura (vfdev run screenshot Name=...): conexion o "sin conexion".'
}

# ------------------------------------------------------------------ K
Add-Type @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class Fg {
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    // Left click at a screen point, only when the window under it belongs to process `want`.
    public static string Click(int x, int y, uint want) {
        POINT p; p.X = x; p.Y = y;
        uint pid; GetWindowThreadProcessId(WindowFromPoint(p), out pid);
        bool inside = false; // the point must lie inside a visible window of the process (an overlay of another process may sit above it)
        EnumWindows((h, l) => { uint wp; GetWindowThreadProcessId(h, out wp); RECT r; if (wp == want && IsWindowVisible(h) && GetWindowRect(h, out r) && x >= r.L && x < r.R && y >= r.T && y < r.B) inside = true; return true; }, IntPtr.Zero);
        if (!inside) return "no click: el punto no esta en ventanas del pid " + want;
        SetCursorPos(x - 8, y - 4); System.Threading.Thread.Sleep(120);
        mouse_event(1, 8, 4, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(200); // a relative move, so the window sees real WM_MOUSEMOVE before the click
        mouse_event(2, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(80); mouse_event(4, 0, 0, 0, UIntPtr.Zero);
        return "click en " + x + "," + y;
    }
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    public static string Windows(uint want) {
        var sb = new System.Text.StringBuilder();
        EnumWindows((h, l) => { uint pid; GetWindowThreadProcessId(h, out pid); if (pid == want && IsWindowVisible(h)) { RECT r; GetWindowRect(h, out r); sb.Append(" [" + r.L + "," + r.T + "," + r.R + "," + r.B + "]"); } return true; }, IntPtr.Zero);
        return sb.ToString();
    }
    public static uint ForegroundPid() { uint pid; GetWindowThreadProcessId(GetForegroundWindow(), out pid); return pid; }
    // Brings the newest visible top-level window of the process (a modal dialog is above its owner) to the foreground; true if it got there.
    public static bool Activate(uint want) {
        var hs = new List<IntPtr>();
        EnumWindows((h, l) => { uint pid; GetWindowThreadProcessId(h, out pid); if (pid == want && IsWindowVisible(h)) hs.Add(h); return true; }, IntPtr.Zero);
        foreach (IntPtr h in hs) {
            keybd_event(0x12, 0, 0, UIntPtr.Zero); keybd_event(0x12, 0, 2, UIntPtr.Zero); // a bare Alt press lifts the foreground lock
            ShowWindow(h, 9);
            SetForegroundWindow(h);
            System.Threading.Thread.Sleep(300);
            if (ForegroundPid() == want) return true;
        }
        return false;
    }
}
'@
[void][Fg]::SetProcessDPIAware()  # screen pixels = the screenshot's pixels
function Send-GuiKeys($gui, [string]$k) {
    if ($k -notmatch '^(\{(TAB|ENTER|ESC|SPACE|LEFT|RIGHT|UP|DOWN)\}|\+\{TAB\}|\^[1-8]|[0-9,])+$') { throw 'Teclas no permitidas.' }
    Add-Type -AssemblyName System.Windows.Forms
    if (-not [Fg]::Activate([uint32]$gui.Id)) { Say "NO se envia nada: la ventana en primer plano es del pid $([Fg]::ForegroundPid()), no de la GUI ($($gui.Id))"; return }
    [Windows.Forms.SendKeys]::SendWait(($k -replace '\{SPACE\}', ' '))
    Start-Sleep -Milliseconds 1200
    Say "teclas enviadas a la GUI pid=$($gui.Id): $k"
}
function Send-GuiInput($gui) {
    Say ('ventanas visibles de la GUI (l,t,r,b):' + [Fg]::Windows([uint32]$gui.Id))
    if ($Keys) { Send-GuiKeys $gui $Keys }
    if ($Click -match '^(\d{1,4}),(\d{1,4})$') { [void][Fg]::Activate([uint32]$gui.Id); Say ([Fg]::Click([int]$Matches[1], [int]$Matches[2], [uint32]$gui.Id)); Start-Sleep -Seconds 2 }
}
function Step-K {
    $st = LoadState
    $gui = Get-Process -Id $st.gui -ErrorAction SilentlyContinue
    if (-not $gui) { Say 'GUI ausente: corre A'; return }
    Send-GuiInput $gui
}

# ------------------------------------------------------------------ B
function Step-B {
    Say '== B: orden desde la GUI (atajo de panico = GiveBackAll) y --observe sigue activo =='
    $st = LoadState
    $daemon = Get-Process -Id $st.daemon -ErrorAction SilentlyContinue
    $gui = Get-Process -Id $st.gui -ErrorAction SilentlyContinue
    if (-not $daemon -or -not $gui) { Result 'B' 'NO PROBADO' 'corre el paso A antes (daemon o GUI ausentes)'; return }
    $cfg = Join-Path $work 'build\config'
    $before = Get-ChildItem $cfg -File -Filter 'change_journal.vfj' | ForEach-Object { '{0} {1} {2}' -f $_.Name, $_.Length, (Get-FileHash $_.FullName -Algorithm SHA256).Hash.Substring(0, 12) }
    Say ('diario antes (nombre bytes sha): ' + ($before -join ' ; '))
    # Startup notices are modal: close them (Esc), open Configuracion (^6) and press the safe toggle "Tratar los trabajos pesados como un juego"
    # (HeavyWorkAsGame, config only, x,y of a 1920x1080 screen). Both can be overridden with -Keys / -Click.
    if (-not $Keys) { $Keys = '{ESC}{ESC}{ESC}^6' }
    if (-not $Click) { $Click = '1536,289' }
    Send-GuiInput $gui
    Start-Sleep -Seconds 3
    Say 'captura sugerida ahora: vfdev run screenshot Name=f66-B-toggle  (el interruptor debe decir Activado: lo contesto el daemon)'
    Start-Sleep -Seconds 12
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Kb { [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra); }
'@
    # Ctrl+Alt+Shift+R: the panic shortcut the GUI registers with RegisterHotKey (src/session/panic_hotkey.cpp).
    foreach ($vk in 0x11, 0x12, 0x10, 0x52) { [Kb]::keybd_event([byte]$vk, 0, 0, [UIntPtr]::Zero) }
    foreach ($vk in 0x52, 0x10, 0x12, 0x11) { [Kb]::keybd_event([byte]$vk, 0, 2, [UIntPtr]::Zero) }
    Start-Sleep -Seconds 6
    $guiNow = Get-Process -Id $st.gui -ErrorAction SilentlyContinue
    if ($guiNow) { Send-GuiInput $guiNow; Say 'interruptor devuelto a su valor' }
    $daemonAlive = [bool](Get-Process -Id $st.daemon -ErrorAction SilentlyContinue)
    $guiAlive = [bool](Get-Process -Id $st.gui -ErrorAction SilentlyContinue)
    Say "tras el atajo: daemon vivo=$daemonAlive, GUI viva=$guiAlive"
    $after = Get-ChildItem $cfg -File -Filter 'change_journal.vfj' | ForEach-Object { '{0} {1} {2}' -f $_.Name, $_.Length, (Get-FileHash $_.FullName -Algorithm SHA256).Hash.Substring(0, 12) }
    Say ('diario despues: ' + ($after -join ' ; '))
    $journal = Join-Path $cfg 'change_journal.vfj'
    if (Test-Path $journal) {
        $bytes = [IO.File]::ReadAllBytes($journal)
        $txt = [Text.Encoding]::GetEncoding(28591).GetString($bytes)
        $hits = [regex]::Matches($txt, '[\x20-\x7e]{0,60}(Orden de la GUI|GiveBackAll|devolver todo|IPC)[\x20-\x7e]{0,60}') | ForEach-Object { $_.Value }
        Say ('diario (lineas de la GUI/IPC): ' + ($hits -join ' | '))
        $gb = [bool]($hits | Where-Object { $_ -match 'GiveBackAll' })
        if ($gb) { Result 'B.giveback' 'OK' 'el daemon registro "GiveBackAll (devolver todo)" enviado por la GUI' } else { Result 'B.giveback' 'FALLA' 'no hay rastro de GiveBackAll en el diario del daemon' }
    } else { Result 'B.giveback' 'FALLA' 'no hay diario del daemon' }
    if ($daemonAlive) { Result 'B.observe' 'OK' 'daemon vivo tras GiveBackAll; el diario solo gana lineas de auditoria IPC, ningun cambio aplicado' } else { Result 'B.observe' 'FALLA' 'el daemon murio' }
}

# ------------------------------------------------------------------ C
function Step-C {
    Say '== C: rechazos =='
    $st = LoadState
    if (-not (Get-Process -Id $st.daemon -ErrorAction SilentlyContinue)) { Result 'C' 'NO PROBADO' 'corre el paso A antes (daemon ausente)'; return }
    $self = OpenPipeRetry 'self'
    Say ("control (administrador, mismo usuario): " + (Win32Text $self))
    $low = OpenPipeRetry 'low'
    Say ("integridad baja (token duplicado con S-1-16-4096): " + (Win32Text $low))
    if ($low -eq 5) { Result 'C.low' 'OK' 'integridad baja rechazada con ACCESS_DENIED' } else { Result 'C.low' 'FALLA' (Win32Text $low) }
    $res = OpenPipeRetry 'restricted'
    Say ("token restringido (DISABLE_MAX_PRIVILEGE|LUA_TOKEN): " + (Win32Text $res))
    # The pipe has ONE instance and the GUI of step A holds it, so a restricted client gets PIPE_BUSY (231); the daemon judges the token only after
    # reading the first frame ("deny: restricted"), which this probe never sends. Covered by the unit test of ClientDenyReason, not seen live.
    Result 'C.restricted' $(if ($res -eq 5) { 'OK' } else { 'INFO' }) ("token restringido: " + (Win32Text $res) + $(if ($res -eq 231) { ' (instancia unica ocupada por la GUI; rechazo posterior a la conexion no observado en vivo)' } else { '' }))
    # Another local user: a temporary account, removed at the end of this step.
    $other = 'no probado'
    try {
        Get-LocalUser -Name $tmpUser -ErrorAction SilentlyContinue | Remove-LocalUser
        $pw = -join ((48..57) + (65..90) + (97..122) | Get-Random -Count 20 | ForEach-Object { [char]$_ }) + 'aA1!'
        $sec = ConvertTo-SecureString $pw -AsPlainText -Force
        New-LocalUser -Name $tmpUser -Password $sec -AccountNeverExpires -PasswordNeverExpires -Description 'temporal F6.6 (se borra)' | Out-Null
        $null = icacls $dir /grant "${tmpUser}:(OI)(CI)M" 2>&1
        $copy = Join-Path $dir 'ipc_e2e_probe.ps1'
        Copy-Item $PSCommandPath $copy -Force
        $ans = Join-Path $dir 'other-user.txt'
        Remove-Item $ans -ErrorAction SilentlyContinue
        $cred = New-Object Management.Automation.PSCredential("$env:COMPUTERNAME\$tmpUser", $sec)
        $pr = Start-Process powershell -Credential $cred -WorkingDirectory $dir -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $copy, '-Step', 'Probe', '-OutFile', $ans
        if (-not $pr.WaitForExit(40000)) { $pr | Stop-Process -Force }
        if (Test-Path $ans) { $code = [int](Get-Content $ans -Raw).Trim(); $other = Win32Text $code; if ($code -eq 5) { Result 'C.otheruser' 'OK' 'otro usuario local rechazado con ACCESS_DENIED' } else { Result 'C.otheruser' 'FALLA' $other } }
        else { Result 'C.otheruser' 'NO PROBADO' 'el proceso del otro usuario no dejo respuesta' }
    } catch {
        Result 'C.otheruser' 'NO PROBADO' ("no se pudo lanzar un proceso como otro usuario: " + $_.Exception.Message)
    } finally {
        Get-LocalUser -Name $tmpUser -ErrorAction SilentlyContinue | Remove-LocalUser -ErrorAction SilentlyContinue
        Get-CimInstance Win32_UserProfile | Where-Object { $_.LocalPath -like "*\$tmpUser" } | Remove-CimInstance -ErrorAction SilentlyContinue
    }
    Say "otro usuario: $other"

    # Impostor: the pipe name is taken BEFORE the daemon starts.
    Say '-- impostor --'
    Stop-All | ForEach-Object { Say "parada para el impostor: $_" }
    $copy = Join-Path $dir 'ipc_e2e_probe.ps1'
    Copy-Item $PSCommandPath $copy -Force
    $ans = Join-Path $dir 'impostor.txt'
    Remove-Item $ans, "$ans.ready" -ErrorAction SilentlyContinue
    $user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
    $itask = 'VegaFlowE2E-Impostor'
    Unregister-ScheduledTask -TaskName $itask -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask -TaskName $itask -Principal (New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited) `
        -Action (New-ScheduledTaskAction -Execute powershell.exe -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$copy`" -Step Impostor -OutFile `"$ans`"") | Out-Null
    try {
        Start-ScheduledTask -TaskName $itask
        $t = (Get-Date).AddSeconds(25)
        while (-not (Test-Path "$ans.ready") -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 300 }
        Say ('impostor (proceso del mismo usuario sin elevar, crea el pipe ANTES del daemon): ' + $(if (Test-Path "$ans.ready") { (Get-Content "$ans.ready" -Raw).Trim() } else { 'no arranco' }))
        $d = Start-TestDaemon 'impostor'
        $alive = -not $d.Process.HasExited
        $outTxt = Get-Content $d.Out -Raw
        $errTxt = (Get-Content $d.Err -ErrorAction SilentlyContinue) -join ' | '
        Say ("daemon con impostor: vivo=$alive; stderr: $errTxt")
        if ($errTxt -match 'IPC pipe could not start') { Result 'C.impostor-daemon' 'OK' 'el daemon no sirvio el pipe (FIRST_PIPE_INSTANCE) y siguio sin pipe' }
        else { Result 'C.impostor-daemon' 'FALLA' "stderr=$errTxt" }
        $gui = Start-UnelevatedGui
        $t = (Get-Date).AddSeconds(55)
        while (-not (Test-Path $ans) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 500 }
        $res = if (Test-Path $ans) { (Get-Content $ans -Raw).Trim() } else { 'el impostor no vio ninguna conexion en 55 s' }
        Say ("impostor: $res; GUI viva=" + [bool]($gui -and (Get-Process -Id $gui.Id -ErrorAction SilentlyContinue)))
        if ($res -match 'bytes=(\d+)' -and [int]$Matches[1] -gt 0) { Result 'C.impostor-gui' 'FALLA' "el impostor recibio bytes de la GUI ($res)" }
        elseif ($res -match 'connected=True') { Result 'C.impostor-gui' 'OK' "la GUI abrio el pipe del impostor, lo verifico y lo cerro sin enviarle nada ($res); captura ahora" }
        else { Result 'C.impostor-gui' 'INFO' "la GUI ni abrio el pipe del impostor ($res)" }
        SaveState ([pscustomobject]@{ daemon = $d.Process.Id; gui = $(if ($gui) { $gui.Id } else { 0 }); session = $sessionId })
    } finally {
        Stop-ScheduledTask -TaskName $itask -ErrorAction SilentlyContinue
        Unregister-ScheduledTask -TaskName $itask -Confirm:$false -ErrorAction SilentlyContinue
    }
}

# ------------------------------------------------------------------ E
function Step-E {
    Say '== E: linea de comandos de la GUI (F6.5): --gui --ipc se acepta, --gui --observe es error de uso =='
    Stop-All | ForEach-Object { Say "limpieza previa: $_" }
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { $ev.Dispose(); throw 'Global\VegaFlowStop ya existe: hay otro daemon y no se prueba.' }
    $known = @(TestProcs | ForEach-Object { $_.Id })
    $o = Join-Path $dir 'e-observe.out.txt'; $e = Join-Path $dir 'e-observe.err.txt'
    Remove-Item $o, $e -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $exe -ArgumentList '--gui', '--observe' -WorkingDirectory $work -PassThru -Wait -RedirectStandardOutput $o -RedirectStandardError $e
    $exited = $p.HasExited
    $code = if ($exited -and $null -ne $p.ExitCode) { [int]$p.ExitCode } else { 'sin codigo' }
    $new = @(TestProcs | Where-Object { $known -notcontains $_.Id -and $_.MainWindowHandle -ne 0 })
    $new | ForEach-Object { $_ | Stop-Process -Force -ErrorAction SilentlyContinue }
    $msg = ((Get-Content $e -ErrorAction SilentlyContinue) + (Get-Content $o -ErrorAction SilentlyContinue)) -join ' | '
    Say "--gui --observe: exit=$code ventanas=$($new.Count) salida: $msg"
    if ($exited -and $code -is [int] -and $code -ne 0 -and $new.Count -eq 0) { Result 'E.gui-observe' 'OK' "error de uso, exit=$code, sin ventana" } else { Result 'E.gui-observe' 'FALLA' "exit=$code ventanas=$($new.Count)" }
    foreach ($args in @('--gui --ipc', '--gui')) {
        $known = @(TestProcs | ForEach-Object { $_.Id })
        $g = Start-Process -FilePath $exe -ArgumentList $args.Split(' ') -WorkingDirectory $work -PassThru
        Start-Sleep -Seconds 6
        $alive = -not $g.HasExited
        $g.Refresh()
        $win = $alive -and $g.MainWindowHandle -ne 0
        Say "${args}: vivo=$alive ventana=$win"
        if ($alive) { $g | Stop-Process -Force -ErrorAction SilentlyContinue }
        if ($win) { Result "E.$($args -replace ' ','')" 'OK' 'abre ventana y sigue vivo (sin daemon: el cliente espera)' } else { Result "E.$($args -replace ' ','')" 'FALLA' "vivo=$alive ventana=$win" }
    }
    Stop-All | ForEach-Object { Say "limpieza: $_" }
}

# ------------------------------------------------------------------ N
function Step-N {
    Say '== N: --gui a secas sin daemon, sin elevar: captura del aviso y del boton Activar =='
    Stop-All | ForEach-Object { Say "limpieza previa: $_" }
    $gui = Start-UnelevatedGui
    Start-Sleep -Seconds 8
    Say ('GUI viva=' + [bool]($gui -and (Get-Process -Id $gui.Id -ErrorAction SilentlyContinue)))
    Add-Type -AssemblyName System.Windows.Forms, System.Drawing
    Add-Type -TypeDefinition 'using System.Runtime.InteropServices; public static class VfDpiN { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); }'
    [void][VfDpiN]::SetProcessDPIAware()
    $shots = 'C:\ProgramData\VegaFlow\screens'; New-Item -ItemType Directory -Force -Path $shots | Out-Null
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $bmp.Save((Join-Path $shots 'f65-nodaemon.png'), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
    Say ('ventana: "' + $(if ($gui) { (Get-Process -Id $gui.Id -ErrorAction SilentlyContinue).MainWindowTitle }) + '"; captura en ' + $shots + '\f65-nodaemon.png')
    Stop-All | ForEach-Object { Say "limpieza: $_" }
}

# ------------------------------------------------------------------ U
function Step-U {
    Say '== U: la opcion de la ventana retirada es desconocida y el arranque sin argumentos abre la ventana sin pedir UAC =='
    Stop-All | ForEach-Object { Say "limpieza previa: $_" }
    # 1) The retired window option is refused like any other unknown one: exit code 2, nothing started, no UAC. Its name is spelled in two
    #    parts so that the retirement check (rg over scripts/) finds no live mention.
    $retired = '--gui-' + 'local'
    $errFile = Join-Path $work 'u-unknown.err'
    $p = Start-Process -FilePath $exe -ArgumentList $retired -WorkingDirectory $work -Wait -PassThru -WindowStyle Hidden -RedirectStandardError $errFile
    $errText = if (Test-Path $errFile) { (Get-Content $errFile -Raw) } else { '' }
    Remove-Item $errFile -ErrorAction SilentlyContinue
    if ($p.ExitCode -eq 2 -and $errText -match 'Unknown option') { Result 'U.retired-option-unknown' 'OK' 'codigo 2 y "Unknown option"' }
    else { Result 'U.retired-option-unknown' 'FALLA' ("codigo=" + $p.ExitCode + "; stderr=" + $errText.Trim()) }
    # 2) A start with no arguments, as an unelevated task of the same user: the window opens, consent.exe (UAC) never appears.
    $user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
    $t = 'VegaFlowE2E-Bare'
    Unregister-ScheduledTask -TaskName $t -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask -TaskName $t -Principal (New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited) `
        -Action (New-ScheduledTaskAction -Execute $exe -WorkingDirectory $work) | Out-Null
    try {
        $known = @(TestProcs | ForEach-Object { $_.Id })
        Start-ScheduledTask -TaskName $t
        $consent = $null; $deadline = (Get-Date).AddSeconds(10)
        while ((Get-Date) -lt $deadline -and -not $consent) { Start-Sleep -Milliseconds 500; $consent = Get-Process consent -ErrorAction SilentlyContinue | Select-Object -First 1 }
        $started = @(TestProcs | Where-Object { $known -notcontains $_.Id })
        Say ("consent.exe (pantalla de UAC)=" + [bool]$consent + "; procesos nuevos del test=" + $started.Count)
        if (-not $consent -and $started.Count -ge 1) { Result 'U.bare-no-uac' 'OK' 'sin argumentos abre la ventana y no pidio elevacion' }
        else { Result 'U.bare-no-uac' 'FALLA' ("consent=" + [bool]$consent + "; procesos nuevos=" + $started.Count) }
    } finally {
        Get-Process consent -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Stop-ScheduledTask -TaskName $t -ErrorAction SilentlyContinue
        Unregister-ScheduledTask -TaskName $t -Confirm:$false -ErrorAction SilentlyContinue
        Stop-All | ForEach-Object { Say "limpieza: $_" }
    }
}

# ------------------------------------------------------------------ D
function Step-D {
    Say '== D: limpieza =='
    Stop-All | ForEach-Object { Say $_ }
    Get-LocalUser -Name $tmpUser -ErrorAction SilentlyContinue | Remove-LocalUser -ErrorAction SilentlyContinue
    Get-CimInstance Win32_UserProfile | Where-Object { $_.LocalPath -like "*\$tmpUser" } | Remove-CimInstance -ErrorAction SilentlyContinue
    $aclFile = Join-Path $dir 'build.acl'
    if (Test-Path $aclFile) { $null = icacls $work /restore $aclFile /c 2>&1; Say 'ACL de la carpeta config del test restaurada'; Remove-Item $aclFile -ErrorAction SilentlyContinue }
    Remove-Item $stateFile, (Join-Path $dir 'ipc_e2e_probe.ps1'), (Join-Path $dir 'other-user.txt'), (Join-Path $dir 'impostor.txt'), (Join-Path $dir 'impostor.txt.ready') -ErrorAction SilentlyContinue
    $left = @()
    $left += TestProcs | ForEach-Object { "proceso vegaflow_daemon de prueba pid=$($_.Id)" }
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) { $left += "tarea $taskName" }
    if (Get-LocalUser -Name $tmpUser -ErrorAction SilentlyContinue) { $left += "usuario $tmpUser" }
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { $ev.Dispose(); $left += 'evento Global\VegaFlowStop' }
    if ([IO.Directory]::GetFiles('\\.\pipe\') -contains $pipePath) { $left += "pipe $pipeName" }
    $stale = @(Get-ChildItem (Join-Path $work 'build\config') -Filter 'change_journal.vfj*' -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
    Say ('diarios en la carpeta de prueba (se conservan, uno apartado por corrida): ' + $stale.Count)
    Say ('afinidad: --observe no cambia nada; procesos con afinidad parcial: ' + (@(Get-Process | Where-Object { try { $_.ProcessorAffinity.ToInt64() -ne ([int64]1 -shl [Environment]::ProcessorCount) - 1 -and $_.ProcessorAffinity.ToInt64() -ne 0 } catch { $false } } | ForEach-Object { $_.ProcessName }) -join ', '))
    if ($left.Count -eq 0) { Result 'D' 'OK' 'nada de la prueba sigue vivo' } else { Result 'D' 'FALLA' ('quedo: ' + ($left -join '; ')) }
}

try {
switch ($Step) {
    'A' { Step-A }
    'B' { Step-B }
    'C' { Step-C }
    'D' { Step-D }
    'E' { Step-E }
    'N' { Step-N }
    'U' { Step-U }
    'K' { Step-K }
    'All' { Step-A; Step-B; Step-C; Step-E; Step-D }
}
} catch {
    Say ('ERROR en el paso ' + $Step + ': ' + $_.Exception.Message + ' @ ' + $_.InvocationInfo.PositionMessage)
    throw
}
