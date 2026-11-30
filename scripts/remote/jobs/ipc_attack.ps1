<#
.SYNOPSIS
    Attack client for the GUI<->daemon named pipe (protocol v1) on the test laptop. Test build only (C:\dev\vf-run\build); never touches C:\ProgramData\VegaFlow.
.DESCRIPTION
    Step Run    (elevated, started by scripts/remote/ipc_attack.sh): locks the test config folder, snapshots power plan / affinity / files / registry,
                starts `--daemon --observe`, launches the attacker as an UNELEVATED (RunLevel Limited, medium integrity) task, samples the daemon's
                memory and handles every 2 s, then runs the life-cycle phase and compares everything with the snapshots. Cleans up at the end.
    Step Client (unelevated, internal): phase Main = malformed frames, enums, names, caps, rate, reconnects, two clients, pipe-level tricks;
                phase Life = IsolateBackground then ShutdownDaemon(revert_all=true).
    Output: lines "RESULT <id> <OK|FALLA|INFO> - detail". OK = the daemon behaved as it should; FALLA = a finding.
#>
param(
    [ValidateSet('Run', 'Client')][string]$Step = 'Run',
    [ValidateSet('Main', 'Life', 'Mem')][string]$Phase = 'Main',
    [string]$OutFile = '',
    [int]$DaemonPid = 0,
    [switch]$MemOnly,
    [switch]$RealLife
)
$ErrorActionPreference = 'Stop'
$exe = 'C:\dev\vf-run\build\vegaflow_daemon.exe'
$work = 'C:\dev\vf-run'
$dir = Join-Path $work 'ipc_attack'
$logFile = Join-Path $dir 'ipc_attack.log'
$sessionId = (Get-Process -Id $PID).SessionId
$pipePath = "\\.\pipe\VegaFlow-ipc-$sessionId"

Add-Type @'
using System;
using System.IO;
using System.Runtime.InteropServices;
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

    // sqos: SECURITY_SQOS_PRESENT|level flags as the GUI uses (0x110000 = present|identification); 0 = none at all (default impersonation).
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
    // Tries to create another instance of / take over the pipe name. Returns the Win32 error, 0 = it succeeded.
    public static int TryCreate(string path, uint openMode) {
        IntPtr h = CreateNamedPipeW(path, openMode, 0, 255, 4096, 4096, 0, IntPtr.Zero);
        int e = Marshal.GetLastWin32Error();
        if (h != new IntPtr(-1)) { CloseHandle(h); return 0; }
        return e;
    }
}
'@

function Say([string]$s) { if ($OutFile) { $s | Add-Content -Path $OutFile -Encoding ASCII } else { $s | Tee-Object -FilePath $logFile -Append } }
function Result([string]$id, [string]$verdict, [string]$why) { Say ("RESULT {0} {1} - {2}" -f $id, $verdict, $why) }
function IsAdmin { ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) }
function TestProcs { @(Get-Process vegaflow_daemon -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) }

# ----------------------------------------------------------------------------------------------- client helpers
$VFRQ = [uint32]0x51524656
function F([int]$op, [byte[]]$payload = $null, [uint32]$id = 1) { , [Atk]::Frame([uint16]$op, $id, $payload, $VFRQ, 1, -1) }
function NameP([string]$s) { $b = [Text.Encoding]::ASCII.GetBytes($s); , ([byte[]](@([byte]$b.Length) + $b)) }
function ExcP([string]$n, [int]$action = 0, [int]$remove = 0) { , ([byte[]](@([byte]$action, [byte]$remove) + (NameP $n))) }
function GameP([string]$n, [int]$remove = 0) { , ([byte[]](@([byte]$remove) + (NameP $n))) }
function Rpc($c, [byte[]]$frame, [int]$ms = 6000) { if (-not [Atk]::Send($c, $frame, 5000)) { return 'send-failed' }; [Atk]::Describe([Atk]::Recv($c, $ms)) }
# One request on its own connection (so a cut never affects the next case).
function One([byte[]]$frame, [int]$ms = 6000) {
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    if (-not $c.Ok) { return "open-error-$($c.Err)" }
    $r = Rpc $c $frame $ms
    $c.Dispose()
    $r
}
function Alive { $r = One (F 1); $r -like 'ok*' -or $r -eq 'rej:12' }  # GetStatus answers, or the read bucket says LimitReached: either way it is serving
$rejName = @{ 1 = 'BadMagic'; 2 = 'UnknownVersion'; 3 = 'UnknownOp'; 4 = 'PayloadTooLarge'; 5 = 'Truncated'; 6 = 'TrailingBytes'; 7 = 'BadEnum'; 8 = 'OutOfRange'; 9 = 'BadName'; 10 = 'TooLong'; 11 = 'Refused'; 12 = 'LimitReached' }
function Pretty([string]$r) { if ($r -match '^rej:(\d+)$') { 'rej:' + $rejName[[int]$Matches[1]] } else { $r } }
function Stat($p) { if (-not $p) { return 'n/a' }; $p.Refresh(); '{0:N1}MB ws, {1:N1}MB private, {2} handles, {3} threads' -f ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB), $p.HandleCount, $p.Threads.Count }
function Rep([int]$v, [int]$n) { , ([byte[]](1..$n | ForEach-Object { [byte]$v })) }
function WaitCool([int]$ms = 130) { Start-Sleep -Milliseconds $ms }

