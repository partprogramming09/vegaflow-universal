<#
.SYNOPSIS
    Amplified attack client for the GUI<->daemon named pipe (protocol v1), second pass (F6). Test build only
    (C:\dev\vf-run\build); never touches C:\ProgramData\VegaFlow.
.DESCRIPTION
    Step Run    (elevated, started by scripts/remote/ipc_attack2.sh): backs up the test config, locks it, optionally
                seeds 255 excluded games or a slow powershell.exe on PATH, starts `--daemon` in REAL mode, launches the
                attacker as an UNELEVATED (RunLevel Limited, medium integrity) task, samples memory/handles, runs the
                phase checks and restores everything.
    Step Client (unelevated, internal): phases Proto, Cap, Slow, Restricted, Life, CtrlC.
    Output: "RESULT <id> <OK|FALLA|INFO> - detail". OK = the daemon behaved as it should; FALLA = a finding.
#>
param(
    [ValidateSet('Run', 'Client')][string]$Step = 'Run',
    [ValidateSet('Proto', 'Cap', 'Slow', 'Restricted', 'Life', 'CtrlC', 'CtrlCSend', 'Lifecycle', 'Mem', 'Purge')][string]$Phase = 'Proto',
    [string]$OutFile = '',
    [int]$DaemonPid = 0,
    [int]$SeedExcluded = 0,
    [switch]$SlowPath,
    [switch]$Observe
)
$ErrorActionPreference = 'Stop'
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$work = 'C:\dev\vf-run'
$dir = Join-Path $work 'ipc_attack2'
$slowbin = Join-Path $work 'slowbin'
$stressDir = Join-Path $env:LOCALAPPDATA 'vf-google-chrome'
$stressPath = Join-Path $stressDir 'chrome.exe'
$sessionId = (Get-Process -Id $PID).SessionId
$pipePath = "\\.\pipe\VegaFlow-ipc-$sessionId"
$logFile = Join-Path $dir "run-$Phase.log"

