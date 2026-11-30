#!/bin/bash
# ipc_attack2.sh start PHASE [SEED] [slow] | wait PHASE | stop
# Second-pass amplified attack on the GUI<->daemon pipe (test build C:\dev\vf-run). Runs scripts/remote/jobs/ipc_attack2.ps1
# elevated in the desktop session through a scheduled task. Never touches C:\ProgramData\VegaFlow.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
set -a; . "$HERE/.env"; set +a
CMD="${1:?uso: ipc_attack2.sh start Proto|Cap|Slow|Restricted|Life|CtrlC|Lifecycle|Mem|Purge [SEED] [slow] [observe] | wait PHASE | stop}"
SSH=(ssh -q -i "$VFJOB_KEY" -o BatchMode=yes "$VFJOB_HOST")
run_ps() { local enc; enc="$(printf '%s' "$1" | iconv -f UTF-8 -t UTF-16LE | base64 | LC_ALL=C tr -d '\n')"; "${SSH[@]}" "powershell -NoProfile -EncodedCommand $enc" 2>&1 | LC_ALL=C tr -d '\r' | grep -v 'CLIXML\|^<'; }
case "$CMD" in
start)
    PHASE="${2:?falta la fase}"; SEED="${3:-0}"; SLOW="${4:-}"; OBS="${5:-}"
    case "$PHASE" in Proto|Cap|Slow|Restricted|Life|CtrlC|Lifecycle|Mem|Purge) ;; *) echo "fase invalida"; exit 1 ;; esac
    case "$SEED" in ''|*[!0-9]*) echo "SEED invalido"; exit 1 ;; esac
    "${SSH[@]}" 'if not exist C:\dev\vf-run\ipc_attack2 mkdir C:\dev\vf-run\ipc_attack2' >/dev/null 2>&1
    scp -q -i "$VFJOB_KEY" -o BatchMode=yes "$HERE/jobs/ipc_attack2.ps1" "$VFJOB_HOST:C:/dev/vf-run/ipc_attack2/ipc_attack2.ps1" || exit 1
    EXTRA=""; [ "$SLOW" = slow ] && EXTRA="$EXTRA -SlowPath"; [ "$OBS" = observe ] && EXTRA="$EXTRA -Observe"
    run_ps "\$ErrorActionPreference='Stop'; \$d='C:\\dev\\vf-run\\ipc_attack2'; Remove-Item \"\$d\\done-$PHASE\",\"\$d\\run-$PHASE.log\" -ea 0
\$u=[Security.Principal.WindowsIdentity]::GetCurrent().Name
\$a=New-ScheduledTaskAction -Execute powershell.exe -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\\dev\\vf-run\\ipc_attack2\\ipc_attack2.ps1 -Step Run -Phase $PHASE -SeedExcluded $SEED $EXTRA'
\$p=New-ScheduledTaskPrincipal -UserId \$u -LogonType Interactive -RunLevel Highest
\$s=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 30)
Unregister-ScheduledTask VegaFlowAttack2-Run -Confirm:\$false -ea 0
Register-ScheduledTask VegaFlowAttack2-Run -Action \$a -Principal \$p -Settings \$s | Out-Null
Start-ScheduledTask VegaFlowAttack2-Run; 'started $PHASE'"
    ;;
wait)
    PHASE="${2:?falta la fase}"
    run_ps "\$d='C:\\dev\\vf-run\\ipc_attack2'; \$t=(Get-Date).AddSeconds(520); while(-not (Test-Path \"\$d\\done-$PHASE\") -and (Get-Date) -lt \$t){Start-Sleep 3}
if(Test-Path \"\$d\\done-$PHASE\"){'DONE'; Unregister-ScheduledTask VegaFlowAttack2-Run -Confirm:\$false -ea 0}else{'RUNNING'}
if(Test-Path \"\$d\\run-$PHASE.log\"){Get-Content \"\$d\\run-$PHASE.log\"}"
    ;;
stop)
    run_ps 'Stop-ScheduledTask VegaFlowAttack2-Run -ea 0; Unregister-ScheduledTask VegaFlowAttack2-Run -Confirm:$false -ea 0; "stopped"'
    ;;
*)
    echo "uso: ipc_attack2.sh start Proto|Cap|Slow|Restricted|Life|CtrlC|Lifecycle|Mem|Purge [SEED] [slow] [observe] | wait PHASE | stop"; exit 1 ;;
esac
