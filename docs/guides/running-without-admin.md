# Running without administrator rights

**Reader:** people. Reviewed 2026-12-01.

**In short:** Two programs: an administrator daemon makes every change, and a normal-user window only asks it, over a private channel, to do things.

For example, when you press "Purge memory" in the window, the window sends one fixed order to the daemon, and the daemon does the work.

## Why it is split in two

Windows asks for administrator rights (the UAC prompt, "Do you want to allow this app to make changes?") for the whole life of a program that has them. A window that only draws numbers and buttons does not need that power, so it no longer has it. Only the daemon keeps it, and the daemon accepts a short, closed list of requests.

Two terms used below:

- **Named Pipe**: a named channel between two programs on the same computer, like a mailbox with a fixed name. Here it is `\\.\pipe\VegaFlow-ipc-<session number>`, one per Windows session.
- **Integrity level**: Windows marks each process as Low, Medium or High. A normal program runs at Medium; an elevated one runs at High. The rules in [Security, section 4](./security.md#4-the-window-without-administrator-rights) use it.

## The two processes

| Process | Command | Rights | What it does |
|---|---|---|---|
| Daemon | `vegaflow_daemon.exe --daemon` | Administrator (elevated) | Makes the changes, runs the background loop, answers the window over the pipe |
| Window | `vegaflow_daemon.exe --gui` | Normal user | Draws the window, sends orders, reads the state the daemon reports |

The window never writes to the registry, the power plan or a process itself. Each time it needs a change, it sends one order from a list of 28 and reads the answer. Example: to show the RAM figure, it asks for a status snapshot once in a while; the daemon sends the numbers back.

One of those orders is the "Resolución interna (este juego)" row of Ajustes. The row appears only while a game is open; it saves the Unreal internal resolution for that game's `.exe` in `config.json` (`unreal_internal_resolution_per_game`), and the global value stays as the fallback. The window only sends the order: the daemon accepts it only for the game it detects at that moment.

## How they start

There are three ways, and the first two need no action from you:

1. **From the window, by itself.** If the window finds no daemon, it starts one through the scheduled task `VegaFlow` that the installer leaves. There is no UAC prompt. If the task is not there, the window falls back to the UAC prompt of the Activar button. On a standard account the task gives a daemon without elevated rights, which is not covered here.
2. **At logon (installer with `-Autostart`).** The same task also gets a logon trigger, so the daemon is already there when you open the window. The task names `--daemon` explicitly, so the autostart does not depend on what a run without options does.
3. **By hand.** Open PowerShell as administrator in the folder of the program and run `.\build\vegaflow_daemon.exe --daemon`.

Then open the window with `--gui`. Opening the window never changes the system, and it shows a UAC prompt only when the task is missing.

**Closing the window** stops the daemon and gives everything back, without asking. Closing it is the only thing that does this: the daemon stays up while the window is open.

**The APU mode is remembered.** When you switch the APU mode in the window (Balanced or GPU-PRIORITY), the daemon saves the choice in `config.json` as `apu_gpu_priority_at_start` (true or false, false by default). The next time the daemon starts, it applies the last mode you chose, unless it is in safe mode. Giving everything back does not erase the key: it is what you want, not a change that was applied.

## Command-line options

| Option | Effect |
|---|---|
| `--gui` | The window as a client of the daemon. It never asks for administrator rights. It needs a running daemon, and offers to start one |
| `--daemon` | The daemon, said out loud. It serves the pipe the window uses |
| `--no-ipc` | The daemon does not serve the pipe. The window then cannot connect. Only valid for the daemon |
| `--ipc` | Still accepted for old scripts. It changes nothing: the daemon serves the pipe by default. Together with `--once` or `--dry-run` it is an error |

Options that cannot be combined with `--gui`, and why. The window only asks the daemon, so these make no sense with it; the program stops with a usage error:

| Option | Use instead |
|---|---|
| `--observe` | `--daemon --observe` (the daemon decides, not the window) |
| `--elevate` | Not available: the window never elevates |
| `--dry-run` | `--dry-run` on its own, or `--daemon --dry-run` |
| `--once` | Not available with the window |
| `--monitor` | `--monitor` on its own |
| `--no-ipc` | Not available: the window needs the pipe |

`--daemon` cannot be combined with `--gui` or `--monitor`.

## Closing the window

When you close the window, it asks what to do with the changes still active:

- **Leave it active.** The window closes; the daemon keeps running and optimizing in the background.
- **Give everything back and turn the daemon off.** The window sends `ShutdownDaemon` with `revert_all`: the daemon undoes every change it made, then exits. Use this when you want the computer exactly as it was.

Tick **Don't ask again** to remember your choice. It is saved in a small file in `%LOCALAPPDATA%\VegaFlow\` (a broken or unknown file is ignored and the question comes back).

The daemon never shows a dialog itself. If it finds something to ask at start-up (an unclean previous exit, or the offer to create a Windows restore point), it reports that in its status, and the window shows the question.

## When something does not work

| You see | Likely cause | What to do |
|---|---|---|
| The window says there is no daemon | The daemon is not running | Open the window again (it starts the daemon through the task), or reinstall to recreate the task, or start `--daemon` as administrator |
| You refused the UAC prompt (only shown when the `VegaFlow` task is missing) | The daemon did not start | Nothing changes on the system; start the daemon again when you are ready |
| The window cannot connect for a while | Another process holds the pipe's only slot | Wait and retry; close the other program |

## Evidence

The commands that check this change on the test laptop (Windows 11, real session) are listed below. Their output is not recorded yet, so each cell says so; a result is added only when the command has been run and its output pasted here.

| Command | Result |
|---|---|
| `scripts/remote/ipc_e2e.sh All` (elevated daemon, unelevated window, rejections, impostor, cleanup) | pendiente de evidencia |
| `scripts/remote/vfdev cross-test` (C++ suite, cross-compiled from the Mac) | pendiente de evidencia |
| `cd rust/vegaflow-core && cargo test` (Rust rules, on the Mac) | pendiente de evidencia |

Not measured: the memory and CPU of the two processes together, the time the window takes to connect, and the delay of each order. See [Verification status](../measurements/verification-status.md).

## Related

- [Security, section 4](./security.md#4-the-window-without-administrator-rights): how the pipe is protected, the closed list of orders, and the known residual risks.
- [Daemon and CLI](./usage-and-features/daemon-and-cli.md): every option with its effect.
- [Install and uninstall](./install-and-uninstall.md): the installer that creates the autostart task.
