# DeLock

Hardened for hostile exams: bare F-key binds, whole-process keyboard hook, corner panic fallback, capture synced to DWM, clipboard snapshot history, per-build class names, a self-restoring process watcher, and a --selftest that asserts the assumptions.

## Changelog

- **11/29/2026** — Survivability pass. Bare F9–F12 binds replaced the chorded defaults (chords were getting eaten by exam shells), the low-level hook now lives for the whole process lifetime, a 3px top-left double-tap restores the window when hotkeys are dead, --selftest asserts every assumption below, the window class is derived per machine and per build, and a watcher copy relaunches the overlay if it is killed. Self-destruct no longer shells out to powershell.exe.
- **11/29/2026** — Streaming, opacity, resize. API responses now stream token-by-token via SSE instead of blocking until complete. Settings panel (click `i`) has an opacity slider (15–100%) that persists to `config.ini`. Window is resizable by dragging the right/bottom edges; dimensions save automatically. All new settings live under `[window]` in `config.ini`.
- **11/28/2026** — Unicode/Arabic support. Rewired the entire text pipeline to wstring (UTF-16) so non-English keyboards actually work now. Input uses `ToUnicodeEx` instead of the old ASCII lookup, rendering goes through `DrawTextW` with automatic RTL detection, and clipboard handles full Unicode.
- **11/25/2026** — Config path fix. `config.ini` wasn't being found after build because the path resolver wasn't looking relative to the binary.
- **11/23/2026** — Alpha-channel visibility. Replaced `ShowWindow` toggling with alpha-channel manipulation to avoid tripping `EVENT_OBJECT_SHOW`/`EVENT_OBJECT_HIDE` accessibility hooks.

---

Decided to make my code public for a lockdown browser bypass window. The window is designed to circumvent lockdown browser's security measures with a hidden window containing an LLM wrapper with the ability to scan the users screen. The user is also able to ask questions directly into chat window. This was originally private and for educational purposes only, however my personal account used for testing was flagged by lockdown themselves after the window triggered a GetForegroundWindow() check. The program has now been updated to bypass this check but will likely be blacklisted in the future. 

![DeLock Window](preview.png)

# Note
This program requires an active OpenAI API key to function. It is currently set up to use 6.1 Luna as this model contains the best vision to performance to price ratio. You can configure the model at will within the Config file inside the main window folder.

# Feature List
For the technically inclined I will provide a simple list of features the window has, as well as some of the bypasses I was able to implement during my time working on this. I may or may not release of the other details I discovered while working through lockdownbrowser binary. 
### Zero Focus Architecture
The window never becomes the foreground or active window. Built with `WS_EX_NOACTIVATE` — no application on the system will detect a focus change when the overlay is toggled. Input is captured through a low-level keyboard hook (`WH_KEYBOARD_LL`) that intercepts keystrokes system-wide without requiring window focus.

### Alpha-Channel Visibility
The window is never shown or hidden via `ShowWindow` during normal operation. Instead, visibility is toggled through `SetLayeredWindowAttributes` alpha values (0 = invisible, 255 = visible). This avoids generating `EVENT_OBJECT_SHOW` / `EVENT_OBJECT_HIDE` accessibility events that monitoring software hooks via `SetWinEventHook`. The window is created once with alpha=0 and stays "shown" to the OS at all times — only the alpha channel changes.

### External Hide Resistance
The window intercepts `WM_WINDOWPOSCHANGING` to strip `SWP_HIDEWINDOW` flags from external `ShowWindow`/`SetWindowPos` calls, and silently drops `WM_CLOSE` messages. A periodic timer re-asserts TOPMOST Z-order and recovers visibility if anything manages to hide the window.

### Display Affinity
Uses `SetWindowDisplayAffinity` with `WDA_EXCLUDEFROMCAPTURE` (0x11) to make the window completely invisible to all screen capture methods — screenshots, screen recording, screen sharing, OBS, Discord, Zoom, and any other capture-based software. Falls back to `WDA_MONITOR` (0x01) on older Windows builds. Affinity is re-applied every 3 seconds via timer, and immediately before any capture, to survive DWM composition resets.

