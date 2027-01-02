# LayerC 2.8.0

Windows and Linux now use the same editor. You can match games by folder,
attach a profile to one window for a session, and try simple automation rules
before saving them.

On Windows, launchers with self-updates enabled can install this release once
it reaches the update feed. To install manually, exit LayerD, extract the ZIP
to a new folder and start `layerd.exe` there.

Keep all the extracted files together. The ZIP now includes the Microsoft Visual
C++ runtime files the programs need, so you do not have to install them.

To go back, exit LayerD and LayerE and start 2.7.2 again. On the same PC it opens
your existing profiles, so you do not need to export them. Back up
`%LOCALAPPDATA%\LayerC\profiles` first; see "New in profiles" below.

## New controls

- **Folder matching:** Match whole folder names as well as the program name.
  Linux also looks for the Windows executable run by Wine or Proton. Older
  versions ignore the folder filter and may match more windows.
- **Session-only attach:** In Tools > Detected tasks, attach a profile without
  saving the window to it. Close the window, detach or exit LayerD to stop.
- **Automation:** Edit common rules as sentences and use **Try it** to simulate
  them. Advanced rules remain available. Holding a key no longer runs a press
  rule repeatedly. On Linux, recapture any evdev bindings written by hand with
  Windows virtual-key codes instead of scan codes.
- **Sound cues:** Choose Edit > Sound cues to add tones or WAV sounds before
  or at a cooldown event. Cues are off by default and silent in the background.
  Linux playback needs PipeWire 1.0 or later and is not included in the Flatpak.
- **Key or button:** Add a panel item to show presses of a cooldown's bound
  keys or buttons. Global profiles never display presses. Anyone watching your
  screen or stream can see these presses, including while you type in game chat.
  Older versions do not play cues or display these rows. Back up custom sounds
  and profiles before editing them in an older version.

## Other fixes