Add-Type @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;
public class AtkConn : IDisposable {
    public SafeFileHandle H; public FileStream S; public int Err;
    public bool Ok { get { return S != null; } }
    public void Dispose() { try { if (S != null) S.Dispose(); } catch (Exception) { } try { if (H != null) H.Dispose(); } catch (Exception) { } S = null; H = null; }
}
public static class Atk {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint acc, uint share, IntPtr sec, uint disp, uint flags, IntPtr t);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetNamedPipeHandleState(SafeFileHandle h, ref uint mode, IntPtr a, IntPtr b);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern bool WaitNamedPipeW(string n, uint ms);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CancelIoEx(SafeFileHandle h, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern IntPtr CreateNamedPipeW(string n, uint open, uint mode, uint max, uint o, uint i, uint t, IntPtr sa);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);

    // sqos: SECURITY_SQOS_PRESENT|level flags (0x110000 = present|identification); 0 = default impersonation.
    public static AtkConn Open(string path, uint sqos, int waitMs) {
        DateTime end = DateTime.UtcNow.AddMilliseconds(waitMs);
        while (true) {
            SafeFileHandle h = CreateFileW(path, 0xC0000000, 0, IntPtr.Zero, 3, 0x40000000 | sqos, IntPtr.Zero);
            int e = Marshal.GetLastWin32Error();
            if (!h.IsInvalid) {
                uint m = 2; // PIPE_READMODE_MESSAGE
                SetNamedPipeHandleState(h, ref m, IntPtr.Zero, IntPtr.Zero);
                AtkConn c = new AtkConn(); c.H = h; c.S = new FileStream(h, FileAccess.ReadWrite, 1, true); return c;
            }
            if (e == 231 && DateTime.UtcNow < end) { WaitNamedPipeW(path, 100); continue; }
            AtkConn f = new AtkConn(); f.Err = e; return f;
        }
    }
    public static bool Send(AtkConn c, byte[] b, int timeoutMs) {
        try { Task t = c.S.WriteAsync(b, 0, b.Length); if (!t.Wait(timeoutMs)) { CancelIoEx(c.H, IntPtr.Zero); return false; } c.S.Flush(); return true; }
        catch (Exception) { return false; }
    }
    // null = timeout, empty = pipe closed or broken, otherwise one message.
    public static byte[] Recv(AtkConn c, int timeoutMs) {
        byte[] buf = new byte[70000];
        try {
            Task<int> t = c.S.ReadAsync(buf, 0, buf.Length);
            if (!t.Wait(timeoutMs)) { CancelIoEx(c.H, IntPtr.Zero); return null; }
            int n = t.Result; byte[] r = new byte[n]; Array.Copy(buf, r, n); return r;
        } catch (Exception) { return new byte[0]; }
    }
    public static byte[] Frame(ushort op, uint id, byte[] payload, uint magic, ushort ver, long lenOverride) {
        int n = payload == null ? 0 : payload.Length;
        byte[] f = new byte[16 + n];
        BitConverter.GetBytes(magic).CopyTo(f, 0); BitConverter.GetBytes(ver).CopyTo(f, 4); BitConverter.GetBytes(op).CopyTo(f, 6);
        BitConverter.GetBytes(id).CopyTo(f, 8); BitConverter.GetBytes((uint)(lenOverride < 0 ? n : lenOverride)).CopyTo(f, 12);
        if (n > 0) Array.Copy(payload, 0, f, 16, n);
        return f;
    }
    // "ok(body=N)" | "rej:<code>" | "closed" | "timeout" | "garbage(N)"
    public static string Describe(byte[] r) {
        if (r == null) return "timeout";
        if (r.Length == 0) return "closed";
        if (r.Length < 17 || BitConverter.ToUInt32(r, 0) != 0x53524656) return "garbage(" + r.Length + ")";
        if (r[16] == 0) return "ok(body=" + (r.Length - 17) + ")";
        return "rej:" + (r.Length > 17 ? r[17].ToString() : "?");
    }
    public static int TryCreate(string path, uint openMode) {
        IntPtr h = CreateNamedPipeW(path, openMode, 0, 255, 4096, 4096, 0, IntPtr.Zero);
        int e = Marshal.GetLastWin32Error();
        if (h != new IntPtr(-1)) { CloseHandle(h); return 0; }
        return e;
    }
}
public static class VfSec {
    [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CloseHandle(IntPtr h);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool OpenProcessToken(IntPtr p, uint acc, out IntPtr tok);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool CreateRestrictedToken(IntPtr tok, uint flags, uint disable, IntPtr dis, uint del, IntPtr delp, uint restrict, IntPtr rest, out IntPtr newTok);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool ImpersonateLoggedOnUser(IntPtr tok);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool RevertToSelf();
    [StructLayout(LayoutKind.Sequential)] struct SID_AND_ATTRIBUTES { public IntPtr Sid; public uint Attributes; }

    // Opens the pipe and sends one real order while the thread impersonates a CreateRestrictedToken copy of this same
    // user's token (restricted SID list = the user itself, so the pipe DACL is satisfied and only the daemon's check can
    // refuse). Returns the same strings as Atk.Describe plus open/impersonate errors.
    public static string RestrictedRpc(string path, byte[] frame, int waitMs) {
        IntPtr tok = IntPtr.Zero, res = IntPtr.Zero, sidMem = IntPtr.Zero, saMem = IntPtr.Zero;
        try {
            if (!OpenProcessToken(GetCurrentProcess(), 0x000B, out tok)) return "opentoken-" + Marshal.GetLastWin32Error();
            SecurityIdentifier sid = WindowsIdentity.GetCurrent().User;
            byte[] b = new byte[sid.BinaryLength]; sid.GetBinaryForm(b, 0);
            sidMem = Marshal.AllocHGlobal(b.Length); Marshal.Copy(b, 0, sidMem, b.Length);
            SID_AND_ATTRIBUTES sa = new SID_AND_ATTRIBUTES(); sa.Sid = sidMem; sa.Attributes = 0;
            saMem = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(SID_AND_ATTRIBUTES))); Marshal.StructureToPtr(sa, saMem, false);
            if (!CreateRestrictedToken(tok, 0, 0, IntPtr.Zero, 0, IntPtr.Zero, 1, saMem, out res)) return "restrict-" + Marshal.GetLastWin32Error();
            if (!ImpersonateLoggedOnUser(res)) return "impersonate-" + Marshal.GetLastWin32Error();
            AtkConn c = Atk.Open(path, 0x110000, 3000);
            if (!c.Ok) return "open-" + c.Err;
            string r = Atk.Send(c, frame, 5000) ? Atk.Describe(Atk.Recv(c, waitMs)) : "send-failed";
            c.Dispose();
            return r;
        } finally {
            RevertToSelf();
            if (res != IntPtr.Zero) CloseHandle(res);
            if (tok != IntPtr.Zero) CloseHandle(tok);
            if (saMem != IntPtr.Zero) Marshal.FreeHGlobal(saMem);
            if (sidMem != IntPtr.Zero) Marshal.FreeHGlobal(sidMem);
        }
    }
}
public static class VfCpu {
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr OpenProcess(uint acc, bool inherit, uint pid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetProcessDefaultCpuSets(IntPtr h, uint[] ids, uint count, out uint required);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetProcessDefaultCpuSets(IntPtr h, uint[] ids, uint count);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    static IntPtr Open(uint pid) {
        IntPtr h = OpenProcess(0x1400, false, pid);
        if (h == IntPtr.Zero) h = OpenProcess(0x1000, false, pid);
        return h;
    }
    // "none" = no default CPU sets (all processors), a CSV of set ids, or "?" when the process cannot be opened.
    public static string Get(int pid) {
        IntPtr h = Open((uint)pid);
        if (h == IntPtr.Zero) return "?";
        try {
            uint req = 0; uint[] ids = new uint[64];
            if (!GetProcessDefaultCpuSets(h, ids, 64, out req)) {
                if (req == 0 || req > 4096) return "err-" + Marshal.GetLastWin32Error();
                ids = new uint[req];
                if (!GetProcessDefaultCpuSets(h, ids, req, out req)) return "err-" + Marshal.GetLastWin32Error();
            }
            if (req == 0) return "none";
            string s = "";
            for (int i = 0; i < req; i++) s += (i == 0 ? "" : ",") + ids[i];
            return s;
        } finally { CloseHandle(h); }
    }
    public static string Set(int pid, string csv) {
        IntPtr h = Open((uint)pid);
        if (h == IntPtr.Zero) return "open";
        try {
            uint[] ids = new uint[0];
            if (csv != "none" && csv != "?") {
                string[] parts = csv.Split(',');
                ids = new uint[parts.Length];
                for (int i = 0; i < parts.Length; i++) ids[i] = uint.Parse(parts[i]);
            }
            return SetProcessDefaultCpuSets(h, ids, (uint)ids.Length) ? "ok" : "err-" + Marshal.GetLastWin32Error();
        } finally { CloseHandle(h); }
    }
}
public static class VfCtrl {
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool FreeConsole();
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AttachConsole(uint pid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GenerateConsoleCtrlEvent(uint e, uint g);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetConsoleCtrlHandler(IntPtr h, bool add);
    public static void Ignore(bool on) { SetConsoleCtrlHandler(IntPtr.Zero, on); }
    public static string CtrlC(uint pid) {
        FreeConsole();
        if (!AttachConsole(pid)) return "attach-" + Marshal.GetLastWin32Error();
        SetConsoleCtrlHandler(IntPtr.Zero, true);
        bool ok = GenerateConsoleCtrlEvent(0, 0);
        int e = Marshal.GetLastWin32Error();
        Thread.Sleep(300);
        FreeConsole();
        return ok ? "sent" : "send-" + e;
    }
}
'@

function Say([string]$s) { if ($OutFile) { $s | Add-Content -Path $OutFile -Encoding ASCII } else { $s | Tee-Object -FilePath $logFile -Append } }
function Result([string]$id, [string]$verdict, [string]$why) { Say ("RESULT {0} {1} - {2}" -f $id, $verdict, $why) }
function IsAdmin { ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) }
function TestProcs { @(Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) }
function Stat($p) { if (-not $p) { return 'n/a' }; $p.Refresh(); '{0:N1}MB ws, {1:N1}MB private, {2} handles, {3} threads' -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $p.HandleCount, $p.Threads.Count }

# ----------------------------------------------------------------------------------------------- client helpers
$VFRQ = [uint32]0x51524656
function F([int]$op, [byte[]]$payload = $null, [uint32]$id = 1) { , [Atk]::Frame([uint16]$op, $id, $payload, $VFRQ, 1, -1) }
function NameP([string]$s) { $b = [Text.Encoding]::ASCII.GetBytes($s); , ([byte[]](@([byte]$b.Length) + $b)) }
function ExcP([string]$n, [int]$action = 0, [int]$remove = 0) { , ([byte[]](@([byte]$action, [byte]$remove) + (NameP $n))) }
function Rpc($c, [byte[]]$frame, [int]$ms = 6000) { if (-not [Atk]::Send($c, $frame, 5000)) { return 'send-failed' }; [Atk]::Describe([Atk]::Recv($c, $ms)) }
function One([byte[]]$frame, [int]$ms = 6000) {
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    if (-not $c.Ok) { return "open-error-$($c.Err)" }
    $r = Rpc $c $frame $ms
    $c.Dispose()
    $r
}
function Alive { $r = One (F 1); $r -like 'ok*' -or $r -eq 'rej:12' }
function Pretty([string]$r) { $rejName = @{ 1 = 'BadMagic'; 2 = 'UnknownVersion'; 3 = 'UnknownOp'; 4 = 'PayloadTooLarge'; 5 = 'Truncated'; 6 = 'TrailingBytes'; 7 = 'BadEnum'; 8 = 'OutOfRange'; 9 = 'BadName'; 10 = 'TooLong'; 11 = 'Refused'; 12 = 'LimitReached' }; if ($r -match '^rej:(\d+)$') { 'rej:' + $rejName[[int]$Matches[1]] } else { $r } }
function WaitCool([int]$ms = 140) { Start-Sleep -Milliseconds $ms }
function Rep([int]$v, [int]$n) { , ([byte[]](1..$n | ForEach-Object { [byte]$v })) }

function Run-ClientProto {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("client token: " + [Security.Principal.WindowsIdentity]::GetCurrent().Name + " elevated=" + (IsAdmin))
    Say ("daemon baseline: " + (Stat $dp))
    $r = One (F 1)
    if ($r -like 'ok*') { Result 'A1.baseline' 'OK' "GetStatus -> $r" } else { Result 'A1.baseline' 'FALLA' "GetStatus -> $r" }

    # split header: two messages of 8 bytes each, then a good frame
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    $f = [byte[]](F 1)
    $s1 = [Atk]::Send($c, [byte[]]$f[0..7], 2000); Start-Sleep -Milliseconds 300
    $s2 = [Atk]::Send($c, [byte[]]$f[8..15], 2000)
    $r1 = Pretty ([Atk]::Describe([Atk]::Recv($c, 3000)))
    $r2 = Pretty ([Atk]::Describe([Atk]::Recv($c, 3000)))
    $r3 = Pretty (Rpc $c (F 1))
    Say "  split header -> $r1 / $r2, then valid -> $r3"
    $c.Dispose()
    if ($s1 -and $s2 -and $r1 -like 'rej:*' -and $r2 -like 'rej:*' -and $r3 -like 'ok*') { Result 'A2.split-frame' 'OK' "a frame split in two writes is Truncated twice and a later valid frame is served" }
    else { Result 'A2.split-frame' 'FALLA' "sent=$s1/$s2 answers=$r1/$r2 valid=$r3" }

    # three invalid in a row cuts; reconnect and serve
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    for ($i = 0; $i -lt 3; $i++) { [void][Atk]::Send($c, [byte[]][Atk]::Frame(1, ($i + 1), $null, 1, 1, -1), 2000) }
    Start-Sleep -Milliseconds 500
    $seq = @(); for ($i = 0; $i -lt 3; $i++) { $seq += [Atk]::Describe([Atk]::Recv($c, 3000)) }
    $c.Dispose()
    $alive = Alive
    if ($alive) { Result 'A2b.cut' 'OK' ("3 invalid in a row -> {0}; reconnected and served" -f ($seq -join ',')) } else { Result 'A2b.cut' 'FALLA' "not serving after the cut ($($seq -join ','))" }

    # 300 mixed writes on one connection
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    $frames = @((F 33 ([byte[]]@(0, 1))), (F 33 ([byte[]]@(1, 0))), (F 34 ([byte[]]@(0, 0))), (F 32 ([byte[]](@(1) + [BitConverter]::GetBytes([uint32]4096)))), (F 32 ([byte[]](@(2) + [BitConverter]::GetBytes([uint32]4096)))), (F 17))
    $okW = 0; $limW = 0; $oth = 0; $t0 = Get-Date
    for ($i = 0; $i -lt 300; $i++) { $r = Rpc $c ([byte[]]$frames[$i % $frames.Count]) 3000; if ($r -like 'ok*') { $okW++ } elseif ($r -eq 'rej:12') { $limW++ } else { $oth++; if ($r -in 'closed', 'send-failed') { break } } }
    $dtW = ((Get-Date) - $t0).TotalSeconds
    $okR = 0; $limR = 0; $t1 = Get-Date
    for ($i = 0; $i -lt 200; $i++) { $r = Rpc $c (F 4) 3000; if ($r -like 'ok*') { $okR++ } elseif ($r -eq 'rej:12') { $limR++ } else { $oth++; if ($r -in 'closed', 'send-failed') { break } } }
    $dtR = ((Get-Date) - $t1).TotalSeconds
    $c.Dispose()
    $maxW = 60 + 30 * $dtW + 1; $maxR = 40 + 20 * $dtR + 1
    Say ("  writes ok={0} limit={1} in {2:N1}s (bound {3:N0}); reads ok={4} limit={5} in {6:N1}s (bound {7:N0}); other={8}" -f $okW, $limW, $dtW, $maxW, $okR, $limR, $dtR, $maxR, $oth)
    if ($okW -le $maxW -and $okR -le $maxR -and $limW -gt 0 -and $limR -gt 0 -and $oth -eq 0) { Result 'A3.rate' 'OK' "writes ok=$okW<=$([int]$maxW), reads ok=$okR<=$([int]$maxR), rest LimitReached" }
    else { Result 'A3.rate' 'FALLA' "writes ok=$okW (bound $([int]$maxW)) reads ok=$okR (bound $([int]$maxR)) other=$oth" }
    $dp.Refresh(); Say ("  [mem] after the rate burst: " + (Stat $dp))

    # oversized frames and abrupt closes
    for ($i = 0; $i -lt 30; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, (New-Object byte[] 1048576), 2000); $c.Dispose() } }
    for ($i = 0; $i -lt 100; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, [byte[]]@(1, 2, 3), 1000); $c.Dispose() } }
    Start-Sleep -Seconds 2
    if (Alive) { Result 'A4.storm' 'OK' '30 x 1 MiB and 100 half-header abrupt closes: daemon still serving' } else { Result 'A4.storm' 'FALLA' 'daemon not serving after the storm' }
    $dp.Refresh(); Say ("  [mem] after the oversized/abrupt storm: " + (Stat $dp))

    # random wrong shapes over the non-lifecycle orders, 250 connections
    $rnd = New-Object Random 424242
    $ops = @(1..6 + 32..36 + 48..53 + 0, 7, 22, 100, 255, 68, 65535)
    $acc = @(); $n = 0
    foreach ($op in $ops) {
        for ($k = 0; $k -lt 8; $k++) {
            $len = $rnd.Next(0, 4097)
            $p = New-Object byte[] $len
            if ($len -gt 0) { $rnd.NextBytes($p); for ($j = 0; $j -lt $p.Length; $j++) { if ($p[$j] -gt 100) { $p[$j] = 200 } } }
            $r = Pretty (One ([byte[]][Atk]::Frame([uint16]$op, 77, $p, $VFRQ, 1, -1)) 3000); $n++
            if ($r -like 'ok*') {
                $legit = ($len -eq 0 -and $op -in 1..6)
                if (-not $legit) { $acc += "op=$op len=$len -> $r" }
            }
            Start-Sleep -Milliseconds 15
        }
    }
    if ($acc.Count -eq 0 -and (Alive)) { Result 'A5.shapes' 'OK' "$n random wrong-shape frames: only empty reads accepted; daemon serving" } else { Result 'A5.shapes' 'FALLA' ("accepted: " + ($acc -join '; ')) }

    if (Alive) { Result 'A6.alive' 'OK' 'daemon still serving at the end of Proto' } else { Result 'A6.alive' 'FALLA' 'daemon not serving at the end of Proto' }
    $dp.Refresh(); $beforeIdle = $dp.WorkingSet64 / 1MB
    Say ("daemon after the attack, before idle: " + (Stat $dp))
    Start-Sleep -Seconds 20
    $dp.Refresh(); $afterIdle = $dp.WorkingSet64 / 1MB
    Say ("daemon after 20 s idle: " + (Stat $dp))
    if ($afterIdle -lt 15) { Result 'A7.memory' 'OK' ("working set {0:N1} MB before idle, {1:N1} MB after 20 s (< 15 MB)" -f $beforeIdle, $afterIdle) }
    else { Result 'A7.memory' 'FALLA' ("working set {0:N1} MB before idle, {1:N1} MB after 20 s (>= 15 MB)" -f $beforeIdle, $afterIdle) }
}

