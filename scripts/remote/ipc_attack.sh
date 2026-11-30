#!/bin/bash
# ipc_attack.sh start|wait|stop: runs scripts/remote/jobs/ipc_attack.ps1 (attack client for the GUI<->daemon pipe) on the laptop, elevated,
# through a scheduled task. `start` copies the script and launches it detached; `wait` prints the output when it is done (polls up to ~9 min per call).
# Needs the test build (vfdev cross-test). Never touches C:\ProgramData\VegaFlow.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
set -a; . "$HERE/.env"; set +a
CMD="${1:?uso: ipc_attack.sh start|wait|stop [mem]}"; EXTRA=""; [ "${2:-}" = mem ] && EXTRA="-MemOnly"; [ "${2:-}" = real ] && EXTRA="-RealLife"
SSH=(ssh -q -i "$VFJOB_KEY" -o BatchMode=yes "$VFJOB_HOST")
run_ps() { local enc; enc="$(printf '%s' "$1" | iconv -f UTF-8 -t UTF-16LE | base64 | LC_ALL=C tr -d '\n')"; "${SSH[@]}" "powershell -NoProfile -EncodedCommand $enc" 2>&1 | LC_ALL=C tr -d '\r' | grep -v 'CLIXML\|^<'; }
case "$CMD" in
start)
    "${SSH[@]}" 'if not exist C:\dev\vf-run\ipc_attack mkdir C:\dev\vf-run\ipc_attack' >/dev/null 2>&1
    scp -q -i "$VFJOB_KEY" -o BatchMode=yes "$HERE/jobs/ipc_attack.ps1" "$VFJOB_HOST:C:/dev/vf-run/ipc_attack/ipc_attack.ps1" || exit 1
    run_ps '$ErrorActionPreference="Stop"; $d="C:\dev\vf-run\ipc_attack"; Remove-Item "$d\all.done","$d\ipc_attack.log" -ea 0
$u=[Security.Principal.WindowsIdentity]::GetCurrent().Name
$a=New-ScheduledTaskAction -Execute powershell.exe -Argument "-NoProfile -ExecutionPolicy Bypass -File $d\ipc_attack.ps1 -Step Run '"$EXTRA"'"
$p=New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Highest
$s=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 30)
Unregister-ScheduledTask VegaFlowAttack-Run -Confirm:$false -ea 0
Register-ScheduledTask VegaFlowAttack-Run -Action $a -Principal $p -Settings $s | Out-Null
Start-ScheduledTask VegaFlowAttack-Run; "started"'
    ;;
wait)
    run_ps '$d="C:\dev\vf-run\ipc_attack"; $t=(Get-Date).AddSeconds(520); while(-not (Test-Path "$d\all.done") -and (Get-Date) -lt $t){Start-Sleep 3}
if(Test-Path "$d\all.done"){"DONE"; Unregister-ScheduledTask VegaFlowAttack-Run -Confirm:$false -ea 0}else{"RUNNING"}
if(Test-Path "$d\ipc_attack.log"){Get-Content "$d\ipc_attack.log"}'
    ;;
stop)
    run_ps 'Stop-ScheduledTask VegaFlowAttack-Run -ea 0; Unregister-ScheduledTask VegaFlowAttack-Run -Confirm:$false -ea 0; "stopped"'
    ;;
esac