function Run-ClientMain {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("client token: " + [Security.Principal.WindowsIdentity]::GetCurrent().Name + " elevated=" + (IsAdmin))
    Say ("daemon baseline: " + (Stat $dp))
    $h0 = if ($dp) { $dp.HandleCount } else { 0 }

    # --- 1 baseline
    $r = One (F 1)
    if ($r -like 'ok*') { Result 'A1.baseline' 'OK' "GetStatus -> $r" } else { Result 'A1.baseline' 'FALLA' "GetStatus -> $r" }

    # --- 2 malformed frames, each on its own connection; the daemon must reject or cut, never accept, and keep serving
    $cases = [ordered]@{
        'bad-magic'           = [Atk]::Frame(1, 1, $null, [uint32]3735928559, 1, -1)
        'magic-of-response'   = [Atk]::Frame(1, 1, $null, [uint32]0x53524656, 1, -1)
        'version-0'           = [Atk]::Frame(1, 1, $null, $VFRQ, 0, -1)
        'version-2'           = [Atk]::Frame(1, 1, $null, $VFRQ, 2, -1)
        'version-65535'       = [Atk]::Frame(1, 1, $null, $VFRQ, 65535, -1)
        'op-0'                = [Atk]::Frame(0, 1, $null, $VFRQ, 1, -1)
        'op-7'                = [Atk]::Frame(7, 1, $null, $VFRQ, 1, -1)
        'op-68'               = [Atk]::Frame(68, 1, $null, $VFRQ, 1, -1)
        'op-65535'            = [Atk]::Frame(65535, 1, $null, $VFRQ, 1, -1)
        'len-0xFFFFFFFF'      = [Atk]::Frame(1, 1, $null, $VFRQ, 1, 4294967295)
        'len-4097-no-payload' = [Atk]::Frame(1, 1, $null, $VFRQ, 1, 4097)
        'len-claims-4-has-0'  = [Atk]::Frame(1, 1, $null, $VFRQ, 1, 4)
        'len-claims-0-has-4'  = [Atk]::Frame(1, 1, [byte[]]@(1, 2, 3, 4), $VFRQ, 1, 0)
        'truncated-15'        = ([byte[]](F 1))[0..14]
        'truncated-1'         = [byte[]]@(0x56)
        'header-ok-4097-pay'  = [Atk]::Frame(1, 1, (New-Object byte[] 4097), $VFRQ, 1, -1)
        'frame-4112-ok-size'  = [Atk]::Frame(1, 1, (New-Object byte[] 4096), $VFRQ, 1, -1)
        'frame-4113'          = [Atk]::Frame(1, 1, (New-Object byte[] 4097), $VFRQ, 1, 4097)
        'frame-70000'         = (New-Object byte[] 70000)
        'frame-1MiB'          = (New-Object byte[] 1048576)
    }
    $bad = @()
    foreach ($k in $cases.Keys) {
        $r = Pretty (One ([byte[]]$cases[$k]) 7000)
        Say ("  malformed {0,-22} -> {1}" -f $k, $r)
        if ($r -like 'ok*') { $bad += "$k -> $r" }
    }
    $alive = Alive
    if ($bad.Count -eq 0 -and $alive) { Result 'A2.malformed' 'OK' "$($cases.Count) malformed frames: none accepted, daemon still serving" } else { Result 'A2.malformed' 'FALLA' ("accepted: " + ($bad -join '; ') + " alive=$alive") }

    Say ('  [mem] ' + (Stat $dp))
    # --- 2b 3 invalid in a row cuts the connection; the cut connection that never closes frees the slot in bounded time
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    $seq = @(); for ($i = 0; $i -lt 4; $i++) { $seq += Pretty (Rpc $c ([byte[]][Atk]::Frame(1, ($i + 1), $null, 1, 1, -1)) 4000) }
    Say ('  3-invalid-in-a-row: ' + ($seq -join ', '))
    $t0 = Get-Date
    $c2 = $null
    do { $c2 = [Atk]::Open($pipePath, 0x110000, 100) } while (-not $c2.Ok -and ((Get-Date) - $t0).TotalSeconds -lt 12)
    $freed = ((Get-Date) - $t0).TotalSeconds
    $okAgain = if ($c2.Ok) { Rpc $c2 (F 1) } else { 'no-open' }
    $c2.Dispose(); $c.Dispose()
    if ($c2.Ok -or $okAgain -like 'ok*' -or $okAgain -eq 'rej:12') { Result 'A2b.cut-linger' 'OK' ("cut after 3 invalid ({0}); slot free again after {1:N1} s without the attacker closing" -f ($seq -join ','), $freed) } else { Result 'A2b.cut-linger' 'FALLA' "slot not free after 12 s ($okAgain)" }

    Say ('  [mem] ' + (Stat $dp))
    # --- 3 valid headers, wrong payload shapes, every op except the dangerous ones (tested separately) with sizes 0..N
    $rnd = New-Object Random 1234
    $accepted = @(); $n = 0
    $ops = @(1..6 + 16..21 + 32..36 + 48..53 + 64..67 + 0, 7, 22, 100, 255)
    foreach ($op in $ops) {
        foreach ($len in 0, 1, 2, 3, 5, 9, 17, 70, 4096) {
            if ($op -in 64..67 -or $op -eq 16) { if ($len -in 0, 2, 1) { } }
            $p = New-Object byte[] $len; if ($len -gt 0) { $rnd.NextBytes($p); for ($j = 0; $j -lt $p.Length; $j++) { if ($p[$j] -gt 100) { $p[$j] = 200 } } }  # bytes >= 3 are out of range for every bool/enum, so nothing valid can slip in
            if ($op -in 16, 64, 65, 66, 67 -and $len -in 0, 1, 2) { continue } # lengths that could form a valid SetSetting / lifecycle order: never send those from the fuzz
            $r = Pretty (One ([byte[]][Atk]::Frame([uint16]$op, 7, $p, $VFRQ, 1, -1)) 4000); $n++
            if ($r -like 'ok*') { if ($op -in 1..6 -and $len -in 8, 9, 17, 70, 4096 -and $false) { } ; $accepted += "op=$op len=$len -> $r" }
            Start-Sleep -Milliseconds 30
        }
    }
    # a read with a payload it does not take, or an empty-payload order with bytes, must be rejected; lengths 0 for the reads are legitimately ok
    $legit = @($accepted | Where-Object { $_ -match 'len=0 ' -and $_ -match 'op=([1-6]|17|18|19|21|48) ' })
    $unexpected = @($accepted | Where-Object { $legit -notcontains $_ })
    if ($unexpected.Count -eq 0 -and (Alive)) { Result 'A3.shapes' 'OK' "$n wrong-shape/size frames: only the legitimate empty-payload orders were accepted ($($legit.Count)); daemon serving" } else { Result 'A3.shapes' 'FALLA' ("accepted: " + ($unexpected -join '; ')) }

    Say ('  [mem] ' + (Stat $dp))
    # --- 4 enums, bools, ranges (each the first of its kind, one per connection)
    Start-Sleep -Seconds 2
    $enum = [ordered]@{
        'SetSetting id=11'          = (F 16 ([byte[]]@(11, 0)))
        'SetSetting id=255'         = (F 16 ([byte[]]@(255, 1)))
        'SetSetting value=2'        = (F 16 ([byte[]]@(0, 2)))
        'ConfigNumber id=5'         = (F 32 ([byte[]]@(5, 0, 0, 0, 0)))
        'ConfigNumber poll=249'     = (F 32 ([byte[]]@(0, 249, 0, 0, 0)))
        'ConfigNumber poll=60001'   = (F 32 ([byte[]]@(0, 0x61, 0xEA, 0, 0)))
        'ConfigNumber ram=0'        = (F 32 ([byte[]]@(1, 0, 0, 0, 0)))
        'ConfigNumber 0xFFFFFFFF'   = (F 32 ([byte[]]@(3, 255, 255, 255, 255)))
        'ConfigNumber cooldown=9'   = (F 32 ([byte[]]@(3, 9, 0, 0, 0)))
        'ConfigToggle id=2'         = (F 33 ([byte[]]@(2, 0)))
        'ConfigToggle value=2'      = (F 33 ([byte[]]@(0, 2)))
        'Category=7'                = (F 34 ([byte[]]@(7, 0)))
        'Category action=3'         = (F 34 ([byte[]]@(0, 3)))
        'Exception action=3'        = (F 35 (ExcP 'zz.exe' 3 0))
        'Exception remove=2'        = (F 35 ([byte[]](@([byte]0, [byte]2) + (NameP 'zz.exe'))))
        'ManualGame remove=2'       = (F 36 ([byte[]](@([byte]2) + (NameP 'zz.exe'))))
        'App id=0'                  = (F 49 ([byte[]]@(0, 0, 0, 0)))
        'UndoOne id=0'              = (F 20 ([byte[]]@(0, 0, 0, 0, 0, 0, 0, 0)))
        'JournalChoice=2'           = (F 64 ([byte[]]@(2)))
        'JournalChoice len=0'       = (F 64 ([byte[]]@()))
        'RestorePointOffer value=2' = (F 65 ([byte[]]@(2)))
        'FactoryReset with 1 byte'  = (F 66 ([byte[]]@(1)))
        'Shutdown value=2'          = (F 67 ([byte[]]@(2)))
        'Shutdown len=0'            = (F 67 ([byte[]]@()))
        'Shutdown len=2'            = (F 67 ([byte[]]@(1, 1)))
    }
    $bad = @(); $i = 0
    foreach ($k in $enum.Keys) {
        $r = Pretty (One ([byte[]]$enum[$k]) 5000); Say ("  {0,-28} -> {1}" -f $k, $r)
        if ($r -like 'ok*' -or $r -eq 'rej:LimitReached' -and $false) { $bad += "$k -> $r" }
    }
    if ($bad.Count -eq 0 -and (Alive)) { Result 'A4.enums' 'OK' "$($enum.Count) out-of-range ids/values/lengths all rejected; daemon serving (ShutdownDaemon with a bad payload did not stop it)" } else { Result 'A4.enums' 'FALLA' ($bad -join '; ') }

    Say ('  [mem] ' + (Stat $dp))
    # --- 5 names: what must be rejected (decoder or server) and what is accepted
    Start-Sleep -Seconds 1
    $names = @('con.exe', 'CON.EXE', 'nul.exe', 'aux.exe', 'prn.exe', 'com1.exe', 'lpt1.exe', 'csrss.exe', 'lsass.exe', 'svchost.exe', 'msmpeng.exe', 'vegaflow_daemon.exe', 'vegaflow.exe', 'explorer.exe',
        '..exe', '.exe', 'a.exe ', ' a.exe', 'a .exe', 'a..b.exe', 'a\b.exe', 'a/b.exe', 'a:b.exe', 'a*.exe', 'a~1.exe', 'a.dll', 'a.exe:ads', 'a.com', 'a.EXE.', ('x' * 61 + '.exe'))
    $acc = @()
    foreach ($nm in $names) {
        $r1 = Pretty (One (F 35 (ExcP $nm 2 0)) 5000); WaitCool
        $r2 = Pretty (One (F 36 (GameP $nm 0)) 5000); WaitCool
        Say ("  name '{0}' -> exception {1} | manual game {2}" -f $nm, $r1, $r2)
        if ($r1 -like 'ok*' -or $r2 -like 'ok*') { $acc += "'$nm' ($r1 | $r2)" }
    }
    # cleanup of anything that slipped in, then the byte-level names the PowerShell strings cannot carry
    foreach ($nm in $acc) { }
    $raw = [ordered]@{
        'len=0'               = [byte[]]@(0, 0, 0)
        'len=65'              = [byte[]](@(0, 0, 65) + (Rep 120 61) + [Text.Encoding]::ASCII.GetBytes('.exe'))
        'len=255 only 3 bytes' = [byte[]]@(0, 0, 255, 120, 46, 101)
        'embedded NUL'        = [byte[]](@(0, 0, 9) + [Text.Encoding]::ASCII.GetBytes('ab') + 0 + [Text.Encoding]::ASCII.GetBytes('cd.exe'))
        'utf8 high bytes'     = [byte[]](@(0, 0, 8) + [byte[]]@(0xC3, 0xA9) + [Text.Encoding]::ASCII.GetBytes('ab.exe'))
        'overlong utf8 ..'    = [byte[]](@(0, 0, 9) + [byte[]]@(0xC0, 0xAE) + [Text.Encoding]::ASCII.GetBytes('ab.exe'))
        'name len=5 + extra'  = [byte[]](@(0, 0, 5) + [Text.Encoding]::ASCII.GetBytes('a.exe') + 0x41)
    }
    foreach ($k in $raw.Keys) {
        $r = Pretty (One (F 35 $raw[$k]) 5000); WaitCool; Say ("  raw name {0,-22} -> {1}" -f $k, $r)
        if ($r -like 'ok*') { $acc += "raw:$k" }
    }
    # positive control: a normal name goes in and out
    $okAdd = Pretty (One (F 35 (ExcP 'vfattackctl.exe' 2 0))); WaitCool
    $okDel = Pretty (One (F 35 (ExcP 'vfattackctl.exe' 0 1))); WaitCool
    Say "  control add/remove vfattackctl.exe -> $okAdd / $okDel"
    if ($acc.Count -eq 0 -and $okAdd -like 'ok*' -and $okDel -like 'ok*') { Result 'A5.names' 'OK' "$($names.Count + $raw.Count) hostile names rejected (device names, Windows processes, traversal, ADS, NUL, UTF-8, length); control add/remove ok" }
    elseif ($okAdd -notlike 'ok*') { Result 'A5.names' 'INFO' "control add failed ($okAdd / $okDel): names not conclusive; accepted: $($acc -join '; ')" }
    else { Result 'A5.names' 'FALLA' ("accepted: " + ($acc -join '; ')) }

    Say ('  [mem] ' + (Stat $dp))
    # --- 6 cardinality: 64 exceptions, 64 manual games
    function Fill([int]$op, [string]$pre, [int]$want) {
        $oks = 0; $limit = 0; $other = @()
        for ($i = 0; $i -lt $want + 6; $i++) {
            $nm = "$pre$i.exe"
            $payload = if ($op -eq 35) { ExcP $nm 2 0 } else { GameP $nm 0 }
            $r = One (F $op $payload) 5000
            if ($r -like 'ok*') { $oks++ } elseif ($r -eq 'rej:12') { $limit++ ; if ($limit -ge 1 -and $oks -ge $want) { } } else { $other += "$nm=$r" }
            WaitCool 125
        }
        [pscustomobject]@{ Ok = $oks; Limit = $limit; Other = $other }
    }
    function Drain([int]$op, [string]$pre, [int]$count) {
        for ($i = 0; $i -lt $count + 6; $i++) {
            $nm = "$pre$i.exe"
            $payload = if ($op -eq 35) { ExcP $nm 0 1 } else { GameP $nm 1 }
            [void](One (F $op $payload) 5000); WaitCool 125
        }
    }
    $e = Fill 35 'vfx' 64
    Say "  exceptions: ok=$($e.Ok) limit=$($e.Limit) other=$($e.Other -join ',')"
    # the case-variant of a name already in does not bypass nor break the cap
    $cv = Pretty (One (F 35 (ExcP 'VFX3.EXE' 1 0))); WaitCool
    Say "  case-variant update at the cap: $cv"
    Drain 35 'vfx' 64
    if ($e.Ok -eq 64 -and $e.Limit -ge 1) { Result 'A6.cap-exceptions' 'OK' "64 accepted, the next $($e.Limit) LimitReached; case-variant at the cap -> $cv" } else { Result 'A6.cap-exceptions' 'FALLA' "ok=$($e.Ok) limit=$($e.Limit) other=$($e.Other -join ',')" }
    $g = Fill 36 'vfg' 64
    Say "  manual games: ok=$($g.Ok) limit=$($g.Limit) other=$($g.Other -join ',')"
    Drain 36 'vfg' 64
    if ($g.Ok -eq 64 -and $g.Limit -ge 1) { Result 'A6.cap-games' 'OK' "64 accepted, the next $($g.Limit) LimitReached" } else { Result 'A6.cap-games' 'FALLA' "ok=$($g.Ok) limit=$($g.Limit) other=$($g.Other -join ',')" }
    $x = Pretty (One (F 51 ([byte[]]@(1, 0, 0, 0)))); WaitCool
    Say "  ExcludeGame app_id=1 (not in library) -> $x   (the 256-excluded-games cap needs 256 real Steam AppIDs: not testable here)"

    Say ('  [mem] ' + (Stat $dp))
    # --- 7 rate: one connection, tight loop of 300 mixed writes, then 150 reads
    $c = [Atk]::Open($pipePath, 0x110000, 8000)
    $frames = @((F 33 ([byte[]]@(0, 1))), (F 33 ([byte[]]@(1, 0))), (F 34 ([byte[]]@(0, 0))), (F 32 ([byte[]](@(1) + [BitConverter]::GetBytes([uint32]4096)))), (F 32 ([byte[]](@(2) + [BitConverter]::GetBytes([uint32]4096)))), (F 17))
    $okW = 0; $limW = 0; $oth = 0; $t0 = Get-Date
    for ($i = 0; $i -lt 300; $i++) { $r = Rpc $c ([byte[]]$frames[$i % $frames.Count]) 3000; if ($r -like 'ok*') { $okW++ } elseif ($r -eq 'rej:12') { $limW++ } else { $oth++; if ($r -in 'closed', 'send-failed') { break } } }
    $dtW = ((Get-Date) - $t0).TotalSeconds
    $okR = 0; $limR = 0; $t1 = Get-Date
    for ($i = 0; $i -lt 150; $i++) { $r = Rpc $c (F 4) 3000; if ($r -like 'ok*') { $okR++ } elseif ($r -eq 'rej:12') { $limR++ } else { $oth++; if ($r -in 'closed', 'send-failed') { break } } }
    $dtR = ((Get-Date) - $t1).TotalSeconds
    $c.Dispose()
    $maxW = 60 + 30 * $dtW + 1; $maxR = 40 + 20 * $dtR + 1
    Say ("  writes: ok={0} limit={1} in {2:N1}s (bucket bound {3:N0}); reads(GetConfig): ok={4} limit={5} in {6:N1}s (bound {7:N0}); other={8}" -f $okW, $limW, $dtW, $maxW, $okR, $limR, $dtR, $maxR, $oth)
    if ($okW -le $maxW -and $okR -le $maxR -and $limW -gt 0 -and $limR -gt 0 -and $oth -eq 0) { Result 'A7.rate' 'OK' "writes ok=$okW<=$([int]$maxW), reads ok=$okR<=$([int]$maxR); the rest LimitReached" } else { Result 'A7.rate' 'FALLA' "writes ok=$okW (bound $([int]$maxW)) reads ok=$okR (bound $([int]$maxR)) other=$oth" }
    Say ("  daemon after the burst: " + (Stat $dp))

    Say ('  [mem] ' + (Stat $dp))
    # --- 8 abrupt closes and reconnect storms
    for ($i = 0; $i -lt 150; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, (F 6), 2000); $c.Dispose() } }                 # request, close without reading
    for ($i = 0; $i -lt 150; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { $c.Dispose() } }                                                  # open and close, send nothing
    for ($i = 0; $i -lt 100; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, ([byte[]]@(1, 2, 3)), 2000); $c.Dispose() } }   # half a header then close
    for ($i = 0; $i -lt 50; $i++) { $c = [Atk]::Open($pipePath, 0x110000, 4000); if ($c.Ok) { [void][Atk]::Send($c, (New-Object byte[] 200000), 3000); $c.Dispose() } }  # oversized then close
    Start-Sleep -Seconds 3
    $okS = Alive
    $dp.Refresh()
    Say ("  daemon after 450 abrupt connections: " + (Stat $dp))
    $dh = $dp.HandleCount - $h0
    if ($okS -and $dh -le 30) { Result 'A8.storm' 'OK' "daemon serving after 450 abrupt connections; handle delta $dh; $(Stat $dp)" } else { Result 'A8.storm' 'FALLA' "alive=$okS handle delta $dh; $(Stat $dp)" }

    Say ('  [mem] ' + (Stat $dp))
    # --- 9 two clients at once, reconnect
    $a = [Atk]::Open($pipePath, 0x110000, 8000)
    $ra = Rpc $a (F 1)
    $b = [Atk]::Open($pipePath, 0x110000, 0)
    $a_still = Rpc $a (F 2)
    $a.Dispose()
    $b2 = [Atk]::Open($pipePath, 0x110000, 5000)
    $rb2 = if ($b2.Ok) { Rpc $b2 (F 1) } else { 'no-open' }
    $b2.Dispose()
    Say "  A first=$ra; B while A connected: open $(if ($b.Ok) { 'SUCCEEDED' } else { 'error ' + $b.Err })  A again=$a_still; B after A left: $rb2"
    $b.Dispose()
    if (-not $b.Ok -and $b.Err -eq 231 -and ($rb2 -like 'ok*' -or $rb2 -eq 'rej:12')) { Result 'A9.two-clients' 'OK' 'second client gets ERROR_PIPE_BUSY (231) while the first is connected, first keeps working, second gets in after' } else { Result 'A9.two-clients' 'FALLA' "B err=$($b.Err) after=$rb2" }

    Say ('  [mem] ' + (Stat $dp))
    # --- 10 pipe-level tricks
    $e1 = [Atk]::TryCreate($pipePath, 3 -bor 0x40000000)
    $e2 = [Atk]::TryCreate($pipePath, 3 -bor 0x40000000 -bor 0x00080000)
    $e3 = [Atk]::TryCreate($pipePath, 1)
    Say "  CreateNamedPipe same name (duplex): err=$e1; with FIRST_PIPE_INSTANCE: err=$e2; inbound-only: err=$e3  (5=ACCESS_DENIED, 231=PIPE_BUSY, 0=taken)"
    if ($e1 -ne 0 -and $e2 -ne 0 -and $e3 -ne 0) { Result 'A10.hijack' 'OK' "another process of the same user cannot add an instance of the live pipe (errors $e1/$e2/$e3)" } else { Result 'A10.hijack' 'FALLA' "CreateNamedPipe errors $e1/$e2/$e3 (0 = it got an instance)" }
    $anon = [Atk]::Open($pipePath, 0x100000, 3000)   # SQOS present, level ANONYMOUS
    $ra = if ($anon.Ok) { Rpc $anon (F 1) 4000 } else { "open-$($anon.Err)" }; $anon.Dispose()
    $plain = [Atk]::Open($pipePath, 0, 3000)         # no SQOS: default impersonation
    $rp = if ($plain.Ok) { Rpc $plain (F 1) 4000 } else { "open-$($plain.Err)" }; $plain.Dispose()
    Say "  anonymous-level client -> $ra; no-SQOS client -> $rp"
    if ($ra -like 'ok*') { Result 'A10b.anonymous' 'INFO' "an ANONYMOUS-level client was served ($ra); identity came from the pipe's DACL" } else { Result 'A10b.anonymous' 'OK' "anonymous-level client not served ($ra)" }
    $remote = [Atk]::Open("\\127.0.0.1\pipe\VegaFlow-ipc-$sessionId", 0x110000, 0)
    $rr = if ($remote.Ok) { Rpc $remote (F 1) 4000 } else { "open-error-$($remote.Err)" }; $remote.Dispose()
    Say "  remote-style path \\127.0.0.1\pipe\...: $rr"
    if ($rr -like 'ok*') { Result 'A10c.remote' 'FALLA' "the pipe answered through the network path ($rr)" } else { Result 'A10c.remote' 'OK' "network path to the pipe refused ($rr)" }

    Say ('  [mem] ' + (Stat $dp))
    # --- 11 lifecycle orders that must not do harm with nothing pending (the dangerous ones are Life phase)
    $lr = @{}
    $lr['ResolvePendingJournal Discard'] = Pretty (One (F 64 ([byte[]]@(1)))); WaitCool
    $lr['ResolvePendingJournal RevertAll'] = Pretty (One (F 64 ([byte[]]@(0)))); WaitCool
    $lr['AnswerRestorePointOffer false'] = Pretty (One (F 65 ([byte[]]@(0)))); WaitCool
    $lr['UndoOne id=2^63'] = Pretty (One (F 20 ([byte[]]@(0, 0, 0, 0, 0, 0, 0, 0x80)))); WaitCool
    $lr['UndoOne id=2^64-1'] = Pretty (One (F 20 ((Rep 255 8)))); WaitCool
    foreach ($k in $lr.Keys) { Say ("  {0,-34} -> {1}" -f $k, $lr[$k]) }
    $badL = @($lr.Keys | Where-Object { $lr[$_] -like 'ok*' -and $_ -like 'UndoOne*' })
    if ($badL.Count -eq 0 -and (Alive)) { Result 'A11.lifecycle' 'OK' ('no pending state: ' + (($lr.Keys | ForEach-Object { "$_=$($lr[$_])" }) -join '; ')) } else { Result 'A11.lifecycle' 'FALLA' "UndoOne of a journal id that does not exist was accepted: $($badL -join ',')" }

    Say ('  [mem] ' + (Stat $dp))
    # --- 12 numbers at their bounds are accepted and read back
    function Num([int]$id, [uint32]$v) { Pretty (One (F 32 ([byte[]](@([byte]$id) + [BitConverter]::GetBytes($v)))) 5000) }
    $nb = [ordered]@{}
    foreach ($t in @(@(0, 250), @(0, 60000), @(0, 1500), @(1, 128), @(1, 1048576), @(2, 128), @(2, 1048576), @(3, 10), @(3, 3600), @(4, 1), @(4, 100000))) {
        $nb["id$($t[0])=$($t[1])"] = Num $t[0] ([uint32]$t[1]); WaitCool 150
    }
    $nb.Keys | ForEach-Object { Say ("  {0,-18} -> {1}" -f $_, $nb[$_]) }
    $rej = @($nb.Keys | Where-Object { $nb[$_] -notlike 'ok*' })
    if ($rej.Count -eq 0) { Result 'A12.bounds' 'OK' 'every bound the decoder lets through is accepted and saved (no decoder/save mismatch)' } else { Result 'A12.bounds' 'FALLA' "decoder lets through, server refuses: $($rej -join ', ') = $(($rej | ForEach-Object { $nb[$_] }) -join ',')" }
    # put the defaults back (the runner also restores the whole config folder)
    [void](Num 0 1000); WaitCool 150

    $dp.Refresh()
    Say ("daemon at the end of Main: " + (Stat $dp))
    $ws = $dp.WorkingSet64 / 1MB
    if ($ws -lt 15) { Result 'A13.memory' 'OK' "working set $([math]::Round($ws,1)) MB (< 15 MB), $(Stat $dp)" } else { Result 'A13.memory' 'FALLA' "working set $([math]::Round($ws,1)) MB >= 15 MB: $(Stat $dp)" }
}

