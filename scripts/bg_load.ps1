<#
.SYNOPSIS
    Chrome background load shared by the measuring jobs (the A/B and the Octopath job).
.DESCRIPTION
    Start-Load opens windowless Chrome on busy.html ('chrome': LoadWorkers workers; 'mix': 3 tabs at a 40% duty cycle plus
    2 processes that endlessly hash system files, like a launcher verifying files). Stop-Load closes only what it started:
    Chrome by its profile folder, the hashing ones by their marker.
    It lives in its own file so ab_loop_task.ps1 and the octo job share one copy instead of two.
#>

# Starts the background load and waits for it to settle.
function Start-Load {
    param(
        [ValidateSet('none', 'chrome', 'mix')][string]$Load = 'none',
        [ValidateRange(1, 12)][int]$LoadWorkers = 6,
        [string]$Dir = 'C:\ProgramData\VegaFlow',
        # Chrome profile folder and busy.html: the user area, not the runner's TEMP (Chrome does not start with WinBridge's protected TEMP).
        [string]$TempDir = (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Temp')
    )
    if ($Load -eq 'none') { return }
    $page = Join-Path $TempDir 'vf-busy.html'
    Copy-Item (Join-Path $Dir 'tools\busy.html') $page -Force
    $query = if ($Load -eq 'mix') { 'n=3&duty=40' } else { "n=$LoadWorkers" }
    Start-Process 'C:\Program Files\Google\Chrome\Application\chrome.exe' -ArgumentList '--headless=new', '--disable-gpu', '--no-first-run', "--user-data-dir=$(Join-Path $TempDir 'vf-chrome-load')", "file:///$($page -replace '\\', '/')?$query" | Out-Null
    if ($Load -eq 'mix') {
        1..2 | ForEach-Object {
            Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile', '-Command', '$vfhashloop = 1; while ($true) { Get-ChildItem C:\Windows\System32 -Filter *.dll -File | Select-Object -First 300 | Get-FileHash -Algorithm SHA256 | Out-Null }' | Out-Null
        }
    }
    Start-Sleep -Seconds 8
}

# Closes only the processes Start-Load started: Chrome ones by their profile folder and hashing ones by their marker.
function Stop-Load {
    Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" | Where-Object { $_.CommandLine -match 'vf-chrome-load' } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" | Where-Object { $_.CommandLine -match 'vfhashloop' } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}