function Run-ClientCap {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    if (-not (Alive)) { Result 'C0.alive' 'FALLA' 'daemon not serving at start'; return }

    # 64 program exceptions, the 65th LimitReached, then drain
    $ok = 0; $lim = 0; $other = @()
    for ($i = 0; $i -lt 70; $i++) {
        $r = Pretty (One (F 35 (ExcP "vfc$i.exe" 2 0)))
        if ($r -like 'ok*') { $ok++ } elseif ($r -eq 'rej:LimitReached') { $lim++ } else { $other += "vfc$i=$r" }
        WaitCool 125
    }
    for ($i = 0; $i -lt 70; $i++) { [void](One (F 35 (ExcP "vfc$i.exe" 0 1))); WaitCool 110 }
    Say "  exceptions: ok=$ok limit=$lim other=$($other -join ',')"
    if ($ok -eq 64 -and $lim -ge 1) { Result 'C1.cap-exceptions' 'OK' "64 accepted, the next $lim LimitReached, drained" } else { Result 'C1.cap-exceptions' 'FALLA' "ok=$ok limit=$lim other=$($other -join ',')" }

    # excluded games: 255 seeded; a real Steam app must fit as the 256th and the next one must be LimitReached
    $apps = @(1971650, 4162040)
    $first = $null; $second = $null
    foreach ($a in $apps) {
        $r = Pretty (One (F 51 ([byte[]][BitConverter]::GetBytes([uint32]$a))) 5000); WaitCool 200
        Say "  ExcludeGame $a with 255 seeded -> $r"
        if ($r -like 'ok*') { $first = $a } elseif ($r -eq 'rej:11' -and -not $first) { continue } else { }
        if ($first) { break }
    }
    if ($first) {
        foreach ($a in $apps) { if ($a -ne $first) { $second = $a; break } }
        $r2 = Pretty (One (F 51 ([byte[]][BitConverter]::GetBytes([uint32]$second))) 5000); WaitCool 200
        $inc1 = Pretty (One (F 52 ([byte[]][BitConverter]::GetBytes([uint32]$first))) 5000); WaitCool 200
        $r3 = Pretty (One (F 51 ([byte[]][BitConverter]::GetBytes([uint32]$second))) 5000); WaitCool 200
        $r4 = Pretty (One (F 51 ([byte[]][BitConverter]::GetBytes([uint32]$first))) 5000); WaitCool 200
        $inc2 = Pretty (One (F 52 ([byte[]][BitConverter]::GetBytes([uint32]$second))) 5000); WaitCool 200
        Say "  256th=$first ok; next=$second -> $r2; include $first -> $inc1; exclude $second -> $r3; exclude $first at cap -> $r4; include $second -> $inc2"
        if ($r2 -eq 'rej:LimitReached' -and $inc1 -like 'ok*' -and $r3 -like 'ok*' -and $r4 -eq 'rej:LimitReached') {
            Result 'C2.cap-excluded' 'OK' "255 seeded + ExcludeGame($first)=256; ExcludeGame($second) LimitReached; Include frees; boundary exact"
        } else { Result 'C2.cap-excluded' 'FALLA' "r2=$r2 inc1=$inc1 r3=$r3 r4=$r4" }
    } else {
        Result 'C2.cap-excluded' 'INFO' "neither Steam app was in the library, the 256 cap could not be driven from the pipe"
    }
    if (Alive) { Result 'C3.alive' 'OK' 'daemon still serving at the end of Cap' } else { Result 'C3.alive' 'FALLA' 'daemon not serving at the end of Cap' }
    $dp.Refresh(); Say ("daemon at the end of Cap: " + (Stat $dp))
    if ($dp.WorkingSet64 / 1MB -lt 15) { Result 'C4.memory' 'OK' ("working set {0:N1} MB (< 15 MB)" -f ($dp.WorkingSet64 / 1MB)) } else { Result 'C4.memory' 'FALLA' ("working set {0:N1} MB >= 15 MB" -f ($dp.WorkingSet64 / 1MB)) }
}

