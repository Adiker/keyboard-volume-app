# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

GitHub Release notes are generated from the matching section below (this file is
the single source of truth).

## [0.4.1] - 2026-12-26

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.4.1).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Fixed

- When assigning a shortcut, the capture dialog now waits for held keys and
  buttons to be released before taking exclusive access to that device.
  This helps prevent a key such as Numpad0 from getting stuck and repeatedly
  triggering shortcuts in other applications ([#272](https://github.com/Adiker/keyboard-volume-app/pull/272)).
- Corrected the Fedora RPM filename in the English and Polish installation guides.

Full changes: https://github.com/Adiker/keyboard-volume-app/compare/v0.4.0...v0.4.1

## [0.4.0] - 2026-12-22

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.4.0).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Added

- **Wayland compositor window tracking:** added native IPC backends for
  Hyprland, Niri, and Sway/i3 so auto-switching profiles by active window works
  across Wayland compositors (#233).
- **OSD anchor positioning and custom QSS theming:** added relative screen
  anchor presets and user-customizable QSS stylesheet support for the OSD (#232).
- **Active app cycling:** added next/previous active application hotkeys,
  D-Bus methods, and `kv-ctl` commands (#231).
- **D-Bus lifecycle signals:** emit device and application lifecycle signals on
  `org.keyboardvolumeapp` (#230).
- **Ducking fade ramps:** added configurable fade-in and fade-out volume ramps
  for smooth ducking transitions (#229).
- **Passive modifier keyboards:** track modifier keys passively from independent
  keyboards without grabbing them, including state recovery after kernel sync
  events (#228).
- **Structured logging:** added `--log-level`, systemd journald integration, and
  size-bounded rotating log files (#227).

### Changed

- Refactored `App`, `VolumeController` (`PaWorker` / `PaWatcherThread`), and
  PipeWire utilities (`pwsession` / `pwclientfilter` / `pwnodecontrol`) into
  modular components with expanded test coverage and enforced `clang-tidy`
  checks in CI (#221, #222, #223, #224, #226).
- Native Fedora RPM packages are now built and smoke-tested in CI, and release
  workflows propagate the tagged version across Arch, DEB, and RPM assets
  (#264, #267).

### Fixed

- Preserve PipeWire ducking snapshots across unrelated node/resource removals
  and harden audio thread/dispatcher shutdown ordering (#264).
- Join input device cleanup before destroying `InputHandler` on exit (#253).
- Fixed edge-case regressions in tray menu updates, rotating log file handling,
  evdev modifier tracking, D-Bus test synchronization, and locale-independent
  PipeWire integration tests (#261, #264, #267).

### Known limitations

- KWin script allocation is not atomic; concurrent script loading can still
  race the focus tracker's collision check (#206).
- After an input device is disconnected and reconnected, restart the app; if
  its `/dev/input/event*` path changed, select the device again.
- On some Linux desktop setups, registering a keyboard can make a lock LED
  disagree with the desktop's logical state. Toggling the affected lock key
  twice can resynchronize it.
- On Fedora, upgrading directly from the older `0.3.1` RPM built against
  `libtag.so.1` may require reinstalling or updating to match the current TagLib
  ABI.

Full changes: https://github.com/Adiker/keyboard-volume-app/compare/v0.3.1...v0.4.0

## [0.3.1] - 2026-11-29

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.3.1).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Fixed

- Keep PipeWire volume control working when an unrelated node rejects a
  property request, and report failed node writes correctly (#246).
- Exclude the separate debug package from the Arch release asset (#214).
- Improve the visibility of page contents in the documentation site (#240).

### Changed

- The project license is now GPL-3.0-or-later (#237).
- The documentation is available as a bilingual Docsify site (#219).

### Known limitations

- KWin script allocation is not atomic; concurrent script loading can still
  race the focus tracker's collision check (#206).
- After an input device is disconnected and reconnected, restart the app; if
  its `/dev/input/event*` path changed, select the device again.
- On some Linux desktop setups, registering a keyboard can make a lock LED
  disagree with the desktop's logical state. Toggling the affected lock key
  twice can resynchronize it.

Full changes: https://github.com/Adiker/keyboard-volume-app/compare/v0.3.0...v0.3.1

## [0.3.0] - 2026-11-11

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.3.0).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Added

- Opt in to immediately showing the focused, profile-matched app in the tray
  and D-Bus, without changing the saved default or opening the OSD (#202).

### Fixed

- Avoid KWin focus tracker script path collisions and verify that the tracker
  started before accepting focus reports (#206).
- Keep the OSD under the pointer while dragging on native Wayland and preserve
  its position across release, cancellation, and content updates (#207).

### Known limitations

- KWin script allocation is not atomic; concurrent script loading can still
  race the focus tracker's collision check (#206).
- After an input device is disconnected and reconnected, restart the app; if
  its `/dev/input/event*` path changed, select the device again.
- On some Linux desktop setups, registering a keyboard can make a lock LED
  disagree with the desktop's logical state. Toggling the affected lock key
  twice can resynchronize it.

Full changes: https://github.com/Adiker/keyboard-volume-app/compare/v0.2.1...v0.3.0

## [0.2.1] - 2026-10-31

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.2.1).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Fixed

- Stop input-thread CPU spinning when a captured device is disconnected; release
  its resources while other devices continue to work (#192).
- Prepare virtual input devices before grabbing the physical devices, preserve
  held-key handoff, and prevent LED feedback loops that could flood the journal
  or saturate a HID output queue (#193).
- Preserve invalid configuration exactly in a `config.json.corrupt-*` backup
  before using defaults. If an existing configuration cannot be read or backed
  up, warn the user and block configuration writes for that session (#194).

### Changed

- Release automation builds an Arch `.pkg.tar.zst` alongside DEB and RPM
  packages and publishes checksums for all three (#181).

### Known limitations

- After an input device is disconnected and reconnected, restart the app; if
  its `/dev/input/event*` path changed, select the device again.
- On some Linux desktop setups, registering a keyboard can make a lock LED
  disagree with the desktop's logical state. Toggling the affected lock key
  twice can resynchronize it; this release does not fix that system interaction.

Full changes: https://github.com/Adiker/keyboard-volume-app/compare/v0.2.0...v0.2.1

## [0.2.0] - 2026-10-21

First tagged C++ release on the `main` line after the rewrite.

**Install:** download `.deb`, `.rpm`, or Arch `.pkg.tar.zst` from the
[GitHub Release](https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.2.0).
Arch users who prefer rolling builds can keep using AUR
`keyboard-volume-app-git`.

### Added

- Multi-app **profiles** with per-profile hotkeys, optional Ctrl/Shift modifiers,
  volume min/max limits, and Follow Focus (`auto_switch`)
- **Scenes** (mixer presets) with GUI editor, optional hotkeys, volume/mute and
  output-sink targets; `kv-ctl scene` / D-Bus `ApplyScene`
- **Audio ducking** (Focus Audio) per profile with hotkey, D-Bus and CLI
- **First-run wizard** (language, input device, default audio app)
- **Native Wayland OSD** via `zwlr_layer_shell_v1` / LayerShellQt when available
  (otherwise XWayland/`xcb` fallback)
- **Follow Focus on Wayland** via `zwlr_foreign_toplevel_management_unstable_v1`
- Resizable OSD with optional **MPRIS** track metadata, progress, seeking, album
  art and media controls; opt-in MPRIS endpoint exposure
- Global **media hotkeys** (play/pause, next, previous, stop) dispatching to the
  active MPRIS player
- Show-volume hotkey / `kv-ctl show` / D-Bus `ShowVolume` without changing level
- `kv-ctl` CLI client and session D-Bus `org.keyboardvolumeapp.VolumeControl`
- App aliases, configurable audio-app filters, PipeWire client identity mapping
- Config import/export in Settings; About dialog
- Packaging: AUR `keyboard-volume-app-git`, CPack `.deb`/`.rpm`, Arch
  `.pkg.tar.zst` on GitHub Releases, systemd user unit
- CI (build, CTest, clang-format; clang-tidy warning-only) and tag-triggered
  GitHub Release publishing

### Changed

- Input path uses `epoll` (50 ms) with key-repeat handling and per-binding debounce
- Volume path: libpulse primary, stream-restore and libpipewire fallbacks, PA
  reconnect with backoff; pending volume/mute when the target app is idle
- Project version bumped from `0.1.0` to `0.2.0`

### Known limitations

- Modifier keys are observed only on devices the app already grabs (dual-keyboard
  setups: see ROADMAP #23)
- GNOME without XWayland and without `zwlr_layer_shell_v1`: OSD positioning is
  out of scope
- Follow Focus needs `zwlr_foreign_toplevel_management_unstable_v1` or X11/XWayland
- Ducking applies instantly (no fade yet)
- OSD still uses absolute X/Y (anchors / custom QSS planned)

Full commit history since the rewrite snapshot:
https://github.com/Adiker/keyboard-volume-app/compare/cpp-rewrite-v0.1.0...v0.2.0

## [0.1.0] - 2026-04-25

- Initial C++/Qt6 rewrite snapshot (`cpp-rewrite-v0.1.0`)
- Earlier `main-v0.1.0` tagged the archived Python application — do not use for
  current installs

[0.2.1]: https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.2.1
[0.2.0]: https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.2.0
[0.1.0]: https://github.com/Adiker/keyboard-volume-app/releases/tag/cpp-rewrite-v0.1.0

[0.3.0]: https://github.com/Adiker/keyboard-volume-app/releases/tag/v0.3.0
