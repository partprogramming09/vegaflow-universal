# Heat warning at the end of a session with Octopath Traveler II (2026-12-05)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding the threshold of the `Calor:` warning in the session report, or wanting to know whether the test laptop gets throttled by temperature while playing.

![Temperature between 73 and 83 °C over 15 minutes; % Passive Limit and % Performance Limit fixed at 100 in all 450 samples](img/calor-octopath.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from `assets/2026-12-05-calor-octopath/heatlog.csv`.

## What was measured

- **Question:** does the laptop get throttled by heat in a real session, and in what proportion of samples? The warning threshold (`HEAT_FRACTION_THRESHOLD`, the fraction of samples with a limit from which the report warns) was supposed to come out of this.
- **Input:** Octopath on the desktop (session 1), full preset, daemon off. Every 2 s, the Windows PDH counters `Thermal Zone Information` (% Passive Limit, Throttle Reasons, temperature) and `Processor Information` (% Performance Limit, % Processor Performance). These are the same ones the daemon reads.
- **Daemon:** afterwards, 3 minutes with the build from the F3 branch (`--daemon`, session 1) and the game open. When it stops, it writes the session report.

## Results

| What | Value |
|---|---|
| Samples (15 min, every 2 s) | 450 |
| Temperature | 73 to 83 °C |
| Samples with % Passive Limit < 100 | 0 |
| Samples with % Performance Limit < 100 | 0 |
| Samples with Throttle Reasons ≠ 0 | 0 |

Daemon line in `logs/session_reports.log`:

```
 Calor                 : sin límites (127 muestras)
```

## Reading

- **In this session there was no limit**, neither thermal nor performance: the laptop played at 73–83 °C without cutting the CPU. The warning said the same as the independent log.
- **Threshold label: not measured.** Without a single limit event there is nothing to calibrate it from. The 0.10 (warn if more than 10 % of the samples have a limit) stays provisional and does not come from any external figure.
- What is measured: the whole chain (PDH counters → Rust rule → session report) works in a real session and gives no false warnings.

## Limits

- One scene and one day; room not measured. A longer session, with the charger unplugged or with background load, could indeed get throttled.
- `% Performance Limit` is 100 without heat, so it is not confused with the power mode; it was not tested what it shows when Windows cuts back for battery.

## Wrap-up

- `octo-close` closed the game and returned `Engine.ini` (SHA-256 `678E18A4…F817B`, same as the original). `vfdev run restore` and `vfdev run state`: no differences.