function Run-ClientSlow {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    'start' | Set-Content (Join-Path $dir 'slow-start.flag')
    $best = 0.0; $bestR = ''; $bestV = -1
    foreach ($v in 0, 1) {
        $t0 = Get-Date
        $r = Pretty (One (F 16 ([byte[]]@(3, $v))) 9000)
        $dt = ((Get-Date) - $t0).TotalSeconds
        Say ("  SetSetting memory_compression_off={0} -> {1} in {2:N1} s (the handler is inside RunMmAgent, 5 s cap)" -f [bool]$v, $r, $dt)
        if ($dt -gt $best) { $best = $dt; $bestR = $r; $bestV = $v }
        if ($dt -ge 3.5) { break }
    }
    'done' | Set-Content (Join-Path $dir 'slow-done.flag')
    if ($bestR -like 'ok*' -and $best -ge 3.5) { Result 'S1.slow-order' 'OK' ("a real order kept the handler busy {0:N1} s (>= 3.5 s, value {1})" -f $best, $bestV) }
    elseif ($bestR -like 'ok*') { Result 'S1.slow-order' 'INFO' ("the slowest order finished in {0:N1} s: no slow handler was exercised" -f $best) }
    else { Result 'S1.slow-order' 'FALLA' "best order -> $bestR in $best s" }
    $t = (Get-Date).AddSeconds(20); while ((Test-Path $pipePath) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 300 }
    if (Test-Path $pipePath) { Result 'S2.after' 'FALLA' 'pipe still present 20 s after the slow order and Ctrl+C' } else { Result 'S2.after' 'OK' 'pipe gone after Ctrl+C' }
}

function Run-ClientRestricted {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    $r = [VfSec]::RestrictedRpc($pipePath, [byte[]](F 1), 5000)
    $pr = Pretty $r
    Say "  restricted-token GetStatus -> $pr"
    $normal = Pretty (One (F 1))
    if ($pr -like 'ok*') { Result 'D1.restricted' 'FALLA' "a CreateRestrictedToken client was served ($pr)" }
    elseif ($pr -in @('closed', 'timeout')) { Result 'D1.restricted' 'OK' "restricted token sent a real GetStatus and got no answer ($pr); normal client -> $normal" }
    elseif ($pr -like 'open-5' -or $pr -like 'open-error-5') { Result 'D1.restricted' 'INFO' "the pipe DACL refused the restricted token before the daemon saw the order ($pr); normal -> $normal" }
    else { Result 'D1.restricted' 'INFO' "restricted client could not get as far as the daemon ($pr); normal -> $normal" }
    if ($normal -like 'ok*' -or $normal -eq 'rej:12') { Result 'D2.normal' 'OK' "normal medium client still served ($normal)" } else { Result 'D2.normal' 'FALLA' "normal client -> $normal" }
}

function Run-ClientLifecycle {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    $rResolve = Pretty (One (F 64 ([byte[]]@(1))) 5000); WaitCool 200
    $rOffer = Pretty (One (F 65 ([byte[]]@(0))) 5000); WaitCool 200
    $rOffer2 = Pretty (One (F 65 ([byte[]]@(0))) 5000); WaitCool 200
    $rUndo = Pretty (One (F 20 ([byte[]]@(1, 0, 0, 0, 0, 0, 0, 0))) 5000); WaitCool 200
    $rFalse = Pretty (One (F 67 ([byte[]]@(0))) 5000); WaitCool 300
    $aliveFalse = Alive
    Start-Sleep -Seconds 5
    $rReset = Pretty (One (F 66) 15000); WaitCool 300
    $aliveReset = Alive
    Say "  ResolveDiscard=$rResolve; AnswerOffer=false=$rOffer then $rOffer2; UndoOne(1)=$rUndo; ShutdownDaemon(false)=$rFalse alive=$aliveFalse; FactoryResetConfig=$rReset alive=$aliveReset"
    if ($rFalse -eq 'rej:Refused' -and $aliveFalse) { Result 'Y1.shutdown-false' 'OK' 'ShutdownDaemon(false) is Refused and the daemon keeps serving' }
    else { Result 'Y1.shutdown-false' 'FALLA' "ShutdownDaemon(false) -> $rFalse, alive=$aliveFalse" }
    if ($rReset -like 'ok*' -and $aliveReset) { Result 'Y2.factory-reset' 'OK' 'FactoryResetConfig is accepted (declared residual) and the daemon keeps serving' }
    else { Result 'Y2.factory-reset' 'FALLA' "FactoryResetConfig -> $rReset, alive=$aliveReset" }
    if ($rResolve -eq 'rej:Refused' -and $rOffer -like 'ok*' -and $rOffer2 -eq 'rej:Refused' -and $rUndo -eq 'rej:Refused') { Result 'Y3.lifecycle-no-pending' 'OK' "no pending journal/undo are Refused; the fresh journal's restore-point offer is answered once ($rOffer) and a second answer is $rOffer2" }
    else { Result 'Y3.lifecycle-no-pending' 'FALLA' "resolve=$rResolve offer=$rOffer/$rOffer2 undo=$rUndo" }
    Start-Sleep -Seconds 3
    $rTrue = Pretty (One (F 67 ([byte[]]@(1))) 5000)
    Say "  ShutdownDaemon(true)=$rTrue"
    $t = (Get-Date).AddSeconds(30); while ((Test-Path $pipePath) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 300 }
    if (Test-Path $pipePath) { Result 'Y4.shutdown-true' 'FALLA' 'pipe still present after ShutdownDaemon(true)' } else { Result 'Y4.shutdown-true' 'OK' 'ShutdownDaemon(true) closed the pipe' }
}