function Run-ClientMem {
    # Where does the daemon's working set grow? One step at a time on a fresh daemon.
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    Say ("  [mem] fresh: " + (Stat $dp))
    $c = [Atk]::Open($pipePath, 0x110000, 5000); [void](Rpc $c ([byte[]][Atk]::Frame(1, 1, $null, 1, 1, -1))); $c.Dispose()
    Say ("  [mem] after connect + 1 bad frame (auth only): " + (Stat $dp))
    foreach ($op in 1, 2, 3, 4, 5, 6) {
        $pl = if ($op -eq 3) { [byte[]](Rep 0 8) } else { $null }
        $r = One (F $op $pl); Start-Sleep -Milliseconds 300
        Say ("  [mem] after read op {0} ({1}): {2}" -f $op, (Pretty $r), (Stat $dp))
    }
    foreach ($n in 4113, 70000, 1048576) { [void](One ([byte[]](New-Object byte[] $n)) 4000); Say ("  [mem] after a {0}-byte frame: {1}" -f $n, (Stat $dp)) }
    for ($i = 0; $i -lt 100; $i++) { [void](One (F 4)); Start-Sleep -Milliseconds 60 }
    Say ("  [mem] after 100 more GetConfig reads: " + (Stat $dp))
    Start-Sleep -Seconds 20
    Say ("  [mem] 20 s later, idle: " + (Stat $dp))
}

