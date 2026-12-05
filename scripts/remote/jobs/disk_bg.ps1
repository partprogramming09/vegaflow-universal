<#
.SYNOPSIS
    I2 step 0: measures whether a background disk reader hurts the open game, and whether very low I/O priority on that reader helps.
.DESCRIPTION
    Needs the game already open on the desktop (octo Conditions=keep Leave=1 leaves Octopath there) and the daemon off.
    Writes one 2 GB data file once, then measures the game with PresentMon under three conditions, rotated each round:
      none : no background reader
      base : a reader process reading the file in a loop with FILE_FLAG_NO_BUFFERING (every read goes to the disk, never the cache),
             set to I/O priority Normal (2) explicitly, since a reader started by the job runner inherits Low (1)
      io   : the same reader with I/O priority Very Low (NtSetInformationProcess class 33 = 0), the only thing I2(b) would change
    A new reader process starts for each capture, so a priority never carries over. Prints one row per capture: label, average FPS,
    1% Low, 0.1% Low, frametime deviation, MB the reader read, MB the game read and the reader's I/O priority read back.
    The finally block stops the reader and deletes the data file.
.PARAMETER Reps
    Rounds; each round measures the three conditions.
.PARAMETER Seconds
    Duration of each PresentMon capture.
.PARAMETER Process
    Game executable name without .exe.
#>
param(
    [ValidateRange(1, 6)][int]$Reps = 3,
    [ValidateRange(10, 300)][int]$Seconds = 60,
    [ValidatePattern('^[A-Za-z0-9_.-]{1,64}$')][string]$Process = 'Octopath_Traveler2-Win64-Shipping'
)

$ErrorActionPreference = 'Stop'
$bench = Join-Path $PSScriptRoot 'bench.ps1'
$resultsDir = Join-Path (Split-Path $PSScriptRoot) 'bench\results'
$work = 'C:\ProgramData\VegaFlow\diskbg'
$data = Join-Path $work 'big.bin'
$readerPs1 = Join-Path $work 'reader.ps1'
$sizeMb = 2048

Add-Type -Namespace VF -Name Io -MemberDefinition @'
[DllImport("ntdll.dll")] public static extern int NtSetInformationProcess(IntPtr h, int cls, ref int info, int size);
[DllImport("ntdll.dll")] public static extern int NtQueryInformationProcess(IntPtr h, int cls, ref int info, int size, out int ret);
'@

if (Get-CimInstance Win32_Process -Filter "Name='vegaflow_daemon.exe'" | Where-Object { $_.CommandLine -match '(^|\s|")--daemon(\s|"|$)' }) { throw 'El daemon esta corriendo; esta prueba es con el daemon apagado.' }
if (-not (Get-Process $Process -ErrorAction SilentlyContinue)) { throw "El juego $Process no esta abierto (abrelo con octo Conditions=keep Leave=1)." }
$freeMb = [math]::Floor((Get-PSDrive C).Free / 1MB)
if ($freeMb -lt ($sizeMb + 4096)) { throw "Poco espacio en C: ($freeMb MB libres)." }

New-Item -ItemType Directory -Force -Path $work | Out-Null
# The reader: unbuffered sequential reads of 1 MB into a page-aligned buffer, looping over the file until killed.
@'
param([string]$Path)
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class VfReader {
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern IntPtr CreateFileW(string n, uint a, uint s, IntPtr sec, uint d, uint f, IntPtr t);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool ReadFile(IntPtr h, IntPtr b, uint n, out uint r, IntPtr o);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool SetFilePointerEx(IntPtr h, long d, IntPtr np, uint m);
  [DllImport("kernel32.dll")] static extern IntPtr VirtualAlloc(IntPtr a, UIntPtr s, uint t, uint p);
  public static void Run(string path) {
    IntPtr h = CreateFileW(path, 0x80000000, 1, IntPtr.Zero, 3, 0x20000000 | 0x08000000, IntPtr.Zero);
    if (h == new IntPtr(-1)) throw new Exception("CreateFile " + Marshal.GetLastWin32Error());
    IntPtr buf = VirtualAlloc(IntPtr.Zero, new UIntPtr(1u << 20), 0x3000, 0x04);
    while (true) {
      uint got;
      if (!ReadFile(h, buf, 1u << 20, out got, IntPtr.Zero)) throw new Exception("ReadFile " + Marshal.GetLastWin32Error());
      if (got == 0) SetFilePointerEx(h, 0, IntPtr.Zero, 0);
    }
  }
}
"@
[VfReader]::Run($Path)
'@ | Set-Content -LiteralPath $readerPs1 -Encoding UTF8