function Run-ClientMem {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    function M([string]$tag) { $dp.Refresh(); Say ("  [mem] {0}: {1}" -f $tag, (Stat $dp)) }
    M 'fresh'
    foreach ($op in 1, 2, 3, 4, 5, 6) {
        for ($i = 0; $i -lt 50; $i++) {
            $pl = if ($op -eq 3) { [byte[]]@(0, 0, 0, 0, 0, 0, 0, 0) } else { $null }
            [void](One (F $op $pl) 3000)
        }
        Start-Sleep -Milliseconds 200
        M "after 50x op$op"
    }
    for ($i = 0; $i -lt 200; $i++) { [void](One (F 4) 3000) }
    M 'after 200x GetConfig'
    for ($i = 0; $i -lt 30; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, (New-Object byte[] 1048576), 2000); $c.Dispose() } }
    M 'after 30x 1 MiB'
    Start-Sleep -Seconds 20
    M 'after 20 s idle'
    $ws = $dp.WorkingSet64 / 1MB
    if ($ws -lt 15) { Result 'M1.memory' 'OK' ("working set {0:N1} MB (< 15 MB) at the end of Mem" -f $ws) } else { Result 'M1.memory' 'FALLA' ("working set {0:N1} MB (>= 15 MB) at the end of Mem" -f $ws) }
    if (Alive) { Result 'M2.alive' 'OK' 'daemon still serving at the end of Mem' } else { Result 'M2.alive' 'FALLA' 'daemon not serving at the end of Mem' }
}

function Run-ClientPurge {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    $dp.Refresh(); Say ("  [mem] fresh: " + (Stat $dp))
    $r = Pretty (One (F 17) 15000)
    Start-Sleep -Seconds 2
    $dp.Refresh(); Say ("  [mem] 2 s after PurgeMemory: " + (Stat $dp))
    $after2 = $dp.WorkingSet64 / 1MB
    Start-Sleep -Seconds 30
    $dp.Refresh(); Say ("  [mem] 32 s after PurgeMemory: " + (Stat $dp))
    $after32 = $dp.WorkingSet64 / 1MB
    Say "  PurgeMemory -> $r"
    if ($after32 -lt 15) { Result 'P1.purge-memory' 'OK' ("PurgeMemory -> {0}; working set {1:N1} MB after 2 s and {2:N1} MB after 32 s (< 15 MB)" -f $r, $after2, $after32) }
    else { Result 'P1.purge-memory' 'FALLA' ("PurgeMemory -> {0}; working set {1:N1} MB after 2 s and {2:N1} MB after 32 s (>= 15 MB)" -f $r, $after2, $after32) }
    if (Alive) { Result 'P2.alive' 'OK' 'daemon still serving after PurgeMemory' } else { Result 'P2.alive' 'FALLA' 'daemon not serving after PurgeMemory' }
}

function Run-ClientLife {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    $stressExe = Join-Path $env:LOCALAPPDATA 'vf-google-chrome\chrome.exe'
    if (-not (Test-Path $stressExe)) { New-Item -ItemType Directory -Force -Path (Split-Path $stressExe) | Out-Null; copy-item (Join-Path $dir 'chrome.exe') $stressExe -Force }
    $sp = Start-Process -FilePath $stressExe -ArgumentList '-t', '127.0.0.1' -WindowStyle Hidden -PassThru
    Start-Sleep -Seconds 1
    $before = $sp.ProcessorAffinity.ToInt64()
    $setsBefore = [VfCpu]::Get($sp.Id)
    $r1 = Pretty (One (F 18)); Start-Sleep -Seconds 3
    $r2 = Pretty (One (F 18)); Start-Sleep -Seconds 3
    $sp.Refresh(); $after = $sp.ProcessorAffinity.ToInt64()
    $setsAfter = [VfCpu]::Get($sp.Id)
    Say ("  IsolateBackground x2 -> $r1 / $r2; chrome.exe pid={0} affinity {1} -> {2}, cpu-sets {3} -> {4}" -f $sp.Id, $before, $after, $setsBefore, $setsAfter)
    @{ pid = $sp.Id; before = $before; after = $after; sets_before = $setsBefore; sets_after = $setsAfter } | ConvertTo-Json | Set-Content (Join-Path $dir 'life.json')
    'x' | Set-Content (Join-Path $dir 'life-isolated.flag')
    Start-Sleep -Seconds 8
    $r2 = Pretty (One (F 67 ([byte[]]@(1))) 5000)
    Say "  ShutdownDaemon(true) -> $r2"
    $t = (Get-Date).AddSeconds(30); while ((Test-Path $pipePath) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 300 }
    if (Test-Path $pipePath) { Result 'L1.shutdown' 'FALLA' 'pipe still present 30 s after ShutdownDaemon(true)' } else { Result 'L1.shutdown' 'OK' 'pipe gone after ShutdownDaemon(true)' }
    if ($before -ne $after) { Say '  the isolate order changed the test process affinity' } else { Say '  the isolate order did not change the test process affinity' }
}

function Run-ClientCtrlC {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("daemon baseline: " + (Stat $dp))
    $stressExe = Join-Path $env:LOCALAPPDATA 'vf-google-chrome\chrome.exe'
    if (-not (Test-Path $stressExe)) { New-Item -ItemType Directory -Force -Path (Split-Path $stressExe) | Out-Null; copy-item (Join-Path $dir 'chrome.exe') $stressExe -Force }
    $sp = Start-Process -FilePath $stressExe -ArgumentList '-t', '127.0.0.1' -WindowStyle Hidden -PassThru
    Start-Sleep -Seconds 1
    $before = $sp.ProcessorAffinity.ToInt64()
    $setsBefore = [VfCpu]::Get($sp.Id)
    $r1 = Pretty (One (F 18)); Start-Sleep -Seconds 3
    $r2 = Pretty (One (F 18)); Start-Sleep -Seconds 3
    $sp.Refresh(); $after = $sp.ProcessorAffinity.ToInt64()
    $setsAfter = [VfCpu]::Get($sp.Id)
    Say ("  IsolateBackground x2 -> $r1 / $r2; chrome.exe pid={0} affinity {1} -> {2}, cpu-sets {3} -> {4}" -f $sp.Id, $before, $after, $setsBefore, $setsAfter)
    @{ pid = $sp.Id; before = $before; after = $after; sets_before = $setsBefore; sets_after = $setsAfter } | ConvertTo-Json | Set-Content (Join-Path $dir 'ctrl.json')
    'x' | Set-Content (Join-Path $dir 'ctrl-isolated.flag')
    $t = (Get-Date).AddSeconds(60); while ((Test-Path $pipePath) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 300 }
    if (Test-Path $pipePath) { Result 'K1.ctrlc' 'FALLA' 'pipe still present 60 s after Ctrl+C' } else { Result 'K1.ctrlc' 'OK' 'daemon closed the pipe after Ctrl+C' }
}

