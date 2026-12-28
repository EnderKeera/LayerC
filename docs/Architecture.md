# LayerC architecture

This document gives the whole-system map: processes, libraries, the daemon's
data flow, the Linux display seam, profile storage and delivery. The rules
themselves live in
[`CONTRIBUTING.md` §Architecture](../CONTRIBUTING.md#architecture), the
support claims in [`README.md`](../README.md), and the subsystem contracts in
[`Linux.md`](Linux.md), [`Wayland.md`](Wayland.md) and
[`GameBarCompanion.md`](GameBarCompanion.md). Where this map and the
current `CMakeLists.txt`, `cmake/*.cmake`, source or workflows disagree, those
win.

## 1. Processes

```mermaid
flowchart LR
  subgraph Windows
    LC[layerc.exe launcher<br/>opt-in signed updates] -->|starts, exits| LDW[layerd.exe]
    EDW[layere.exe<br/>FLTK editor] <-->|live-edit protocol 5<br/>framed named pipe| LDW
    EDW <-->|calibration protocol 2<br/>anonymous pipes| LCALW[layercal.exe]
    LDW -->|demand-launched, authenticated,<br/>Job 256 MiB, kill-on-close| LW[layerw.exe WGC worker]
    LDW -->|snapshots ≤ 64 KiB<br/>App Service LayerC.GameBar.v1| GB[Game Bar host]
    GB --> GW[8 panel widgets + settings]
  end
  subgraph Linux
    CTL[layerctl] <-->|control protocol 1<br/>AF_UNIX + SO_PEERCRED| LDL[layerd]
    EDL[layere FLTK<br/>X11 / XWayland client<br/>opt-in native Wayland] <-->|control socket:<br/>status, reload, live drafts, trace leases, attach| LDL
    LCALL[layercal CLI] -->|PPM/JSON snapshots| X[(X11 server)]
    LDL --> X
    LDL -.->|V2.7 preview| WL[(Wayland compositor)]
    LDL -.->|V2.7 preview, D-Bus| SH[KWin script / GNOME Shell extension]
    LDL -.->|V2.7 preview| PW[ScreenCast portal + PipeWire]
    LDL -.->|opt-in LAYERC_INPUT=evdev,<br/>user's input group| EV[/dev/input evdev, O_RDONLY/]
  end
  P[(Profiles: JSON + sidecars<br/>.layercprofile bundles)] --- LDW
  P --- LDL
```

- The only network paths are the launcher's anonymous HTTPS GETs to this
  repository's GitHub release (off by default) and the same-package Game Bar
  App Service. `layerd`, `layere`, `layercal` and `layerw` link no HTTP client.
- Dashed edges are the V2.7 Wayland preview: automated fixtures only, no
  support claim (see [`Wayland.md`](Wayland.md)).
- The Linux control socket lives in `XDG_RUNTIME_DIR` or the documented
  private fallback. The Windows editor launches `layercal` itself and owns the
  calibration exchange.
- Protocol versions are constants in source:
  `live_protocol_version` (`src/core/include/layerc/core/live_edit.hpp`),
  `calibration_protocol_version` (`.../core/calibration.hpp`),
  `isolated_visual_protocol_version` (`src/daemon/isolated_visual_protocol.hpp`)
  and `control_protocol_version` (`src/platform/linux/control_channel.hpp`).

## 2. Libraries (CMake targets)

```mermaid
flowchart TB
  core[layerc_core<br/>profiles, JSON, UTF-8, cooldowns, groups,<br/>automation, visual predicates, templates,<br/>panel presentation, companion snapshot,<br/>live edit, update manifest]
  durable[layerc_durable<br/>no dependencies]
  runtime[layerc_runtime<br/>DaemonKernel, CapabilityDemand,<br/>RuntimeServiceHost, diagnostics]
  capc[layerc_capture_common]
  aud[layerc_audio<br/>cue player, WASAPI / PipeWire output]
  bundle[layerc_bundle + layerc_miniz]
  launch[layerc_launcher_core / _win]

  subgraph Windows
    win[layerc_windows<br/>store, settings, pipes, HID, theme]
    cap[layerc_capture<br/>WGC, Desktop Duplication]
    ovl[layerc_overlay<br/>GDI panels]
    iso[layerc_isolated]
    gbar[layerc_gamebar]
    dwin[layerc_daemon_windows]
    fltkw[layerc_editor_fltk<br/>+ _support, _uia, _a11y]
  end

  subgraph Linux
    lin[layerc_linux<br/>store, EventLoop, control channel]
    x11[layerc_x11]
    wl[layerc_wayland<br/>+ _connection, _protocols]
    bus[layerc_bus + layerc_bus_model<br/>+ layerc_pipewire]
    evd[layerc_evdev]
    dlin[layerc_daemon_linux<br/>DisplayAdapters, SessionEngine]
    edl[layerc_editor_linux]
    fltkl[layerc_editor_fltk<br/>+ _a11y, AT-SPI on sd-bus]
  end

  edc[layerc_editor_core<br/>document, commit, simulator,<br/>automation graph, calibration]

  runtime --> core
  capc --> core
  aud --> core
  bundle --> core
  launch --> core & durable
  win --> core & durable
  cap --> capc & win
  ovl --> core & win
  iso --> core & win & cap
  gbar --> core & win
  dwin --> runtime & cap & ovl & iso & gbar & aud
  lin --> core & durable
  x11 --> lin & capc & runtime
  evd --> core & runtime
  wl --> lin & runtime
  bus --> lin & capc
  dlin --> runtime & lin & capc & evd & aud
  dlin -.optional.-> x11 & wl & bus
  edc --> runtime
  edc -.platform.-> win & lin
  fltkw --> edc & win & bundle & capc
  edl --> edc & lin & bundle
  fltkl --> edl & x11
```

- Executables: `layerd` links `layerc_daemon_windows` or `layerc_daemon_linux`;
  `layere` links its platform's `layerc_editor_fltk`; `layerctl` links
  `layerc_bundle` and `layerc_runtime`; Linux `layercal` links `layerc_x11`;
  Windows `layercal` links `layerc_calibration_ui` and paints with the native
  controls in `layerc_windows`; `layerw` links `layerc_isolated`;
  `layerc.exe` is the `layerc_launcher` target. The installed copy is never
  replaced: it starts the active build's launcher when that one differs and
  carries the delegation marker (`resources/windows/layerc.rc`), else does the
  work itself.
  `layerc_manifest` is a build-time tool that never ships.
- Additional editor and calibration static libraries in `CMakeLists.txt` include
  shared `layerc_editor_color`, `layerc_calibration_model` and
  `layerc_editor_accessibility`, plus Windows `layerc_editor_live`,
  `layerc_editor_contrast` and `layerc_calibration_ui`.
- The Windows FLTK targets are defined in `cmake/WindowsEditorFLTK.cmake`, the
  Linux ones in `cmake/LinuxEditorGUI.cmake`, and the Wayland, bus and evdev
  adapters in `cmake/LayerCLinuxWayland.cmake`, `cmake/LayerCLinuxBus.cmake`
  and `cmake/LayerCLinuxEvdev.cmake`. The Linux daemon links each optional
  adapter only when its target exists and reports the rest as not built.
- `layerc_core` and `layerc_runtime` stay free of Win32, X11 and Wayland
  handles and platform headers; platform libraries only adapt.

## 3. Daemon data flow

Each daemon runs one platform event or message loop.

```mermaid
flowchart LR
  IN[Passive input<br/>Raw Input / XInput / HID<br/>XI2 / evdev] --> M[input_matcher<br/>chords, HID bindings]
  M --> SES[Session per matched game window<br/>game_match: name/path/folder/class/title,<br/>or attached until the window closes]
  VIS[Capture: WGC / Desktop Duplication,<br/>Composite / Damage, PipeWire] --> VT[visual_trigger_engine<br/>Low 64 / Balanced 256 px grids,<br/>PNG templates + alpha]
  VT --> AUTO
  SES --> CD[cooldown_engine + cooldown_groups<br/>charges, retrigger, monotonic]
  SES --> AUTO[automation runtime<br/>≤ 64 rules, 64 variables, 32 timers,<br/>256 nodes per rule, 2 ms budget]
  AUTO -->|validated winning effect set| CD
  AUTO -->|item overrides| PRES
  AUTO -->|persistent variables| ST[(transactional _state)]
  CD --> PRES[present_panel → PanelPresentation]
  M -->|this profile's bound inputs only,<br/>never global profiles| PRES
  CD --> CUE[CueService: foreground sessions<br/>→ cue player → WASAPI / PipeWire]
  PRES --> R1[Win32 GDI overlay]
  PRES --> R2[X11 Shape overlay]
  PRES --> R3[Wayland layer-shell / GNOME extension]
  PRES --> R4[companion_snapshot → Game Bar]
```

- `present_panel` (`src/core/include/layerc/core/panel_presentation.hpp`) is
  the one seam every renderer, the editor preview and the Game Bar snapshot
  consume. New item behavior extends this seam, not the renderers.
- Demand drives services: `CapabilityDemand` feeds `DaemonKernel` and
  `RuntimeServiceHost`, which start and stop input, overlay, visual, sound
  and companion services so that idle capabilities cost nothing. An unavailable
  capability keeps a visible fault reason.
- The limits shown are the current constants: automation in
  `src/core/include/layerc/core/automation.hpp`, sampling grids in
  `capture_sample_dimensions` (`src/capture/capture.cpp`).

## 4. Linux display seam

```mermaid
flowchart TB
  DA[DisplayAdapters] --> SE[SessionEngine<br/>admission, input, automation,<br/>overlay presentation, visual evaluation]
  DA --> SEL[display_selection<br/>LAYERC_DISPLAY_BACKEND: auto, wayland, x11, headless]
  DA --> XP[X11Provider<br/>one shared X11 connection]
  DA --> WP[Wayland providers<br/>outputs, foreign toplevels, layer-shell]
  DA --> BP[Bus providers<br/>KWin script, GNOME extension,<br/>ScreenCast portal + PipeWire]
  DA --> ER[evdev route<br/>LAYERC_INPUT=evdev]
  XP & WP & BP & ER --> EL[EventLoop<br/>one poll set, next deadline]
```

- Sources: `src/daemon/linux/display_adapters.cpp`, `display_selection.cpp`,
  `session_engine.cpp` and `src/platform/linux/event_loop.hpp`.
- An XWayland fallback is always reported `degraded` with its reason. The
  exact contracts are in [`Linux.md`](Linux.md) and [`Wayland.md`](Wayland.md).

## 5. Profile storage

- Base profiles live in `%LOCALAPPDATA%\LayerC\profiles` on Windows (override
  `LAYERC_PROFILE_DIR`; settings under `HKCU\Software\LayerC`) and in
  `$XDG_CONFIG_HOME/layerc/profiles` on Linux. Linux sidecars and `_state` live
  in `$XDG_DATA_HOME/layerc/profiles/<id>/` and the store journal, backups and
  writer lock in `$XDG_DATA_HOME/layerc/store/` (layout:
  [`Linux.md`](Linux.md)).
- Every write goes through one writer, `stage`, durable barriers and `commit`,
  with backup and journal markers and crash recovery. Removed modules leave
  durable tombstones, and unknown profile fields round-trip unchanged.
- The writer lock is an OS lock on a file inside the store, so it covers every
  process and logon session that shares the store, and ends with its holder. It
  is not recursive: nothing starts a transaction inside a transaction plan.
  Windows builds that still used a session mutex do not honour it, so close an
  older editor before running a newer one on the same store.
- A finished transaction directory is renamed to `<name>.retired` before it is
  removed. Recovery only cleans up a retired directory and never replays it.
  Stage files are listed in `staging.json` before the first one is written, so
  an interruption before the journal exists leaves none behind.
- Automation state belongs to a profile id, not to a path. A state write needs
  the stored profile with that id and an active automation module; otherwise the
  unsaved values are dropped. If stored state is gone, its profile was deleted:
  the running session writes nothing more, and at the next reload a profile with
  the same id at that path starts a new session with default values.
- Pack export reads each profile's files once, under the writer lock, and passes
  the finished archive through the importer's checks before publishing it.
- Profiles move between platforms only as validated JSON or deterministic
  `.layercprofile` ZIP bundles with SHA-256 asset deduplication, never by
  copying a store.

## 6. Delivery

```mermaid
flowchart LR
  PUSH[push / pull request to main] --> CI[ci.yml: workflow-lint, windows-msvc,<br/>windows-analyze, linux ×2, linux-flatpak]
  CI -->|green main push| ROLL[publish-rolling<br/>Windows ZIP prerelease]
  CI -->|green commit| TAG[tag vX.Y.Z]
  TAG --> REL[release.yml: version gate,<br/>Windows ZIP, Debian .deb,<br/>Flatpak, SHA256SUMS,<br/>build attestations]
  REL -->|final releases| FEED[signed update feed<br/>and winget pull request]
  PR[pull request comment report] --> DE[desktop-evidence.yml<br/>advisory check]
```

- `ci.yml` is the authoritative gate; desktop and hardware evidence is
  advisory ([`DesktopEvidence.md`](DesktopEvidence.md)). The exact jobs,
  containers and thresholds are in
  [`CONTRIBUTING.md` §CI and release gates](../CONTRIBUTING.md#ci-and-release-gates)
  and the workflow files.