# Returns ReadTransferCount of a process in bytes (0 when it is gone).
function Get-ReadBytes($procId) {
    $w = Get-CimInstance Win32_Process -Filter "ProcessId=$procId" -ErrorAction SilentlyContinue
    if ($w) { [double]$w.ReadTransferCount } else { 0.0 }
}

$reader = $null
function Stop-Reader { if ($script:reader) { Stop-Process -Id $script:reader.Id -Force -ErrorAction SilentlyContinue; $null = $script:reader.WaitForExit(10000); $script:reader = $null } }

try {
    if (-not (Test-Path -LiteralPath $data) -or (Get-Item -LiteralPath $data).Length -ne ($sizeMb * 1MB)) {
        # Random data so nothing below (compression, zero-page tricks) shortcuts the reads.
        $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
        $chunk = New-Object byte[] (1MB)
        $fs = [IO.File]::Open($data, 'Create', 'Write', 'None')
        try { for ($i = 0; $i -lt $sizeMb; $i++) { $rng.GetBytes($chunk); $fs.Write($chunk, 0, $chunk.Length) } } finally { $fs.Dispose() }
        "datos=$data mb=$sizeMb"
    }
    $game = Get-Process $Process | Sort-Object WorkingSet64 -Descending | Select-Object -First 1
    $names = @('none', 'base', 'io')
    for ($i = 1; $i -le $Reps; $i++) {
        $order = for ($k = 0; $k -lt $names.Count; $k++) { $names[($k + $i - 1) % $names.Count] }
        foreach ($c in $order) {
            $prio = 'n/a'
            if ($c -ne 'none') {
                $script:reader = Start-Process powershell.exe -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $readerPs1, '-Path', $data -WindowStyle Hidden -PassThru
                Start-Sleep -Seconds 3
                if ($script:reader.HasExited) { throw "El lector termino solo (codigo $($script:reader.ExitCode))." }
                $v = if ($c -eq 'io') { 0 } else { 2 }
                $st = [VF.Io]::NtSetInformationProcess($script:reader.Handle, 33, [ref]$v, 4); if ($st -ne 0) { throw ('NtSetInformationProcess 0x{0:X8}' -f $st) }
                $q = -1; $ret = 0
                if ([VF.Io]::NtQueryInformationProcess($script:reader.Handle, 33, [ref]$q, 4, [ref]$ret) -eq 0) { $prio = $q }
            }
            Start-Sleep -Seconds 2
            $r0 = if ($script:reader) { Get-ReadBytes $script:reader.Id } else { 0.0 }
            $g0 = Get-ReadBytes $game.Id
            $label = "dbg-$c-$i"
            & $bench -Process "$Process.exe" -Label $label -Seconds $Seconds -WarmupSeconds 5 | Out-Null
            $rMb = if ($script:reader) { [math]::Round(((Get-ReadBytes $script:reader.Id) - $r0) / 1MB) } else { 0 }
            $gMb = [math]::Round(((Get-ReadBytes $game.Id) - $g0) / 1MB, 1)
            Stop-Reader
            $res = Get-Content (Get-ChildItem (Join-Path $resultsDir "$label-*.json") | Select-Object -Last 1).FullName -Raw | ConvertFrom-Json
            '{0},{1},{2},{3},{4},lector_mb={5},juego_mb={6},io_prio={7}' -f $label, $res.avg_fps, $res.fps_1pct_low, $res.fps_0_1pct_low, $res.frametime_stddev_ms, $rMb, $gMb, $prio
        }
    }
} finally {
    Stop-Reader
    Remove-Item -LiteralPath $data, $readerPs1 -Force -ErrorAction SilentlyContinue
}
