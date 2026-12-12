# WebView2 window prototype versus the current Win32 window (2026-12-04)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding whether the `--gui` window moves to a web interface (WebView2 + TypeScript) or stays on Win32/GDI (phase A3 of the plan).

![Memory bars: working set 26.4 MB in Win32 versus 309.4 MB in WebView2; private 6.5 MB versus 67.8 MB](img/webview2-prototipo.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## What was tested

A throwaway prototype, deleted after the decision: its code (`prototypes/webview2/`, `scripts/build/fetch-webview2.sh` and the remote job `webproto`) lived on the branch `arq-a3` and is not in `main`. It is a C++ `.exe` that hosts WebView2 and shows an HTML/JS page written in TypeScript. The "Request status" button sends a message to the C++ host, which asks the daemon for the real `Status` command over the pipe (the same client `src/windows/ipc_pipe_client*` that `--gui` uses) and returns the response in JSON to the page.

Three questions:

1. **Does it compile with MinGW, without MSVC?** Yes. `VF_WEBPROTO=1 bash scripts/build/build-cross.sh` produces `build/vf_webview_proto.exe`. `WebView2Loader.dll` is loaded at run time (`LoadLibraryW`/`GetProcAddress`) and the COM handlers are written by hand, without WRL. The SDK comes from the NuGet package `Microsoft.Web.WebView2` 1.0.4314.35, with the SHA-256 pinned in `scripts/build/fetch-webview2.sh`.
2. **Does the round trip page → C++ → daemon → page work?** Yes, with real daemon data (capture below).
3. **How much memory and startup time does it cost?** See "Results".

## How it was measured

- Test laptop (Ryzen 5 4600H + Vega 6, 16 GB), WebView2 Runtime 158.0.4370.61.
- The installed daemon does not open the pipe, because it is a version prior to F6. So the installed daemon was stopped and the test daemon (`build/vegaflow_daemon.exe --daemon --observe`) was started in session 1, with a temporary scheduled task. When finished, the task was deleted and the installed daemon was started again.
- **WebView2:** remote job `webproto` (`scripts/remote/jobs/webproto.ps1`), launched without elevation in session 1. It opens the prototype and waits for the first screen and the `roundtrip ok`. Then it adds the working set and private memory of the exe and of all its child `msedgewebview2.exe` processes, and closes. Reference job: `j20261205T013246-325b50`.
- **Win32/GDI:** the current `--gui` window, measured with the job `gui-mem` (a single process). The three readings gave almost the same result (26.11 / 26.30 / 26.39 MB of working set). The table uses the last one, taken with the warning dialogs already closed.
- Working set = physical memory the process occupies, including DLLs shared with others. Private = the part that is only its own (private working set). The fairest figure for comparison is private.

## Results

| Window | Processes | Working set (MB) | Private (MB) | First screen |
|---|---|---|---|---|
| Win32/GDI (`--gui`) | 1 | 26.39 | 6.54 | (not measured) |
| WebView2 (prototype) | 7 | 309.38 | 67.78 | 398 ms (cold: 850 ms) |
| Ratio | ×7 | ×11.7 | ×10.4 | |

Breakdown of the prototype (working set / private, MB):

| Process | Working set | Private |
|---|---|---|
| `vf_webview_proto.exe` | 19.60 | 2.04 |
| `msedgewebview2` (browser) | 114.18 | 24.07 |
| `msedgewebview2` | 63.86 | 21.17 |
| `msedgewebview2` | 49.88 | 10.58 |
| `msedgewebview2` | 33.23 | 5.76 |
| `msedgewebview2` | 19.07 | 2.66 |
| `msedgewebview2` | 9.56 | 1.50 |

- Round trip of `Status` (page → daemon → page): 28 ms in the job log and 22 to 24 ms on screen.
- Earlier repetitions of the same job: first screen 850 ms (the first time, cold), then 380 and 395 ms. Working set between 310 and 313 MB and private between 68 and 69 MB, so the figure is stable.
- The exe itself uses little (2 MB private). Almost all the memory belongs to the Edge engine that WebView2 starts separately.

### Captures

![WebView2 prototype window with real daemon data: CPU Ryzen 5 4600H, GPU AMD Radeon Graphics, RAM 5251 of 15788 MB, no game active, daemon elevated, SandboxGuard active, round trip 23 ms](img/webview2-prototipo-ventana.png)

![Current Win32 window (--gui) on the Home screen: safe mode, machine data and shared memory at 43 %](img/webview2-prototipo-win32.png)

## Reading

- **Viable:** the SDK links with MinGW and the round trip over the pipe works without touching the protocol or the daemon.
- **Cost:** about 10 times more private memory (68 versus 6.5 MB) and 7 processes instead of 1, while the window is open. The daemon does not change: the rule of staying under 15 MB at rest belongs to it, not to the window.
- **Context:** this app's user plays on an APU with memory shared with the graphics. About 60 MB more only weighs while the window is open. If it is closed before playing, it costs nothing during a game.
- **Not measured:** the startup time of the Win32 window, and the CPU use at rest of both.

## Decision

On 2026-12-04 the user chose to stay on Win32/GDI ("Win32, go ahead and fix the black console"). The project rule "GUI Win32/GDI" does not change, and the prototype branch was deleted.
