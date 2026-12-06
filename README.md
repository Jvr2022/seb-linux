<div align="center">
  <img src="assets/icons/safe-exam-browser.png" alt="Safe Exam Browser for Linux logo" width="120" />
</div>

# Safe Exam Browser for Linux

Hey there! This is a community-driven, native Linux version of
Safe Exam Browser. We built it with Qt 6 to give Linux users
a reliable way to take exams without needing a specific OS.

## What is this?

We're trying to make SEB work great on Linux. This client handles all
the important stuff like `.seb` files and special links (`seb://`, `sebs://`),
so you can just focus on your exam.

### Running Everywhere

Safe Exam Browser has options for QtWebEngine and WebKitGTK.
We've also packaged all of the dependencies inside AppImage files so
Safe Exam Browser for Linux really can run anywhere.

## Getting Started

### Prerequisites

> [!NOTE]  
> RISC-V or ARM AppImages are not (yet) available.
> Feel free to build them yourself or contribute to the
> building workflow.

You'll need the usual Qt 6 development tools. If you're on something like RISC-V
where Qt WebEngine isn't around, make sure you've got `libwebkit2gtk-4.1-dev`
and `libgtk-3-dev` installed so we can use the fallback engine.

### How to Build

Note: This is for binary builds, for AppImage builds you can use
prebuilt images or utilize `./scripts/build-release.sh`, the dependencies should
be installed automatically on debian systems. It is recommended to build inside
of a debian system or a debian container.

For binary builds, it's pretty simple:

```bash
./scripts/build.sh
```

You'll find the binary at `build/bin/safe-exam-browser`.

### Running an Exam

Just point it at your `.seb` file:

```bash
./safe-exam-browser-qt-x86_64.AppImage /path/to/my-exam.seb
```

Or use a link:

```bash
./safe-exam-browser-qt-x86_64.AppImage sebs://exam-link.seb
```

### Exams that require kiosk mode or block screen capture

Many exam configurations require Safe Exam Browser to run on its own desktop
(`createNewDesktop`), forbid screen capture (`allowScreenSharing = false`) or
ask for cursor verification (`enableCursorVerification`). On Linux these exams
only start on an isolated exam desktop provided by the
[cage](https://github.com/cage-kiosk/cage) kiosk compositor.

#### One-time setup

1. Install cage: `pacman -S cage` or `apt install cage`.
2. Make sure cage may take over the display from a text console. With
   **polkit** installed (the default on most desktops) this works out of the
   box. Without polkit, use **seatd**: enable the service, add your user to the
   `seat` group, then log out and back in.

   ```bash
   sudo systemctl enable --now seatd
   sudo usermod -aG seat "$USER"
   ```

#### Starting an exam

1. Save your work and switch to a text console, for example `Ctrl+Alt+F3`, and
   log in. Do not start it from a terminal inside your desktop: Safe Exam
   Browser refuses to run in a nested compositor.
2. Start the exam with the launcher:

   ```bash
   safe-exam-browser-kiosk /path/to/my-exam.seb
   ```

   The launcher looks for `safe-exam-browser` next to itself and then in
   `PATH`. To use another binary, such as a source build, set `SEB_BINARY`:

   ```bash
   SEB_BINARY=$PWD/build/bin/safe-exam-browser ./packaging/linux/safe-exam-browser-kiosk /path/to/my-exam.seb
   ```

3. When the exam is over, quit Safe Exam Browser the way the exam allows. cage
   exits with it. While cage runs, `Ctrl+Alt+F1`…`F12` do **not** switch
   consoles; this is intended. Afterwards switch back to your desktop as usual
   (for example `Ctrl+Alt+F2` on GNOME).

If the exam does not start, cage exits and the reason is printed on the
console (see [Troubleshooting](#troubleshooting--support)).

#### What is checked

Safe Exam Browser checks that cage drives the display directly (not nested in
another desktop), that cage started Safe Exam Browser, that cage was started
without VT switching (`-s`), that the login session is local and active, and
that no other program is connected to cage. If another program connects or
the exam session stops being the active session, the exam is ended.

Cursor verification requires a cursor theme from a root-owned system directory
(for example `/usr/share/icons`). Cursor themes in `~/.icons`,
`~/.local/share/icons` or `~/.cursors`, including a `default` theme there, and a
custom `XCURSOR_PATH` are rejected.

### Webcam and microphone

Exam pages get the camera, microphone and screen capture only when the
configuration allows them (`browserMediaCaptureCamera`,
`browserMediaCaptureMicrophone`, `browserMediaCaptureScreen`). Permission
decisions are never remembered between exams. On a text console, logind gives
the active session access to `/dev/video*` and the sound devices, so built-in
and USB webcams work in cage without extra setup.

### Prohibited applications

The prohibited applications of the configuration apply on Linux, using both
their Windows and macOS entries: `VLC.exe` matches the Linux program `vlc`, and
macOS wildcards such as `Alfred*` work. Core system programs (shells, systemd,
PipeWire, cage) are never treated as prohibited.

- **At startup**, Safe Exam Browser lists running prohibited applications and
  offers to close them. Unsaved work in them may be lost. If you decline, or
  an application cannot be closed, the exam does not start.
- **During the exam**, a prohibited application that is started is closed and
  the exam continues. The exam ends only if the application cannot be closed.

This includes applications still running in your desktop session on another
console, so quit them before you start.

### Limitations

> [!IMPORTANT]
> This is a community client. Check with your institution before you use it
> for a real exam: many institutions only allow Windows or macOS. The exam
> server can see that the client runs on Linux (the User-Agent contains
> `Linux` and `SEB-Linux/<version>`).

Exams that need any of the following do not start on Linux:

- a mandatory SEB service (`sebServicePolicy = 2`),
- control of the lock screen on session changes (`disableSessionChangeLockScreen`).

Proctoring is not supported. When SEB Server requests proctoring (Jitsi Meet,
Zoom) during an exam, the screen locks and asks you to contact your
invigilator. Screen proctoring (`enableScreenProctoring`) is not implemented.

Processes of the same user outside cage are not isolated from the exam, as on
Windows, and an administrator (root) can always bypass the restrictions.

## Troubleshooting & Support

| Message | What to do |
|---|---|
| `Safe Exam Browser is not supported on your device` | No compatible browser engine was found. Install Qt WebEngine, or WebKitGTK as a fallback. |
| `… is not a supported kiosk compositor` | You started it inside your desktop. Use `safe-exam-browser-kiosk` from a text console. |
| `… runs inside another desktop session (WAYLAND_DISPLAY is set)` | cage was started from a desktop terminal. Start it from a text console. |
| `… was started with VT switching enabled (-s)` | Start cage without `-s`; the launcher already does. |
| `cage` fails with session or seat permission errors | Install polkit, or set up seatd (see [One-time setup](#one-time-setup)). |
| `Cursor verification failed: …` | Remove or rename the named cursor theme in your home directory, or unset `XCURSOR_PATH`. |
| `Prohibited applications are running: …` | Let Safe Exam Browser close them, or quit them yourself, including in your desktop session. |
| `This exam requires a privileged SEB service …` | Not supported on Linux (see [Limitations](#limitations)). |

If your problem is not listed, please
[open an issue here](https://github.com/Jvr2022/seb-linux/issues)
with some details about your system and what version of Linux you're using.

## License

This is an open-source project licensed under the `MPL2`.
Check the `LICENSE` file for the legalese.