- **Profile storage and automation state:** Finished profile transactions are retired before cleanup so recovery never replays them, Windows writers lock a file in the store instead of a session-local mutex, automation state is tied to its owning profile ID and cleared when a profile is deleted and recreated, profile deletion runs as one transaction with a complete Recycle Bin copy, pack exports take one locked snapshot and validate before writing, and held `.stage` files remain tracked until recovery can remove them.
- **Launcher and uninstall:** Self-updates no longer park or overwrite the installed `layerc.exe` (launches hand over to the active build's launcher, keeping a working entry point across interruptions). Uninstall reports each step accurately, keeps the program registered if anything remains, holds the installation mutex while moving the program folder, avoids blocking on missing-helper error dialogs, and retires the helper folder. Windows package builds now always run the disposable-key signing suite.
- **Daemon, capture, and input recovery:** Refused Raw Input changes and window timers are reported, retried, and bounded in the daemon loop. Open tray menus keep lease and helper checks running. Failed capture starts/restarts retry with bounded backoff, Diagnostics offers **Retry visual**, and Calibration refuses to open without its preview timer.
- **Editor accuracy and menus:** LayerE distinguishes an absent LayerD from one that is starting, failed to start, or rejected reload, announces unapplied saves and repeat failures after recovery, and only selects the pressed popup row while it remains under the pointer (so scrolling cannot activate another row).
- **MinGW profile paths:** Profile keys drop the Windows `\\?\` prefix so MinGW builds open newly saved profiles with their automation right away.

## New Windows editor

- `layere.exe` is now the new editor, and **Open editor** in LayerD's tray menu
  opens it. The old editor is no longer included.
- It uses your existing profiles.
- Only one LayerC editor can be open at a time. Close the 2.7.2 editor before you
  open this one.
- Automation is under Tools > Automation...
- Imports are reviewed on one screen, where you choose Copy or Replace for each
  profile that already exists.
- Capturing a key now waits for you to choose **Use chord**. It replaces only the
  bindings from the same kind of device, so a new keyboard key keeps a gamepad
  button.

## New in profiles

- An overlay item can have its own color. Set it in the item dialog.
- `.layercprofile` bundles that contain schema-5 profiles can now be imported.
- LayerC 2.7.2 keeps item colors but does not draw them, and it cannot import
  schema-5 bundles.
- To take such a profile to 2.7.2 on another PC, use File > Export JSON... and put
  the file in that PC's `%LOCALAPPDATA%\LayerC\profiles` folder. The JSON holds
  only the base profile: automation, visual triggers and companion settings are
  left out. If that PC already has the profile, replace its file. Two files with
  the same profile ID stop LayerC from loading profiles.

## Linux

- The Linux editor's main window no longer uses tabs, and automation has moved to
  Tools > Automation... It runs on X11 or XWayland by default.
- `FLTK_BACKEND=wayland layere` opens native Wayland windows as an opt-in preview.
  In that mode, keyboard and gamepad capture is unavailable, and Detected Tasks,
  placement and calibration still need XWayland. With libdecor's GTK plugin the
  editor exceeds its memory ceilings. See `docs/Linux.md`.
- As on Windows, a new or duplicated cooldown starts with an unused key, and each
  profile in the list has a check box that turns it on or off without opening it.

- The Flatpak uses the Freedesktop 26.08 runtime and no longer has permission
  to call GNOME Shell directly.

## Licence and downloads

LayerC is licensed under GPL-3.0-or-later with an additional permission for the
Xbox Game Bar SDK and the Visual C++ runtime. See the licence files in the
package. To check a package's build provenance, run
`gh attestation verify <package> -R EnderKeera/LayerC`.
Report security issues privately as described in `SECURITY.md`.

## Known limitations

- Screen-reader support is tested automatically, not with Narrator, NVDA or Orca.
- Not tested: typing through installed Japanese, Chinese or Korean input methods,
  physical high-DPI or mixed-DPI monitors, real contrast themes, physical HID
  devices, and visual calibration against a real capture source or GPU.
- Key, mouse and controller capture for bindings, and placing panels with Position
  on window, were tested automatically, not with physical devices or a running
  game.
- If you start the editor again in the last moment before it closes, no window may
  stay open. Start it once more.
- With "Hide the editor from screen capture" on, the Windows file dialog,
  calibration window and input-method candidate windows can still be captured.
- Native Wayland is not a supported platform; it was tested only on headless sway.
  Native Wayland windows from the Flatpak were not tested. Gamescope remains
  unsupported.
- Sound cues were not tested on a physical Linux audio device.
- Matching a Wine or Proton game by its Windows program was tested with sample
  process data, not with a running Wine or Proton game.
- In the Flatpak, matching by program name, path or folder can fail because the
  sandbox hides other programs' paths. Match by window class or title there.
- An advanced automation rule without a chosen input runs on every key, and an
  item text it changes can show that on screen.
- Physical Linux desktop testing remains outstanding. On KDE Wayland, if a
  session attachment ends when KWin starts reporting windows, attach again.
- The overlay appeared in screen captures of D3D11, D3D12 and OpenGL test
  windows in windowed, borderless and fullscreen modes. Real fullscreen games,
  Vulkan and the picture on a physical display in fullscreen were not checked.
- Visual capture met the 35 MiB private-memory limit on the tested AMD adapter.
  A separate NVIDIA RTX 4050 probe used about 51 MiB creating the D3D device
  alone. The limit is unchanged.
- The Game Bar package is not included. Real-host comparison, production signing
  and certification remain pending.

## Feedback

Report problems at https://github.com/EnderKeera/LayerC/issues. Include the version
shown in Help > About LayerC Editor, your Windows version or Linux distribution,
display scaling, and the steps that led to the problem.

## Packages

Windows x64 ZIP, Debian package, editor Flatpak bundle and `SHA256SUMS`, built and
checked by the release workflow.
