# Background disk reader in Octopath Traveler II: normal versus very low I/O priority (2026-12-05)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding whether VegaFlow lowers the disk priority of background processes that read heavily (idea I2 (b) of the plan).

![Bars of average FPS and 1 % Low: no reader 29.80; reader at normal I/O 28.87; reader at very low I/O 28.87](img/i2-disco-fondo.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report.

## What was measured

- **Input:** Octopath open on the desktop with its factory `Engine.ini` (`vfdev octo Conditions=keep Prefix=i2r Captures=1 Seconds=30 Warmup=0 Leave=1`, job `j20261205T091227-e89e1a`, scene check 29.4 FPS), daemon off.
- **Background load:** a separate process reads in a loop a 2 GB file of random data with `FILE_FLAG_NO_BUFFERING` (every read goes to the disk, never to the cache), at about 1.4 GB/s (~87 to 90 GB per capture).
- **Conditions**, rotated in each round (3 rounds, 9 captures of 60 s, PresentMon, 5 s of warm-up):
  - `none`: no reader.
  - `base`: reader at normal I/O priority, set to 2 explicitly (read back: 2). A process started by the job runner inherits the low priority (1); the first run (`j20261205T080147-efb399`) measured that one without noticing and was repeated.
  - `io`: the same reader at very low I/O priority (`NtSetInformationProcess` class 33 = 0, read back: 0). It is the only thing that would change I2 (b).
- Each capture starts a new reader, so the priority does not carry over from one capture to the next.
- Command: `scripts/remote/vfdev run disk-bg Reps=3 Seconds=60` (job `j20261205T091547-0a4e5b`, script `scripts/remote/jobs/disk_bg.ps1`).

## Results

| Capture | Average FPS | 1 % Low | Reader (MB) | Game (MB) |
|---|---|---|---|---|
| none 1 / 2 / 3 | 29.85 / 29.76 / 29.80 | 27.35 / 25.90 / 27.29 | — | 0 |
| base 1 / 2 / 3 | 28.87 / 28.85 / 28.89 | 26.35 / 26.24 / 26.21 | 89 589 / 89 333 / 89 516 | 0 to 3.4 |
| io 1 / 2 / 3 | 28.86 / 28.86 / 28.88 | 26.03 / 26.27 / 26.36 | 86 970 / 86 505 / 86 641 | 0 to 3.4 |

`vfdev frames` (confidence interval by blocks of frames):

- **base versus io:** average FPS +0.03 %, grouped 1 % Low +0.26 % (IC95 −1.2 % to +1.9 %, crosses zero): no difference; it is well below the limit and the sample is also short.
- **none versus base:** average FPS +3.20 % (non-overlapping ranges: 29.76–29.85 versus 28.85–28.89), grouped 1 % Low +2.06 % (IC95 −1.7 % to +4.6 %). The tool marks it "does not count" because there are 3 captures shorter than 120 s; the average FPS repeats the same as in the first run (−3.16 %).

## Reading

- **Before:** no measurement; the idea assumed the background disk competes with the game.
- **Now:** the reader does take ~1 FPS from the game, but lowering its disk priority does not give it back: at priority 0 the reader reads only 3 % less than at 2 (about 86.7 GB versus 89.5 GB per capture). The game barely asks for disk in this scene (0 to 3.4 MB per capture), so there is no queue for the priority to order: the cost does not come from the disk queue. Where it comes from was not measured (the reader's CPU was not logged); the likely cause is CPU and memory bandwidth, because on an APU the copy from disk to RAM shares that memory with the GPU.
- **Label: measured, no gain** for the still scene. I2 (b) will not be built.

## I2 (a): the daemon in Windows background mode

- **Ruled out without an FPS measurement, by upper bound:** at rest the daemon uses 0.1 % of a core (594 to 609 ms of CPU in 10 min, measured in E2.4, see [Verification status](./verification-status.md)). `PROCESS_MODE_BACKGROUND_BEGIN` could only give back to the game a part of that, far below the 1 % that `vfdev frames` can see. In exchange, it risks the daemon taking longer to notice the game.
- The figure is at rest, without the game; with the game open, the daemon's CPU was not measured.

## Limits

- The scene with the factory `Engine.ini` seems capped near 30 FPS (very low deviation in `none`): an effect smaller than the cap might not show.
- Level loads and streaming were not measured, which is exactly when the game does read disk and the priority might help.
- 3 captures per condition in a single job; no temperature.

## Wrap-up

- `vfdev run octo-close` closed the game and returned the `Engine.ini` (SHA-256 `678E18A4…F817B`, same as the original). The daemon was left off for the next measurements of the same day.
- Files on the Mac: `build/i2/dbg-*.csv` and `.json` (outside git).