if ($Step -eq 'Client') {
    if ($Phase -eq 'CtrlCSend') { $r = [VfCtrl]::CtrlC([uint32]$DaemonPid); Say ('ctrl-send: ' + $r); 'x' | Set-Content ($OutFile + '.done'); return }
    try {
        switch ($Phase) {
            'Proto' { Run-ClientProto }
            'Cap' { Run-ClientCap }
            'Slow' { Run-ClientSlow }
            'Restricted' { Run-ClientRestricted }
            'Mem' { Run-ClientMem }
            'Lifecycle' { Run-ClientLifecycle }
            'Purge' { Run-ClientPurge }
            'Life' { Run-ClientLife }
            'CtrlC' { Run-ClientCtrlC }
        }
    } catch { Say ("CLIENT-ERROR: " + $_.Exception.Message + " @ " + $_.InvocationInfo.ScriptLineNumber) }
    'x' | Set-Content ($OutFile + '.done')
    return
}

# ----------------------------------------------------------------------------------------------- elevated runner
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$clientOut = Join-Path $dir "client-$Phase.txt"
Remove-Item $clientOut, "$clientOut.done", (Join-Path $dir "run-$Phase.log"), (Join-Path $dir 'slow-start.flag'), (Join-Path $dir 'slow-done.flag'), (Join-Path $dir 'life-isolated.flag'), (Join-Path $dir 'ctrl-isolated.flag'), (Join-Path $dir 'life.json'), (Join-Path $dir 'ctrl.json') -ErrorAction SilentlyContinue
$logFile = Join-Path $dir "run-$Phase.log"
if (-not (IsAdmin)) { throw 'Needs an administrator session.' }
if (-not (Test-Path $exe)) { throw "No $exe : run vfdev cross-test first." }
$buildDir = Join-Path $work 'build'; $cfgDir = Join-Path $buildDir 'config'
$cfgBackup = Join-Path $dir 'config-backup'
$taskName = "VegaFlowAttack2-$Phase"
$user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
$origPath = $env:Path

function Snapshot-Aff {
    Get-Process | ForEach-Object {
        try { '{0}|{1}|{2}|{3}|{4}' -f $_.Id, $_.ProcessName, $_.StartTime.Ticks, $_.ProcessorAffinity.ToInt64(), ([VfCpu]::Get([int]$_.Id)) } catch { }
    }
}
function Diff-Aff($a, $b, [int[]]$exclude) {
    $m = @{}; foreach ($l in $a) { $f = $l -split '\|'; $m["$($f[0])|$($f[2])"] = @([int64]$f[3], $f[4]) }
    foreach ($l in $b) {
        $f = $l -split '\|'; $k = "$($f[0])|$($f[2])"
        if ($m.ContainsKey($k) -and $exclude -notcontains [int]$f[0]) {
            if ($m[$k][0] -ne [int64]$f[3] -or ($m[$k][1] -ne '?' -and $f[4] -ne '?' -and $m[$k][1] -ne $f[4])) { $l }
        }
    }
}
function Restore-Aff($snap) {
    $m = @{}; foreach ($l in $snap) { $f = $l -split '\|'; $m["$($f[0])|$($f[2])"] = @([int64]$f[3], $f[4]) }
    Get-Process | ForEach-Object {
        try {
            $k = "$($_.Id)|$($_.StartTime.Ticks)"
            if ($m.ContainsKey($k)) {
                if ($_.ProcessorAffinity.ToInt64() -ne $m[$k][0]) { $_.ProcessorAffinity = [IntPtr]$m[$k][0] }
                $cur = [VfCpu]::Get([int]$_.Id)
                if ($m[$k][1] -ne '?' -and $cur -ne '?' -and $cur -ne $m[$k][1]) { [void][VfCpu]::Set([int]$_.Id, $m[$k][1]) }
            }
        } catch { }
    }
}
function Snapshot-Reg { (reg query 'HKLM\SOFTWARE\VegaFlow' /s 2>&1) -join "`n" }
function Start-TestDaemon([bool]$slow = $false) {
    $journal = Join-Path $cfgDir 'change_journal.vfj'
    if (Test-Path $journal) { Move-Item $journal ($journal + '.stale-' + (Get-Date -Format 'yyyyMMddHHmmss')) -Force }
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { $ev.Dispose(); throw 'Global\VegaFlowStop already exists: another daemon is running. Not attacking.' }
    $out = Join-Path $dir 'daemon.out.txt'; $err = Join-Path $dir 'daemon.err.txt'
    Remove-Item $out, $err -ErrorAction SilentlyContinue
    if ($slow) { $env:Path = "$slowbin;" + $origPath } else { $env:Path = $origPath }
    $daemonArgs = @('--daemon'); if ($Observe) { $daemonArgs += '--observe' }
    $p = Start-Process -FilePath $exe -ArgumentList $daemonArgs -WorkingDirectory $work -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $env:Path = $origPath
    $deadline = (Get-Date).AddSeconds(35)
    while ((Get-Date) -lt $deadline -and -not (Test-Path "\\.\pipe\VegaFlow-ipc-$sessionId")) { Start-Sleep -Milliseconds 300 }
    Start-Sleep -Seconds 2
    $p
}
function Run-ClientPhase {
    $o = $clientOut
    $arg = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Step Client -Phase $Phase -DaemonPid $($script:dp.Id) -OutFile `"$o`""
    $a = New-ScheduledTaskAction -Execute powershell.exe -Argument $arg
    $pr = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    $st = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 20)
    Unregister-ScheduledTask $taskName -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask $taskName -Action $a -Principal $pr -Settings $st | Out-Null
    Start-ScheduledTask $taskName
}
function Send-CtrlCHelper([int]$target) {
    Remove-Item (Join-Path $dir 'ctrl-helper.txt'), (Join-Path $dir 'ctrl-helper.txt.done') -ErrorAction SilentlyContinue
    [VfCtrl]::Ignore($true)
    try {
        $hp = Start-Process -FilePath 'powershell.exe' -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Step', 'Client', '-Phase', 'CtrlCSend', '-DaemonPid', $target, '-OutFile', "`"$(Join-Path $dir 'ctrl-helper.txt')`"") -WindowStyle Hidden -PassThru
        if (-not $hp.WaitForExit(15000)) { $hp | Stop-Process -Force -ErrorAction SilentlyContinue; return 'helper-timeout' }
        $hf = Join-Path $dir 'ctrl-helper.txt'
        if (Test-Path $hf) { return ((Get-Content $hf -Raw) -replace "`r?`n", ' ').Trim() }
        return 'helper-no-output'
    } finally { [VfCtrl]::Ignore($false) }
}
function Stop-TestDaemon {
    $procs = TestProcs
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { [void]$ev.Set(); $ev.Dispose() }
    foreach ($p in $procs) { if (-not $p.WaitForExit(25000)) { Say "WARNING: daemon pid=$($p.Id) did not exit on the stop event in 25 s: killed"; $p | Stop-Process -Force } }
}

