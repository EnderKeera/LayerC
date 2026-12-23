# LayerC 2.8.0-preview.1

This is a preview release. It replaces the Windows editor with a new one, built
from the same code as the Linux editor. 2.7.2 remains the latest stable version.

An opted-in launcher never installs a preview, so download the ZIP yourself. Exit
LayerD if it is running, extract the ZIP to a new folder, and start `layerd.exe`
from there. The ZIP's `layerc.exe` starts the LayerC version that is already
installed, not this preview.

To go back, exit LayerD and start 2.7.2 again. Back up your profiles first if you
plan to do that; see "New in profiles" below.

## New Windows editor

- `layere.exe` is now the new editor, and **Open editor** in LayerD's tray menu
  opens it. The old editor is no longer included.
- It uses your existing profiles.
- Automation is under Tools > Automation...
- Imports are reviewed on one screen, where you choose Copy or Replace for each
  profile that already exists.

## New in profiles

- An overlay item can have its own color. Set it in the item dialog.
- `.layercprofile` bundles that contain schema-5 profiles can now be imported.
- LayerC 2.7.2 keeps item colors but does not draw them, and it cannot import
  schema-5 bundles. To move such a profile back to 2.7.2, export validated JSON.

## Linux

- The Linux editor's main window no longer uses tabs, and automation has moved to
  Tools > Automation... It runs on X11 or XWayland by default.
- `FLTK_BACKEND=wayland layere` opens native Wayland windows as an opt-in preview.
  In that mode, keyboard and gamepad capture is unavailable, and Detected Tasks,
  placement and calibration still need XWayland. With libdecor's GTK plugin the
  editor exceeds its memory ceilings. See `docs/Linux.md`.

## Known limitations

- Screen-reader support is tested automatically, not with Narrator, NVDA or Orca.
- Not tested: typing through installed Japanese, Chinese or Korean input methods,
  physical high-DPI or mixed-DPI monitors, real contrast themes, physical HID
  devices, and visual calibration against a real capture source or GPU.
- With "Hide the editor from screen capture" on, the Windows file dialog,
  calibration window and input-method candidate windows can still be captured.
- Native Wayland is not a supported platform; it was tested only on headless sway.
  Gamescope remains unsupported.
- The Game Bar package is not part of this preview and has not been built with the
  new editor. Its real-host checks, production signing and certification remain
  pending.

## Feedback

Report problems at https://github.com/EnderKeera/LayerC/issues. Include your
Windows version or Linux distribution, display scaling, and the steps that led to
the problem.

## Packages

Windows x64 ZIP, Debian package, editor Flatpak bundle and `SHA256SUMS`, built and
checked by the release workflow.