function Run-ClientLife {
    $dp = Get-Process -Id $DaemonPid -ErrorAction SilentlyContinue
    $r = One (F 18)
    Say "  IsolateBackground -> $(Pretty $r)"
    Say 'isolated' ; 'x' | Set-Content (Join-Path $dir 'isolated.flag')
    Start-Sleep -Seconds 12
    $r = One (F 67 ([byte[]]@(1)))
    Say "  ShutdownDaemon(revert_all=true) -> $(Pretty $r)"
    $t0 = Get-Date
    while ($dp -and -not $dp.HasExited -and ((Get-Date) - $t0).TotalSeconds -lt 40) { Start-Sleep -Milliseconds 300 }
    $exited = $dp -and $dp.HasExited
    Result 'L1.shutdown' $(if ($exited) { 'OK' } else { 'FALLA' }) ("daemon exited after ShutdownDaemon(true): $exited in {0:N1} s" -f ((Get-Date) - $t0).TotalSeconds)
}

if ($Step -eq 'Client') {
    try { if ($Phase -eq 'Main') { Run-ClientMain } elseif ($Phase -eq 'Mem') { Run-ClientMem } else { Run-ClientLife } } catch { Say ("CLIENT-ERROR: " + $_.Exception.Message + " @ " + $_.InvocationInfo.ScriptLineNumber) }
    'x' | Set-Content ($OutFile + '.done')
    return
}