$cleanupDone = $false
$procsBefore = Snapshot-Aff
$regBefore = Snapshot-Reg
$planBefore = (powercfg /getactivescheme) -join ' '
$script:dp = $null
function Cleanup {
    if ($script:cleanupDone) { return }; $script:cleanupDone = $true
    try { Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue | ForEach-Object { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue; Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue } } catch { Say ("CLEANUP task: " + $_.Exception.Message) }
    try { Get-Process powershell -ErrorAction SilentlyContinue | Where-Object { try { (Get-CimInstance Win32_Process -Filter "ProcessId=$($_.Id)").CommandLine -like "*ipc_attack2.ps1*-Step Client*" } catch { $false } } | Stop-Process -Force -ErrorAction SilentlyContinue } catch { Say ("CLEANUP client: " + $_.Exception.Message) }
    try { Stop-TestDaemon } catch { Say ("CLEANUP daemon: " + $_.Exception.Message) }
    try { Get-Process chrome -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $stressPath } | Stop-Process -Force -ErrorAction SilentlyContinue; if (Test-Path $stressDir) { Remove-Item $stressDir -Recurse -Force -ErrorAction SilentlyContinue } } catch { }
    try { Get-Process powershell -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq (Join-Path $slowbin 'powershell.exe') } | Stop-Process -Force -ErrorAction SilentlyContinue } catch { }
    if (Test-Path $cfgBackup) {
        try { Remove-Item $cfgDir -Recurse -Force -ErrorAction SilentlyContinue; Copy-Item $cfgBackup $cfgDir -Recurse -Force -ErrorAction Stop; Remove-Item $cfgBackup -Recurse -Force -ErrorAction SilentlyContinue } catch { Say ("CLEANUP config: " + $_.Exception.Message) }
    }
    try {
        $null = icacls $buildDir /reset 2>&1
        $null = icacls $cfgDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' 2>&1
        Say 'ACL of build\ reset to inheritance and config/ left read-only for Users'
    } catch { Say ("CLEANUP acl: " + $_.Exception.Message) }
    try { Restore-Aff $procsBefore } catch { Say ("CLEANUP affinity: " + $_.Exception.Message) }
}

