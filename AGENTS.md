# Agent instructions

## The project

Lares is a Windows 11 project first: a native app in C and C++ (Win32, Direct2D and DirectWrite, no UI framework) that checks and manages a PC and its devices. Its window has an Overview, live Hardware readings, Xbox controllers (the work of the retired Padlight extension), Bluetooth headphones, a keyboard and a mouse, AirDrop with iPhones, iPads and Macs, remote play with Tailscale, Sunshine and Moonlight, and Settings. It also has a desktop shell of its own (top bar, dock, launcher, Files and viewers), every part off until it is turned on. `README.md` describes the features; `docs/WINDOWS.md`, `docs/SHELL.md` and `docs/SAFETY.md` say what is confirmed and what is not.

The Linux app, a native GNOME app in C with GTK 4 under `src/`, is where Lares began. Its development is paused (owner decision, issue #124): new work goes to Windows unless an issue says otherwise. Its code stays, and every pull request still builds and tests it, so don't break it.

Lightness is a requirement. Nothing reads hardware unless something on screen or a setting needs it; nothing polls what can be watched; nothing blocks the main thread, so slow reads go to a worker thread. Measure before and after a change that could cost memory, CPU or GPU.

- **Windows targets:** own memory of about 15 to 30 MB for the window, 2 to 4 MB for `lares-pad.exe`, about 25 MB for `lares-shell.exe` at rest, and under 1 MB for `lares-guard.exe`. No shell process loads Direct3D, WebView2, Chromium or .NET. No kernel driver.
- **Linux targets:** around 30 MB for the window and under 1 MB for the helper.

It is an independent project, not affiliated with Microsoft, Apple, Tailscale, LizardByte or Moonlight. Windows and Xbox are trademarks of Microsoft; AirDrop is a trademark of Apple.

Never describe something as working or complete unless a recorded check establishes it. A build is not proof that the window behaves, and a simulated controller is not proof that real hardware behaves.

## Layout

### Windows

| Path | Contents |
| :--- | :--- |
| `win/src/main.cpp`, `win/src/cli.cpp`, `win/src/ui.cpp`, `win/src/ui_*.cpp`, `win/src/theme.cpp`, `win/src/font.cpp` | `lares.exe`: start-up, the command line (`lares home`, `remote`, `status`, `restore`, `undo`, `--section`, `--safe`), and the window with its pages, drawn with Direct2D on a software target |
| `win/src/hw.cpp`, `win/src/devices.cpp`, `win/src/hid_win.cpp`, `win/src/pad.cpp`, `win/src/remote.cpp`, `win/src/config.cpp` | What the pages show and change: hardware readings; Bluetooth audio, the HyperX mouse and the Logitech G715 over HID; controllers through XInput; the screen, Sunshine and Tailscale; the settings files |
| `win/src/helper_main.cpp`, `win/src/helper.cpp`, `win/src/livelight.cpp` | `lares-pad.exe`, the background helper: tray icon, controller alerts, keep-awake and the keyboard lighting it plays live |
| `win/src/share_win.cpp`, `win/src/ble_wake.cpp` | AirDrop's end in `lares.exe`: the session with `lares-share.exe` and the Bluetooth LE wake-up |
| `win/share/`, `win/third_party/` | `lares-share.exe`, AirDrop on Windows without WSL: an RTL8188EU driver over WinUSB ported from Linux `rtl8xxxu` (GPL-2.0-only), `src/awdl`'s node, lwIP for IPv6, Schannel, and `src/airdrop` and `src/share.c` in C++ (`docs/WINDOWS.md`) |
| `win/shell/`, `win/src/shell_prefs.cpp`, `win/src/shell_service.cpp`, `win/src/programs.cpp`, `win/src/share_bridge.cpp`, `win/src/indicators.cpp`, `win/src/filetypes_reg.cpp`, `win/tests/shell_test.cpp`, `win/tests/shell_draw_test.c`, `win/bench/` | The Windows shell, opt-in and off by default: its drawing layer (GDI+ and Lares' own ClearType blending), `lares-shell.exe` with the top bar and dock under `lares-guard.exe`, the launcher, popups and tools, `lares-view.exe` (viewers) and `lares-files.exe` (Files), which start on demand, the bar's AirDrop panel on `ShareManager` and device indicators on Lares' own detection, Lares offered for Markdown and pictures through the change journal and end with their last window, its settings in `shell.ini`, the switches in Settings, programs found the way Windows finds them, and the drawing engine bench (`docs/SHELL.md`). Check a build with `lares-shell --isolated` or `--snapshot DIR`, `lares-view --snapshot DIR` and `lares-files --snapshot DIR`, which hide nothing, reserve no space and use made-up files, or with `LARES_SHELL_ISOLATED=1`, which keeps every window off the screen |
| `win/guard/`, `win/tests/guard_test.c`, `win/tests/test_shell.c` | Crash safety on Windows: `lares-guard.exe`, which gives the Windows taskbar back when the bar or the guard itself stops, the shell's side of it, and their tests with a stand-in bar and taskbar (`docs/SAFETY.md`). The tests never touch the PC's own taskbar unless run with `--real` |
| `win/journal/`, `win/src/changes.cpp`, `win/tests/journal_test.c` | The change journal on Windows: every Windows setting Lares changes, but for the few `docs/SAFETY.md` lists, goes through `lares_journal_change`, which writes and flushes the value before to disk first, and one `lares_journal_undo` serves Settings, `lares undo`, the guard and the uninstaller (`docs/SAFETY.md`) |
| `win/crash/`, `win/src/crash_view.cpp`, `win/tests/crash_test.c` | Local crash reports on Windows: written on the PC only, scrubbed of private details before they are written, never sent; Settings shows and copies the newest (`docs/SAFETY.md`) |
| `win/CMakeLists.txt`, `win/tests/` | The Windows build and its tests, run by `ctest` |
| `tools/measure.ps1`, `docs/GAINS.md` | The Windows before and after measurement (memory, processes, idle processor and graphics use, start-up entries, named programs), its method and the measured results |

The Windows build also compiles `src/art.c`, `src/awdl/node.c` and `src/awdl/frame.c` from the Linux app. The rest of `win/` is a port, so a change to a device protocol has to be made on both sides.

### Linux (paused)

| Path | Contents |
| :--- | :--- |
| `src/main.c`, `src/window.c` | Start-up, the command line (`lares home`, `remote`, `status`, `restore`, `--section`), the window, its sidebar and lazily built sections |
| `src/widgets.c` | Lares' own widgets: pixel icons, the spring-driven switch and sidebar highlight, wrap, clamp, meters and graphs |
| `src/overview.c`, `src/hardware.c`, `src/hardware_view.c` | Overview, and the hardware readings with their section |
| `src/devices.c`, `src/hyperx.c`, `src/hidpp.c`, `src/keylight.h`, `src/device_view.c` | Bluetooth, battery and USB input devices from BlueZ, UPower and sysfs, with their model and connection; HyperX mouse batteries and settings over hidraw; Logitech keyboard brightness, lighting, dim and lights-off timers and startup and shutdown effects over HID++, kept on the keyboard or played live; and the Headphones, Keyboard and Mouse sections |
| `src/pad/` | The controller core, shared with the helper and free of GTK: detection, batteries, nicknames, evdev input, rumble and Find, the programs using a pad, pairing, settings and the background features |
| `src/pad_view.c`, `src/pad_picture.c`, `src/pad_map.c`, `src/pad_service.c` | The Controller section, its live pixel-art picture and the picture's map (`data/pad/controller.txt`), and switching the helper and the addon |
| `src/share.c`, `src/share_view.c` | The Share section: AirDrop with Apple devices, the Wi-Fi card lent to `lares-awdl`, and the Allow step |
| `src/airdrop/` | AirDrop above the link, GLib only: plists, CPIO, gzip and DVZip, HTTP, mDNS, the Bluetooth LE wake-up, and the TLS receiver and sender |
| `src/awdl/` | `lares-awdl`, the libc-only AWDL link program that holds `CAP_NET_ADMIN` and `CAP_NET_RAW` (`docs/AIRDROP.md`) |
| `src/remote_model.c`, `src/remote_view.c` | Remote play: the screen, Sunshine and Tailscale, the Home and Remote modes, and the setup guide |
| `src/settings_view.c` | The Settings section: Run in the background and the top-bar icon |
| `src/helper/lares-pad.c`, `src/helper/livelight.c` | The background helper and its D-Bus interface for the addon, and the keyboard lighting it plays live |
| `tests/unit.c`, `tests/addon.mjs` | Unit tests on plain data, and on the addon's controller picture under Node, run by `make check` |
| `tests/awdl.c`, `tests/formats.c`, `tests/discovery.c`, `tests/share.c` | AirDrop's tests: AWDL frames, the formats, mDNS and Bluetooth LE, and whole transfers over TLS on loopback |
| `tools/pad-map.py` | Draws the controller picture's map from the artwork; needs Pillow and NumPy, building doesn't |
| `tools/hidpp-probe.py` | Lists a Logitech device's HID++ 2.0 features and lighting state behind its receiver, with read requests only |

### Both

| Path | Contents |
| :--- | :--- |
| `data/` | Artwork, the bundled Monocraft font and the controller's map (`data/pad/controller.txt`), which both apps use; and, for Linux, the stylesheet, the desktop file, the helper's unit and the addon (`data/addon/`) |
| `tools/privacy-gate.mjs`, `tools/privacy-allow.txt` | The privacy gate the Checks workflow runs over tracked files, commits and built Windows programs, and its exceptions (`CONTRIBUTING.md`) |
| `.github/` | Issue form, PR template, the Checks and Project tracking workflows |

## Commands

### Windows

It needs CMake 3.20, Visual Studio 2022 or its Build Tools, and the Windows 11 SDK. Run these from the repository's folder:

```powershell
cmake -S win -B win/build -A x64
cmake --build win/build --config Release
ctest --test-dir win/build -C Release --output-on-failure
```

The programs land in `win/build/Release`. `ctest` uses a stand-in taskbar and made-up data. The compiler is Microsoft's, so on Linux none of this runs: there, the *Windows build and tests* job of the Checks workflow is the only check of Windows code.

### Linux

`make`, `make check`, `make install` (into `~/.local`, no administrator rights), `make uninstall`. `LARES_CSS=data/style.css` loads the stylesheet from disk.

### Both

`LARES_DRY_RUN=1` makes Lares pretend every change and keep its own settings; `LARES_SECTION=controller` opens on a section; `LARES_COLOR_SCHEME=dark` forces dark. `node tools/privacy-gate.mjs` runs the privacy gate.

## Working well here

- Start from the active issue, then read only the files involved.
- Try changes in a dry run, never the real session: a real run switches screens, services and Bluetooth devices. The installed copy of Lares is single-instance, so close it before running a test copy.
- On Windows, never set `LARES_TEST_REAL_TASKBAR=1` or `LARES_TEST_REAL_FILETYPES=1` on a PC someone uses. They make the tests hide its real taskbar and change its real file types, and only the Checks workflow sets them, on a throwaway machine.
- On Windows, every setting of Windows' own that Lares changes goes through the change journal. `docs/SAFETY.md` lists the few that don't, and why.
- On Linux, a hidden GNOME Shell with its own settings and buses also works for trying changes. A GNOME Shell started by the user's session loads new or changed top-bar addons only at the next log-in, and Lares' stylesheet sits above a user's `gtk.css` on purpose.

## Private data

Bluetooth addresses, serial numbers, Tailscale addresses and machine names, personal paths, logs that contain them, and account credentials stay out of commits, issues, PRs and pictures. Sunshine's state file also holds its login: Lares only checks whether its device list is empty, and nothing else from it is ever kept, logged or shown.

## Tracking and delivery

Every change (code, bug fixes, enhancements, docs, research and repository operations) belongs to an issue with a milestone in `NahuelGenchi/lares`, reused or created before editing. Every work item gets its own new branch created from the latest `origin/main`: `<type>/<issue>-<slug>` (`feat`, `fix`, `enh`, `docs`, `research`, `ops`). Never reuse a branch for a second item, never mix two issues on one branch, and never push to `main`. Use `type: summary (#N)` commits. PRs follow `.github/pull_request_template.md`: a standalone `Closes #N` line, the issue's milestone, and `Refs #N` for unfinished parent work. Decisions, exact changed paths and blockers go in the issue or PR. See `CONTRIBUTING.md` and `docs/TRACKING.md`.

## Final report

Report the issue, the PR and what changed. Keep these separate: the Windows build and tests, `make check`, window checks (how Lares ran, which sections, light or dark, and the outcome, or "none run"), shell, helper and addon checks, hardware checks, and the source/diff review scope.