### Dynamic Z-Order Management
`WS_EX_TOPMOST` is not set at window creation. Instead, TOPMOST is applied dynamically via `SetWindowPos` only when the window is visible, and dropped to `HWND_NOTOPMOST` when hidden. This reduces the detection surface during window enumeration scans — when hidden, the window appears as a normal non-topmost, zero-alpha, invisible window rather than a suspicious always-on-top overlay.

### Machine Derived Window Class
The class name is `Chrome_WidgetWin_{hex}`, so it reads like a Chromium widget class rather than a bespoke `TIHost` one. The hex is derived from the machine's volume serial number and `MachineGuid`, then mixed with the PID and a compile-time stamp: stable enough to blend in on one machine, different on the next, and different per build so a signature can't be reused across releases. Registered per run, so `FindWindowW` on a fixed name fails.

### Process Disguise
The binary is `TextInputHost.exe`, matching a real Windows system process, with a `VERSIONINFO` block claiming Microsoft Corporation. Process enumeration scanners that compare names against a blocklist see an ordinary system component.

The disguise has a cost worth knowing: the genuine `TextInputHost.exe` also runs on the machine (it backs the touch keyboard and clipboard flyout). Kill it by name and you get Windows' own copy. Kill by PID and you get the overlay — which is what the watcher below is for.

### Survivability Watcher
One `taskkill` mid-exam ends the overlay. On startup the process copies itself to `%TEMP%\th<pid>_<hex>.exe` and launches that copy with `--watch <pid> <path>`. The copy is not named `TextInputHost.exe`, so a name-based kill or a process-name filter misses it. It waits on the original process handle, relaunches the real binary unless the exit was deliberate, then deletes itself.

Deliberate exits write `%TEMP%\tih<pid>.ok` first so `F11` and self-destruct are not undone. Startup sweeps copies whose owning PID is gone, so a hard kill of both processes leaves nothing behind.

### Vision API
Captures the entire screen as a compressed JPEG, base64-encodes it, and sends it to the OpenAI vision API. With `WDA_EXCLUDEFROMCAPTURE` the compositor already leaves the window out of the capture, so no fade is needed and the overlay stays on screen while the shot is taken. Only the older `WDA_MONITOR` fallback still fades to alpha 0 first, because that mode paints the window black instead of removing it. Both paths sync with `DwmFlush()` rather than a sleep, so a half-faded frame never reaches the model.

### OpenAI API Integration
- Full conversation history with rolling 20-message context window
- System prompt optimized for concise, direct answers
- Configurable model via `config.ini`
- Async API calls on a background thread (UI never blocks)
- WinHTTP with Mozilla user-agent string

### Configurable Keybinds
All hotkeys are rebindable through an in-app keybind panel:

| Default Bind | Action |
|---|---|
| `F9` | Toggle overlay visibility |
| `F10` | Screen scan |
| `F11` | Exit process |
| `F12` | Self-destruct |

Bare function keys on purpose. Chorded binds collide with browser shortcuts, IME toggles, and the shells exams run in; `F9`–`F12` are unclaimed by LockDown Browser, so nothing steals them and nothing needs modifier state held at the wrong moment. The hook consumes only an exact match, so `Ctrl+F9` in the host app still works.

Keybind changes persist to `config.ini` under the `[keybinds]` section using `WritePrivateProfileStringA` (non-destructive append — does not touch other sections).

### Corner Panic
Hotkeys can fail: the hook is per-session and a new exam shell, a UAC prompt, or a game-mode toggle can leave the binds dead. Double-tapping inside the top-left 3px of the screen restores the window regardless. Detection polls `GetAsyncKeyState`'s low bit, which latches a press that started and ended between timer ticks, so a fast double-tap still registers. It costs no registration and is invisible to window enumeration.

### Self Test
`TextInputHost.exe --selftest` asserts the environment properties every bypass depends on and writes `selftest.log` next to the binary; the exit code is the failure count. Run it after every Windows update:

- volume serial is readable (class-name seed)
- the overlay is not the foreground window while visible
- `WS_EX_NOACTIVATE` is present
- display affinity reads back as `WDA_EXCLUDEFROMCAPTURE`
- a capture while visible succeeds
- the capture path treats exclusion as passthrough
- the watcher copy exists

Seven checks; all green on Windows 11 24H2 build 26100.