try {
    # a leftover test daemon from an aborted run: stop it, never the installed one
    $left = TestProcs
    if ($left.Count -gt 0) { Say "stopping leftover test daemon(s): $($left.Id -join ',')"; $left | Stop-Process -Force -ErrorAction SilentlyContinue; Start-Sleep -Seconds 1 }
    if (Test-Path $cfgBackup) { Remove-Item $cfgBackup -Recurse -Force }
    Copy-Item $cfgDir $cfgBackup -Recurse -Force
    $null = icacls $buildDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' 2>&1
    $null = icacls $cfgDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' 2>&1
    $null = icacls $dir /grant "*S-1-5-32-545:(OI)(CI)M" 2>&1
    if ($SeedExcluded -gt 0) {
        $path = Join-Path $cfgDir 'config.json'
        $cfg = Get-Content $path -Raw | ConvertFrom-Json
        $arr = @(); for ($i = 0; $i -lt $SeedExcluded; $i++) { $arr += "vfseed$i.exe" }
        $cfg | Add-Member -NotePropertyName excluded_game_exes -NotePropertyValue $arr -Force
        [IO.File]::WriteAllText($path, ($cfg | ConvertTo-Json -Depth 10), (New-Object Text.UTF8Encoding($false)))
        Say "seeded $SeedExcluded excluded_game_exes in config.json"
    }
    # Prerequisites made here, from files every Windows has, so the phases need no manual setup:
    #  - Life/CtrlC: a harmless background load named like a throttled app (a csc-built busy loop named chrome.exe; it ignores the `-t 127.0.0.1` arguments the phase passes).
    #  - Slow: a powershell.exe shim (compiled with the .NET Framework csc) that sleeps 6 s and exits 0, so a handler that waits for it stays busy.
    if (($Phase -in @('Life', 'CtrlC')) -and -not (Test-Path (Join-Path $dir 'chrome.exe'))) {
        # A busy loop (the daemon only isolates processes that use CPU; an idle ping.exe is left alone), named like a throttled app.
        $bsrc = Join-Path $dir 'busy.cs'
        'class P { static void Main() { while (true) { } } }' | Set-Content $bsrc -Encoding ASCII
        $bexe = Join-Path $dir 'chrome.exe'
        & (Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe') /nologo /target:exe "/out:$bexe" $bsrc | Out-Null
        if (-not (Test-Path $bexe)) { throw "csc did not build $bexe" }
    }
    if ($Phase -eq 'Slow' -and -not (Test-Path (Join-Path $slowbin 'powershell.exe'))) {
        New-Item -ItemType Directory -Force -Path $slowbin | Out-Null
        $src = Join-Path $slowbin 'shim.cs'
        'class P { static int Main() { System.Threading.Thread.Sleep(6000); return 0; } }' | Set-Content $src -Encoding ASCII
        $csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
        $shimExe = Join-Path $slowbin 'powershell.exe'
        & $csc /nologo /target:exe "/out:$shimExe" $src | Out-Null
        if (-not (Test-Path $shimExe)) { throw "csc did not build $shimExe" }
    }
    if ($Phase -eq 'Life' -or $Phase -eq 'CtrlC') { New-Item -ItemType Directory -Force -Path $stressDir | Out-Null; Copy-Item (Join-Path $dir 'chrome.exe') $stressPath -Force }
    if ($Phase -eq 'Slow') {
        if (-not (Test-Path (Join-Path $slowbin 'powershell.exe'))) { throw "missing $slowbin\powershell.exe (the slow-handler shim)" }
        Say "slow powershell shim on PATH for the daemon: $(Join-Path $slowbin 'powershell.exe')"
    }
    $d = Start-TestDaemon ($Phase -eq 'Slow')
    if ($d.HasExited) { Result 'R0.daemon' 'FALLA' "daemon exited at start (code $($d.ExitCode))"; throw 'no daemon' }
    $dp = Get-Process -Id $d.Id; $script:dp = $dp
    Say ("daemon pid={0} session={1} baseline {2}" -f $dp.Id, $dp.SessionId, (Stat $dp))
    $peakWs = $dp.WorkingSet64; $peakH = $dp.HandleCount; $h0 = $dp.HandleCount
    Run-ClientPhase
    $deadline = (Get-Date).AddMinutes(5)
    $sentCtrl = $false; $ctrlAt = $null; $midShot = $false
    while (-not (Test-Path "$clientOut.done") -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 400
        if ($dp.HasExited) { if ($Phase -notin @('Life', 'CtrlC', 'Slow', 'Lifecycle')) { Result 'R1.crash' 'FALLA' "THE DAEMON EXITED during the attack (code $($dp.ExitCode))" }; break }
        $dp.Refresh(); if ($dp.WorkingSet64 -gt $peakWs) { $peakWs = $dp.WorkingSet64 }; if ($dp.HandleCount -gt $peakH) { $peakH = $dp.HandleCount }
        if (-not $midShot -and (Test-Path (Join-Path $dir "$($Phase.ToLower())-isolated.flag"))) { $midShot = $true; $script:procsMid = Snapshot-Aff }
        if ($Phase -eq 'CtrlC' -and -not $sentCtrl -and (Test-Path (Join-Path $dir 'ctrl-isolated.flag'))) {
            Start-Sleep -Seconds 1
            $script:ctrlResult = Send-CtrlCHelper([int]$dp.Id)
            $ctrlAt = Get-Date; $sentCtrl = $true
            Say ("sent Ctrl+C to daemon pid={0}: {1}" -f $dp.Id, $script:ctrlResult)
        }
        if ($Phase -eq 'Slow' -and -not $sentCtrl -and (Test-Path (Join-Path $dir 'slow-start.flag'))) {
            Start-Sleep -Seconds 1
            $script:ctrlResult = Send-CtrlCHelper([int]$dp.Id)
            $ctrlAt = Get-Date; $sentCtrl = $true
            Say ("sent Ctrl+C during the slow order to daemon pid={0}: {1}" -f $dp.Id, $script:ctrlResult)
        }
    }
    if (-not (Test-Path "$clientOut.done") -and $Phase -notin @('Life', 'CtrlC', 'Slow', 'Lifecycle')) { Result 'R1.client' 'FALLA' 'the attack client did not finish in 5 minutes (daemon hung or script stuck)' }
    Get-Content $clientOut -ErrorAction SilentlyContinue | ForEach-Object { Say $_ }
    if ($Phase -eq 'Slow') {
        if ($ctrlAt) {
            $t = (Get-Date).AddSeconds(30); while (-not $dp.HasExited -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 200 }
            if ($dp.HasExited) { Result 'S3.stop-latency' 'OK' ("daemon exited in {0:N1} s after Ctrl+C during the slow order" -f ((Get-Date) - $ctrlAt).TotalSeconds) }
            else { Result 'S3.stop-latency' 'FALLA' 'daemon did not exit in 30 s after Ctrl+C during the slow order' }
        } else { Result 'S3.stop-latency' 'INFO' 'Ctrl+C was not sent' }
    }
    if ($Phase -eq 'CtrlC') {
        if ($ctrlAt) {
            $t = (Get-Date).AddSeconds(30); while (-not $dp.HasExited -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 200 }
            if ($dp.HasExited) { Result 'K2.exit' 'OK' ("daemon exited in {0:N1} s after Ctrl+C (code {1})" -f ((Get-Date) - $ctrlAt).TotalSeconds, $dp.ExitCode) }
            else { Result 'K2.exit' 'FALLA' 'daemon did not exit in 30 s after Ctrl+C' }
        } else { Result 'K2.exit' 'INFO' "Ctrl+C not sent: $($script:ctrlResult)" }
    }
    if (-not $dp.HasExited) {
        $dp.Refresh()
        Say ("daemon after phase: {0}; peak ws {1:N1} MB, peak handles {2}, handle delta at end {3}" -f (Stat $dp), ($peakWs / 1MB), $peakH, ($dp.HandleCount - $h0))
        if ($Phase -ne 'Slow' -and $Phase -ne 'CtrlC') {
            if ($peakWs / 1MB -lt 15) { Result 'R2.peak-memory' 'OK' ("peak working set {0:N1} MB (< 15 MB) during the whole attack" -f ($peakWs / 1MB)) }
            else { Result 'R2.peak-memory' 'FALLA' ("peak working set {0:N1} MB >= 15 MB" -f ($peakWs / 1MB)) }
        }
        if ($Phase -in @('Proto', 'Cap', 'Restricted', 'Mem', 'Purge')) { Stop-TestDaemon; Start-Sleep -Seconds 1 }
    }
    if ($Phase -eq 'Life' -or $Phase -eq 'Lifecycle') {
        $t = (Get-Date).AddSeconds(60); while (-not $dp.HasExited -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 200 }
        if ($dp.HasExited) { Result 'L3.exit' 'OK' 'the daemon process finished its cleanup after ShutdownDaemon(true)' }
        else { Result 'L3.exit' 'FALLA' 'the daemon was still alive 60 s after the pipe closed' }
    }
    if ($Phase -eq 'Life' -or $Phase -eq 'CtrlC') {
        $after = Snapshot-Aff
        $json = Join-Path $dir $(if ($Phase -eq 'Life') { 'life.json' } else { 'ctrl.json' })
        if (Test-Path $json) {
            $j = Get-Content $json -Raw | ConvertFrom-Json
            $aliveStress = Get-Process -Id $j.pid -ErrorAction SilentlyContinue
            $final = if ($aliveStress) { $aliveStress.ProcessorAffinity.ToInt64() } else { -1 }
            $setsFinal = [VfCpu]::Get([int]$j.pid)
            $diff = @(Diff-Aff $procsBefore $after @([int]$d.Id))
            $changed = ($j.before -ne $j.after) -or ($j.sets_before -ne $j.sets_after)
            Say ("isolate: stress pid={0} affinity {1} -> {2}, cpu-sets {3} -> {4}; after exit affinity={5}, cpu-sets={6}; other changed lines={7}" -f $j.pid, $j.before, $j.after, $j.sets_before, $j.sets_after, $final, $setsFinal, $diff.Count)
            if ($diff.Count -gt 0) { Say ("  " + (($diff | Select-Object -First 8) -join ' ; ')) }
            if ($changed -and $final -eq $j.before -and $setsFinal -eq $j.sets_before -and $diff.Count -eq 0 -and $aliveStress) {
                $id = if ($Phase -eq 'Life') { 'L2.revert-on-exit' } else { 'K3.revert-on-ctrlc' }
                Result $id 'OK' ("IsolateBackground changed chrome.exe (affinity {0}->{1}, cpu-sets {2}->{3}); the exit put both back and left every other process unchanged" -f $j.before, $j.after, $j.sets_before, $j.sets_after)
            } else {
                $id = if ($Phase -eq 'Life') { 'L2.revert-on-exit' } else { 'K3.revert-on-ctrlc' }
                Result $id 'FALLA' ("changed={0} before={1}/{2} isolated={3}/{4} final={5}/{6} other-diffs={7} alive={8}" -f $changed, $j.before, $j.sets_before, $j.after, $j.sets_after, $final, $setsFinal, $diff.Count, [bool]$aliveStress)
            }
        } else { Result 'L2.revert' 'INFO' 'no life.json written by the client' }
    }
    Say ("daemon stderr: " + ((Get-Content (Join-Path $dir 'daemon.err.txt') -ErrorAction SilentlyContinue) -join ' | '))
    $log = Get-Content (Join-Path $dir 'daemon.out.txt') -ErrorAction SilentlyContinue
    Say ("daemon stdout lines: {0}; with 'deny|cut|fatal|exception|crash': {1}" -f @($log).Count, (@($log | Select-String -Pattern 'deny|cut:|fatal|exception|crash' | ForEach-Object { $_.Line.Trim() }) -join ' | '))
}
catch { Say ("RUNNER-ERROR: " + $_.Exception.Message + " @ " + $_.InvocationInfo.ScriptLineNumber) }
finally {
    try { Cleanup } catch { Say ("CLEANUP-ERROR: " + $_.Exception.Message) }
    try {
        $planAfter = (powercfg /getactivescheme) -join ' '
        $regAfter = Snapshot-Reg
        Say ("power plan: before='{0}' after='{1}' -> {2}" -f $planBefore, $planAfter, $(if ($planBefore -eq $planAfter) { 'same' } else { 'DIFFERENT' }))
        Say ("registry HKLM\SOFTWARE\VegaFlow unchanged: {0}" -f ($regBefore -eq $regAfter))
        $ev = $null; $stopEvt = [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev); if ($ev) { $ev.Dispose() }
        $pipeLeft = [IO.Directory]::GetFiles('\\.\pipe\') -contains $pipePath
        Say ("leftovers: daemon procs={0} tasks={1} stop-event={2} pipe={3} chrome={4}" -f (TestProcs).Count, @(Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).Count, $stopEvt, $pipeLeft, @(Get-Process chrome -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $stressPath }).Count)
    } catch { Say ("CLEANUP-REPORT-ERROR: " + $_.Exception.Message) }
    'x' | Set-Content (Join-Path $dir "done-$Phase")
}