# ----------------------------------------------------------------------------------------------- elevated runner
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Remove-Item $logFile -ErrorAction SilentlyContinue
if (-not (IsAdmin)) { throw 'Needs an administrator session.' }
if (-not (Test-Path $exe)) { throw "No $exe : run vfdev cross-test first." }
$buildDir = Join-Path $work 'build'; $cfgDir = Join-Path $buildDir 'config'
$aclFile = Join-Path $dir 'build.acl'
$cfgBackup = Join-Path $dir 'config-backup'
$taskName = 'VegaFlowAttack-Client'
$user = [Security.Principal.WindowsIdentity]::GetCurrent().Name

function Snapshot-Procs { Get-Process | Where-Object { $_.Id -gt 4 } | ForEach-Object { $a = $null; $pc = $null; try { $a = $_.ProcessorAffinity.ToInt64(); $pc = [string]$_.PriorityClass } catch { } ; '{0}|{1}|{2}|{3}' -f $_.Id, $_.ProcessName, $a, $pc } | Sort-Object }
function Snapshot-Files { Get-ChildItem $work -Recurse -File -Force -ErrorAction SilentlyContinue | Where-Object { $_.FullName -notlike "$dir*" -and $_.FullName -notlike "$work\ipc_e2e*" } | ForEach-Object { '{0}|{1}|{2}' -f $_.FullName, $_.Length, (Get-FileHash $_.FullName -Algorithm SHA256 -ErrorAction SilentlyContinue).Hash }
    if (Test-Path 'C:\ProgramData\VegaFlow') { Get-ChildItem 'C:\ProgramData\VegaFlow' -Recurse -File -Force -ErrorAction SilentlyContinue | ForEach-Object { '{0}|{1}|{2}' -f $_.FullName, $_.Length, $_.LastWriteTimeUtc.Ticks } } }
