#!/bin/bash
# ipc_e2e.sh STEP [KEYS]: runs scripts/remote/jobs/ipc_e2e.ps1 (Step A|B|C|D|E|N|U|K|All) in the desktop session of the laptop, elevated,
# through a scheduled task (the same context as a WinBridge session-1 job), and prints its output. Use this while `ipc-e2e`
# is not in the deployed manifest (deploy needs VFJOB_RUNNER_SHA256); with it, `vfdev run ipc-e2e Step=A` does the same.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
set -a; . "$HERE/.env"; set +a
STEP="${1:?uso: ipc_e2e.sh A|B|C|D|E|N|U|K|All [KEYS] [X,Y]}"; KEYS="${2:-}"; CLICK="${3:-}"
case "$STEP" in A|B|C|D|E|N|U|K|All) ;; *) echo "paso invalido"; exit 1 ;; esac
case "$KEYS" in *[!0-9,{}A-Z^+]*) echo "teclas invalidas"; exit 1 ;; esac
ssh -q -i "$VFJOB_KEY" -o BatchMode=yes "$VFJOB_HOST" 'if not exist C:\dev\vf-run\ipc_e2e mkdir C:\dev\vf-run\ipc_e2e' >/dev/null 2>&1
scp -q -i "$VFJOB_KEY" -o BatchMode=yes "$HERE/jobs/ipc_e2e.ps1" "$VFJOB_HOST:C:/dev/vf-run/ipc_e2e/ipc_e2e.ps1" || exit 1
ps="\$ErrorActionPreference='Stop'; \$d='C:\\dev\\vf-run\\ipc_e2e'; \$o=\"\$d\\run-$STEP.txt\"; Remove-Item \$o,\"\$d\\done-$STEP\" -ea 0
\$u=[Security.Principal.WindowsIdentity]::GetCurrent().Name
\$arg='-NoProfile -ExecutionPolicy Bypass -Command \"& { & ''C:\\dev\\vf-run\\ipc_e2e\\ipc_e2e.ps1'' -Step $STEP -Keys ''$KEYS'' -Click ''$CLICK'' *> ''' + \$o + '''; ''x'' | Set-Content ''' + \$d + '\\done-$STEP'' }\"'
\$a=New-ScheduledTaskAction -Execute powershell.exe -Argument \$arg
\$p=New-ScheduledTaskPrincipal -UserId \$u -LogonType Interactive -RunLevel Highest
\$s=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 9)
Unregister-ScheduledTask VegaFlowE2E-Run -Confirm:\$false -ea 0
Register-ScheduledTask VegaFlowE2E-Run -Action \$a -Principal \$p -Settings \$s | Out-Null
Start-ScheduledTask VegaFlowE2E-Run
\$t=(Get-Date).AddSeconds(560); while(-not (Test-Path \"\$d\\done-$STEP\") -and (Get-Date) -lt \$t){Start-Sleep 2}
Unregister-ScheduledTask VegaFlowE2E-Run -Confirm:\$false -ea 0
if(Test-Path \$o){Get-Content \$o}else{'sin salida'}"
enc="$(printf '%s' "$ps" | iconv -f UTF-8 -t UTF-16LE | base64 | LC_ALL=C tr -d '\n')"
ssh -q -i "$VFJOB_KEY" -o BatchMode=yes "$VFJOB_HOST" "powershell -NoProfile -EncodedCommand $enc" 2>&1 | LC_ALL=C tr -d '\r' | grep -v 'CLIXML\|^<'