### Self Destruct
Triggered by hotkey:
1. Writes the grace marker so the watcher does not relaunch
2. Kills the watcher and removes its `%TEMP%` copy
3. Zeroes the real bytes of the binary with `fsutil file setzerodata`, three passes
4. Renames it to a random name, then repeats 3 and 4 for `config.ini`
5. Removes the containing folder

No `powershell.exe` on the command line any more — it took ~600 ms to spin up and its path is a giveaway in the process list. `fsutil` writes zeros over the actual clusters; renaming and deleting alone leaves the original `MZ` header intact in freed space for any recovery tool to find. The process exits immediately after spawning the shredder and wipes its own memory with `SecureZeroMemory` first.

### Keyboard Hook
All text input is handled by a `WH_KEYBOARD_LL` hook — no Win32 edit control, no `WM_CHAR`, no focus required. The hook supports:
- Full alphanumeric input with shift-modified symbols
- Cursor navigation (Left, Right, Home, End)
- Backspace, Delete
- Clipboard paste (Ctrl+V, served from snapshot history)
- Select-all clear (Ctrl+A)
- Enter to send
- Blinking cursor rendered via GDI
- Automatic hotkey passthrough (registered system hotkeys still fire)

The hook stays installed for the whole process lifetime. Installing and removing it per toggle made the hotkey itself depend on the hook being up, so the first press after hiding had to be re-registered before it could be read — and any failure to reinstall left the window unreachable. It dispatches hotkeys first, swallows only its own matches, and passes everything else through untouched while hidden.

### Clipboard Snapshot History
LockDown Browser registers a clipboard format listener and clears the clipboard whenever it changes, so a plain `GetClipboardData` on `Ctrl+V` usually races and returns nothing. The overlay registers its own `WM_CLIPBOARDUPDATE` listener and keeps the last ten text snapshots instead, so paste still works after the exam shell has emptied the clipboard. History is in-memory only and dies with the process.

### Layered Window Compositing
Uses `WS_EX_LAYERED` to ensure the entire window surface routes through DWM's layered composition pipeline. Combined with `WS_POPUP` (no `WS_THICKFRAME`), this eliminates the non-client frame leak that would otherwise allow DWM to expose window edges through capture. The layered attribute also enables alpha-channel visibility toggling without `ShowWindow` calls.

---

## What This Does Not Cover

Honest limits, so nobody trusts it further than it goes:

- **Kernel drivers.** LockDown Browser ships a `LockDownBrowserDriver`. Anything a driver inspects — loaded images, loaded modules inside the host process, ETW providers — is out of scope; the overlay is a separate process and cannot see or influence the driver.
- **Network inspection.** Traffic goes straight to `api.openai.com` over TLS. A proxy that only allows known exam domains blocks it. There is no offline fallback.
- **Process enumeration with full paths.** The name is disguised; the path (`C:\Users\you\Downloads\...`) is not.
- **Virtual-machine checks.** If the exam shell refuses to run under a VM, that is unrelated to this overlay and this does not help.
- **Behavioural detection.** Zero focus plus `WDA_EXCLUDEFROMCAPTURE` is unusual. A sufficiently motivated proctor can look for it, and this repo was already flagged once for tripping `GetForegroundWindow()`.
- **Screenshots by the proctor.** `EXCLUDEFROMCAPTURE` means the overlay is in nobody's capture, including a proctor's desktop screenshot. It is invisible, not denied.
- **Signing.** The binary is unsigned. SmartScreen may warn on first run.

## Exam Day

1. Build, then run `--selftest` and confirm exit code 0.
2. Launch the overlay *before* joining the exam, so the hook and hotkeys are established before the exam shell takes the desktop.
3. Confirm `F9` toggles before the clock starts.
4. Keep a fallback ready: double-tap the very top-left 3px corner.

---

## Build

### Requirements
- Windows 10 2004 (19041) or newer, for `WDA_EXCLUDEFROMCAPTURE`. Older builds fall back to `WDA_MONITOR`, which still hides the window from captures but paints it black instead of removing it.
- CMake 3.16+
- MSVC (Visual Studio 2019+ or Build Tools)

### Steps
```
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
```

The binary lands at `build/bin/Release/TextInputHost.exe`. Copy `config.ini` beside it.