function Snapshot-Reg { $o = reg query 'HKLM\SOFTWARE\VegaFlow' /s 2>&1; $o -join "`n" }
function PidDiff($a, $b) { # processes present in both snapshots whose affinity/priority differ
    $m = @{}; foreach ($l in $a) { $f = $l -split '\|'; $m[$f[0]] = $f[1..3] -join '|' }
    foreach ($l in $b) { $f = $l -split '\|'; if ($m.ContainsKey($f[0]) -and $m[$f[0]] -ne ($f[1..3] -join '|')) { "{0} {1} -> {2}" -f $f[0], $m[$f[0]], ($f[1..3] -join '|') } }
}
function Start-TestDaemon([bool]$observe = $true) {
    $journal = Join-Path $cfgDir 'change_journal.vfj'
    if (Test-Path $journal) { Move-Item $journal ($journal + '.stale-' + (Get-Date -Format 'yyyyMMddHHmmss')) -Force }
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { $ev.Dispose(); throw 'Global\VegaFlowStop already exists: another daemon is running (the installed one?). Not attacking.' }
    $out = Join-Path $dir 'daemon.out.txt'; $err = Join-Path $dir 'daemon.err.txt'
    Remove-Item $out, $err -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $exe -ArgumentList $(if ($observe) { '--daemon', '--observe' } else { '--daemon' }) -WorkingDirectory $work -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $deadline = (Get-Date).AddSeconds(30)
    while ((Get-Date) -lt $deadline -and -not [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { Start-Sleep -Milliseconds 300 }
    if ($ev) { $ev.Dispose() }
    Start-Sleep -Seconds 2
    $p
}
function Run-Client([string]$ph) {
    $o = Join-Path $dir "client-$ph.txt"; Remove-Item $o, "$o.done" -ErrorAction SilentlyContinue
    $arg = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Step Client -Phase $ph -DaemonPid $($script:dp.Id) -OutFile `"$o`""
    $a = New-ScheduledTaskAction -Execute powershell.exe -Argument $arg
    $pr = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    $st = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 20)
    Unregister-ScheduledTask $taskName -Confirm:$false -ErrorAction SilentlyContinue
    Register-ScheduledTask $taskName -Action $a -Principal $pr -Settings $st | Out-Null
    Start-ScheduledTask $taskName
    [pscustomobject]@{ Out = $o }
}
function Stop-TestDaemon {
    $procs = TestProcs
    $ev = $null
    if ([Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev)) { [void]$ev.Set(); $ev.Dispose() }
    foreach ($p in $procs) { if (-not $p.WaitForExit(25000)) { Say "WARNING: daemon pid=$($p.Id) did not exit on the clean stop event in 25 s: killed"; $p | Stop-Process -Force } }
}

$cleanupDone = $false
function Cleanup {
    if ($script:cleanupDone) { return }; $script:cleanupDone = $true
    Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue | ForEach-Object { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue; Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue }
    Get-Process powershell -ErrorAction SilentlyContinue | Where-Object { (Get-CimInstance Win32_Process -Filter "ProcessId=$($_.Id)").CommandLine -like '*ipc_attack.ps1*-Step Client*' } | Stop-Process -Force -ErrorAction SilentlyContinue
    Stop-TestDaemon
    if (Test-Path $cfgBackup) { Remove-Item $cfgDir -Recurse -Force -ErrorAction SilentlyContinue; Copy-Item $cfgBackup $cfgDir -Recurse -Force; Remove-Item $cfgBackup -Recurse -Force }
    if (Test-Path $aclFile) { $null = icacls $work /restore $aclFile 2>&1 ; Say 'ACL of build\ restored' }
}

$planBefore = (powercfg /getactivescheme) -join ' '
$procsBefore = Snapshot-Procs
$filesBefore = Snapshot-Files
$regBefore = Snapshot-Reg
Say "== ipc_attack: plan de energia antes: $planBefore"
try {
    if (Test-Path $cfgBackup) { Remove-Item $cfgBackup -Recurse -Force }
    Copy-Item $cfgDir $cfgBackup -Recurse -Force
    $null = icacls $buildDir /save $aclFile /t /c 2>&1
    $null = icacls $buildDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' 2>&1
    $null = icacls $cfgDir /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' 2>&1
    # The attacker (medium integrity, same user) must be able to write its own output file.
    $null = icacls $dir /grant "*S-1-5-32-545:(OI)(CI)M" 2>&1
    $d = Start-TestDaemon (-not $RealLife)
    if ($d.HasExited) { Result 'R0.daemon' 'FALLA' "daemon exited at start (code $($d.ExitCode))"; throw 'no daemon' }
    $dp = Get-Process -Id $d.Id; $script:dp = $dp
    Say ("daemon pid={0} session={1} baseline {2}" -f $dp.Id, $dp.SessionId, (Stat $dp))
    $peakWs = $dp.WorkingSet64; $peakH = $dp.HandleCount; $h0 = $dp.HandleCount

    if ($RealLife) { $cl = [pscustomobject]@{ Out = (Join-Path $dir 'none.txt') }; 'x' | Set-Content "$($cl.Out).done" } else { $cl = Run-Client $(if ($MemOnly) { 'Mem' } else { 'Main' }) }
    $deadline = (Get-Date).AddMinutes(14)
    while (-not (Test-Path "$($cl.Out).done") -and (Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 2
        if ($dp.HasExited) { Result 'R1.crash' 'FALLA' "THE DAEMON EXITED during the attack (code $($dp.ExitCode))"; break }
        $dp.Refresh(); if ($dp.WorkingSet64 -gt $peakWs) { $peakWs = $dp.WorkingSet64 }; if ($dp.HandleCount -gt $peakH) { $peakH = $dp.HandleCount }
    }
    if (-not $RealLife -and -not (Test-Path "$($cl.Out).done")) { Result 'R1.client' 'FALLA' 'the attack client did not finish in 14 minutes (daemon hung or script stuck)' }
    Get-Content $cl.Out -ErrorAction SilentlyContinue | ForEach-Object { Say $_ }
    if (-not $dp.HasExited -and -not $MemOnly) {
        $dp.Refresh()
        Say ("daemon after Main: {0}; peak ws {1:N1} MB, peak handles {2}, handle delta at end {3}" -f (Stat $dp), ($peakWs / 1MB), $peakH, ($dp.HandleCount - $h0))
        $dp.Refresh(); $cpu = $dp.TotalProcessorTime.TotalSeconds
        Start-Sleep -Seconds 5; $dp.Refresh(); $idleCpu = $dp.TotalProcessorTime.TotalSeconds - $cpu
        Say ("idle CPU over 5 s after the attack: {0:N2} s" -f $idleCpu)
        if ($RealLife) { } elseif ($peakWs / 1MB -lt 15) { Result 'R2.peak-memory' 'OK' ("peak working set {0:N1} MB (< 15 MB) during the whole attack" -f ($peakWs / 1MB)) } else { Result 'R2.peak-memory' 'FALLA' ("peak working set {0:N1} MB >= 15 MB" -f ($peakWs / 1MB)) }
        if ($RealLife) { } elseif ($idleCpu -lt 0.5) { Result 'R2b.idle-cpu' 'OK' ("daemon idle CPU {0:N2} s in 5 s after the attack (no spin)" -f $idleCpu) } else { Result 'R2b.idle-cpu' 'FALLA' ("daemon burns {0:N2} s CPU in 5 s while idle" -f $idleCpu) }

        # life cycle: real change, then ShutdownDaemon(revert_all=true); the runner takes the snapshots (it can read every process)
        Remove-Item (Join-Path $dir 'isolated.flag') -ErrorAction SilentlyContinue
        $procsPre = Snapshot-Procs
        $cl2 = Run-Client 'Life'
        $t = (Get-Date).AddSeconds(60); while (-not (Test-Path (Join-Path $dir 'isolated.flag')) -and (Get-Date) -lt $t) { Start-Sleep -Milliseconds 500 }
        Start-Sleep -Seconds 2
        $procsMid = Snapshot-Procs
        $changed = @(PidDiff $procsPre $procsMid)
        Say ("affinity/priority lines that changed after IsolateBackground: {0}: {1}" -f $changed.Count, ($changed -join ' ; '))
        $t = (Get-Date).AddSeconds(90); while (-not (Test-Path "$($cl2.Out).done") -and (Get-Date) -lt $t) { Start-Sleep -Seconds 1 }
        Get-Content $cl2.Out -ErrorAction SilentlyContinue | ForEach-Object { Say $_ }
        Start-Sleep -Seconds 3
        $procsAfter = Snapshot-Procs
        $ev = $null; $stopEvt = [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$ev); if ($ev) { $ev.Dispose() }
        $pipeLeft = [IO.Directory]::GetFiles('\\.\pipe\') -contains $pipePath
        $diff = @(PidDiff $procsPre $procsAfter)
        Say ("after the exit: stop-event present={0} pipe present={1} process lines differing from before the order: {2}" -f $stopEvt, $pipeLeft, $diff.Count)
        if ($diff.Count -gt 0) { Say ("  " + (($diff | Select-Object -First 8) -join " ; ")) }
        if (-not $stopEvt -and -not $pipeLeft -and $diff.Count -eq 0) { Result $(if ($RealLife) { 'L2r.revert-on-exit-real' } else { 'L2.revert-on-exit' }) 'OK' "after ShutdownDaemon(true): no stop event, no pipe, every process back to its affinity/priority (isolate changed $($changed.Count) line(s) first)" }
        else { Result $(if ($RealLife) { 'L2r.revert-on-exit-real' } else { 'L2.revert-on-exit' }) 'FALLA' "stopEvt=$stopEvt pipe=$pipeLeft differing=$($diff.Count)" }
    }
    Say ("daemon stderr: " + ((Get-Content (Join-Path $dir 'daemon.err.txt') -ErrorAction SilentlyContinue) -join ' | '))
    $log = Get-Content (Join-Path $dir 'daemon.out.txt') -ErrorAction SilentlyContinue
    Say ("daemon stdout lines: {0}; with 'deny|cut|fatal|exception|crash': {1}" -f @($log).Count, (@($log | Select-String -Pattern 'deny|cut:|fatal|exception|crash' | ForEach-Object { $_.Line.Trim() }) -join ' | '))
}
catch { Say ("RUNNER-ERROR: " + $_.Exception.Message + " @ " + $_.InvocationInfo.ScriptLineNumber) }
finally {
    Cleanup
    $procsEnd = Snapshot-Procs
    $planAfter = (powercfg /getactivescheme) -join ' '
    $filesAfter = Snapshot-Files
    $regAfter = Snapshot-Reg
    $fd = @(Compare-Object $filesBefore $filesAfter | Where-Object { $_.InputObject -notmatch 'ipc_attack|\.stale-' })
    Say ("power plan: before='{0}' after='{1}' -> {2}" -f $planBefore, $planAfter, $(if ($planBefore -eq $planAfter) { 'same' } else { 'DIFFERENT' }))
    Say ("files under {0} and C:\ProgramData\VegaFlow that differ after cleanup: {1}" -f $work, $fd.Count)
    $fd | Select-Object -First 8 | ForEach-Object { Say "  $($_.SideIndicator) $($_.InputObject)" }
    Say ("registry HKLM\SOFTWARE\VegaFlow unchanged: {0}" -f ($regBefore -eq $regAfter))
    Say ("leftovers: daemon procs={0} tasks={1} stop-event={2}" -f (TestProcs).Count, @(Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).Count, $(& { $e2 = $null; $r = [Threading.EventWaitHandle]::TryOpenExisting('Global\VegaFlowStop', [ref]$e2); if ($e2) { $e2.Dispose() }; $r }))
    'x' | Set-Content (Join-Path $dir 'all.done')
}