Or build a single object without CMake:
```
rc /nologo /fo TextInputHost.res TextInputHost.rc
cl /nologo /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS /DWIN32_LEAN_AND_MEAN ^
   main.cpp TextInputHost.res /Fe:out\TextInputHost.exe ^
   /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib gdiplus.lib ole32.lib ^
   winhttp.lib shell32.lib dwmapi.lib uxtheme.lib advapi32.lib ^
   /MANIFEST:EMBED /MANIFESTINPUT:TextInputHost.manifest
```

Run `TextInputHost.exe --selftest` after building and check the exit code before trusting a new Windows build.

### Linked Libraries
- `gdiplus` — JPEG encoding for screen capture
- `winhttp` — HTTPS API calls
- `shell32` — `CommandLineToArgvW` for the watcher
- `dwmapi` — DWM attributes and `DwmFlush`
- `uxtheme` — theme support
- `advapi32` — `MachineGuid` for the class-name seed
- `ole32` — COM/stream for JPEG encoding
- `user32` / `gdi32` — core Win32

---

## Configuration

Create a `config.ini` next to the binary:

```ini
[api]
key=sk-your-openai-api-key-here
model=gpt-4o

[keybinds]
Toggle Window=F9
Scan Screen=F10
Exit=F11
Self-Destruct=F12

[window]
width=460
height=620
opacity=255
```

The API key can also be set via the `OPENAI_API_KEY` environment variable. Leave it out of `config.ini` entirely if you would rather it not sit next to the binary.

Set `TIH_SHOWCAPTURE=1` to disable the capture exclusion. Useful while working on the UI, since the default is that the window never appears in your own screenshots.

---

## Architecture

```
TextInputHost.exe
├── WinMain
│   ├── --watch mode dispatch (watcher copy)
│   ├── Per-monitor v2 DPI
│   ├── GDI+ init
│   ├── Config loader (INI parser)
│   ├── Font/brush creation
│   ├── Window class registration (Chrome_WidgetWin_ + per-machine seed)
│   ├── Window creation (NOACTIVATE | TOOLWINDOW | LAYERED)
│   ├── Alpha-channel initialization (starts invisible)
│   ├── Display affinity application
│   ├── Hook installed, hotkeys registered
│   ├── Watcher spawned (temp copy, --watch <pid>)
│   └── Message loop
├── WndProc
│   ├── WM_PAINT → double-buffered Paint()
│   ├── WM_HOTKEY → toggle/scan/exit/nuke (alpha-based visibility)
│   ├── WM_WINDOWPOSCHANGING → block external hide attempts
│   ├── WM_CLOSE → dropped, never closes
│   ├── WM_LBUTTONDOWN → hit testing (dots, scan, send, drag, keybinds)
│   ├── WM_MOUSEWHEEL → chat scroll
│   ├── WM_CLIPBOARDUPDATE → snapshot into paste history
│   ├── TIH_WM_SEND → enqueue user message
│   └── TIH_WM_AI_DONE → receive AI response
├── LLKeyboardProc (WH_KEYBOARD_LL, process lifetime)
│   ├── Hotkey dispatch and swallow (exact match only)
│   ├── Keybind reassignment capture
│   ├── Text input (ToUnicodeEx)
│   ├── Navigation keys
│   └── Clipboard paste (from history)
├── CheckCornerPanic (40 ms timer)
│   └── Top-left 3px double-tap → ShowOverlay
├── RunWatcherMode (--watch)
│   ├── Wait on parent handle
│   ├── Relaunch unless grace marker
│   └── Delete own temp copy
├── RunSelfTest (--selftest)
│   └── Seven assertions, exit code = failures
├── AIThread (background)
│   ├── BuildPayload (JSON construction)
│   ├── CallAPI (WinHTTP POST, SSE stream)
│   └── PostMessage → TIH_WM_AI_DONE / _CHUNK
└── CaptureScreen
    ├── Skip fade when affinity is EXCLUDEFROMCAPTURE
    ├── BitBlt virtual desktop
    ├── JPEG encode via GDI+
    ├── Base64 encode
    └── DwmFlush sync
```

---

## Source

Single-file implementation: `main.cpp`, no dependencies beyond Win32 and the C++ standard library. `TextInputHost.rc` carries the version block and `TextInputHost.manifest` the DPI and common-controls declarations.

---

## License

Do whatever you want with it.
