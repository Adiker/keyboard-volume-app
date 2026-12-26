# ARCHITECTURE.md — keyboard-volume-app

This is the full technical reference for the project: structure, module behavior,
runtime flows, threading, D-Bus/MPRIS details, config conventions, packaging, and
tests.

For mandatory agent workflow rules, branch policy, and sharp implementation
guardrails, read `AGENTS.md`. For Claude-specific quick-start context, read
`CLAUDE.md`.

---

## Project Context

**keyboard-volume-app** is a Linux desktop utility that intercepts keyboard volume/mute keys at the evdev level and routes them to a single user-selected audio application, rather than the system master volume. It displays an OSD overlay (Qt6 frameless window) showing the app name, volume bar, and percentage.

**Stack:** C++20, Qt6 (Widgets, DBus)
**Audio backend:** PipeWire / PulseAudio (via libpulse IPC + libpipewire)
**Input:** libevdev + libuinput
**Build system:** CMake 3.20+
**Platform:** Linux only (KDE Plasma primary target; native Wayland OSD on layer-shell compositors, XWayland fallback elsewhere)

---

## Required Environment Variables

These are read at startup in `cpp/src/main.cpp` to decide whether to use native Wayland OSD positioning or force XWayland:

- `WAYLAND_DISPLAY` — set by compositor when running under Wayland
- `XDG_SESSION_TYPE` — `"wayland"` or `"x11"`
- `QT_QPA_PLATFORM` — if unset and Wayland is detected without usable layer-shell support, the app forces `xcb` (XWayland) so `QWidget::move()` works for OSD positioning

> On native Wayland, Qt cannot position regular top-level windows via `move()` — the compositor ignores it. When built with `wayland-client` and `LayerShellQt >= 6.6`, the app probes `zwlr_layer_shell_v1` before `QApplication`; wlroots/KDE sessions use a per-window LayerShellQt OSD surface, while GNOME/unsupported compositors keep the `QT_QPA_PLATFORM=xcb` fallback unless the user explicitly overrides Qt's platform. OSD mouse resizing is handled inside `OSDWindow` rather than via compositor/window decorations, so it works on both the layer-shell path and the XWayland fallback.

---

## Project Structure

```
keyboard-volume-app/
├── cpp/
│   ├── CMakeLists.txt           # CMake build (Qt6, libevdev, libpulse, libpipewire, DBus)
│   ├── resources.qrc            # Qt resource file — embeds icon.png and canonical LICENSE
│   ├── protocols/               # Wayland protocol XML definitions for window-tracker
│   │   └── wlr-foreign-toplevel-management-unstable-v1.xml
│   └── src/
│       ├── main.cpp             # Entry point (Wayland/XCB probe, CLI/logging, singleton, first-run)
│       ├── logging.h/cpp        # Thread-safe QtMessageHandler (stderr, journald, rotating XDG file)
│       ├── app.h/cpp            # Root coordinator App class wiring all modules
│       ├── config.h/cpp         # JSON config r/w (XDG config dir via QStandardPaths)
│       ├── i18n.h/cpp           # PL/EN translations; tr() lookup function
│       ├── volumecontroller.h/cpp  # Thin main-thread Qt facade for per-app audio control
│       ├── paworker.h/cpp          # PA/PipeWire worker thread (volume, mute, ducking, routing, pending)
│       ├── pawatcherthread.h/cpp   # PA subscription thread (sink-input/sink/server events + reconnect)
│       ├── pabackend_helpers.h/cpp # Internal PA callback structs, stream-restore and volume helpers
│       ├── pabackend.h             # Internal IPaBackend I/O seam for PaWorker testability
│       ├── pabackend_pulse.cpp     # Production libpulse + libpipewire IPaBackend implementation
│       ├── pwutils.h/cpp           # PipeWire facade (PipeWireVolumeBackend + one-shot helpers)
│       ├── pwsession.h/cpp         # Internal PipeWire session, thread loop & registry snapshot
│       ├── pwclientfilter.h/cpp    # Pure PipeWire client/owner filtering & matching
│       ├── pwnodecontrol.h/cpp     # PipeWire SPA_PARAM_Props read/write & volume math
│       ├── applistwidget.h/cpp     # Reusable PW app list widget + Refresh button
│       ├── appselectordialog.h/cpp # QDialog for changing the default audio app from tray
│       ├── aboutdialog.h/cpp    # Bilingual About dialog with offline GPL text
│       ├── inputhandler.h/cpp   # evdev QThread — global key capture + uinput re-injection
│       ├── osdwindow.h/cpp      # Frameless always-on-top Qt6 OSD overlay
│       ├── osdlabelformat.h/cpp # Free function formatOsdLabelTemplate + LabelTokens
│       ├── albumartcache.h/cpp  # AlbumArtCache (file/data/http with on-disk cache)
│       ├── trayapp.h/cpp        # System tray icon and context menu
│       ├── deviceselector.h/cpp # Dialog for picking an evdev input device
│       ├── settingsdialog.h/cpp # Settings dialog (OSD, volume step, profiles, colors)
│       ├── profileeditdialog.h/cpp # Sub-dialog for editing a single audio profile
│       ├── firstrunwizard.h/cpp # QWizard — first-run language + device + app setup
│       ├── dbusinterface.h/cpp  # Custom D-Bus interface (org.keyboardvolumeapp.VolumeControl)
│       ├── mprisinterface.h/cpp # MPRIS adaptors (org.mpris.MediaPlayer2 + Player)
│       ├── mprisclient.h/cpp    # MPRIS consumer for external player metadata/progress
│       ├── kvctl.cpp            # kv-ctl command-line D-Bus client
│       ├── kvctlcommand.h/cpp   # kv-ctl parser shared with tests
│       ├── evdevdevice.h/cpp    # RAII evdev device wrapper (fd, libevdev*, uinput)
│       ├── windowtracker.h/cpp     # Window focus monitor (Hyprland/Niri/Sway/i3 IPC, KWin, Wayland, XCB)
│       ├── windowtracker_ipc.h/cpp # Compositor UNIX-socket IPC runners and pure parsers
│       ├── screenutils.h        # Header-only: centerDialogOnScreenAt() for multi-monitor XWayland
│       ├── appmatcher.h         # Header-only: matchBinaryToApp() — focused-window → AudioApp lookup
│       ├── audioapp.h           # AudioApp struct (display name, PA index, muted, volume)
│       └── waylandstate.h       # Declares global extern bool g_nativeWayland for LayerShellQt OSD routing
├── pkg/
│   └── arch/
│       ├── PKGBUILD             # AUR package (keyboard-volume-app-git, tracks main)
│       ├── PKGBUILD.stable      # Tagged release package (keyboard-volume-app)
│       └── build-release-package.sh  # Builds .pkg.tar.zst for GitHub Releases
├── resources/
│   ├── icon.png
│   └── keyboard-volume-app.desktop  # Desktop entry (distribution copy, no hardcoded paths)
├── deploy/
│   └── keyboard-volume-app.service  # systemd user service unit
├── .clang-format                # C++ code formatting style guidelines
└── LICENSE                      # GPL-3.0-or-later
```

---

## Module Reference

### `cpp/src/main.cpp` & `cpp/src/app.h/cpp` — `main()`, `App`

`main.cpp` handles process bootstrap (Wayland/XCB `QT_QPA_PLATFORM` probe, Unix signal self-pipe, CLI `--version`/`--help` via `QCommandLineParser`, D-Bus singleton guard, `FirstRunWizard`, and restart-after-import). `App` lives in `cpp/src/app.h/cpp` as the root coordinator using **two-phase initialization**:
- **Constructor** takes an optional `std::unique_ptr<Config>` (creating a default `Config` in production)
- **`init(AppInitOptions)`** creates all remaining components, connects signals, starts evdev, registers D-Bus/MPRIS interfaces, and starts `WindowTracker` when enabled. `AppInitOptions` lets tests inject a mock `VolumeController` and opt out of hardware evdev/WindowTracker/default D-Bus names without changing production startup.
- `init()` is single-use for each `App`, including after `cleanup()`; a repeated call logs a warning and leaves existing components unchanged. Create a new `App` for a new lifecycle.

On first run (`Config::isFirstRun()`), a `FirstRunWizard` is shown before `App::init()` to guide the user through language, input device, and default application selection. If the wizard is cancelled the app exits immediately.

**Singleton:** Only one instance allowed. On startup, the app checks if `org.keyboardvolumeapp` is already registered on the D-Bus session bus — if so, prints a warning and exits with code 1.

**CLI flags:** `keyboard-volume-app` supports `--version` and `--help` via `QCommandLineParser`. `APP_VERSION` is injected from `CMakeLists.txt` at build time.

**Termination signals:** `main.cpp` installs SIGTERM/SIGINT handlers through a self-pipe and `QSocketNotifier`, so systemd stop, logout, and terminal interrupts request `qApp->quit()` through the Qt event loop. This is required for `App::cleanup()` to stop `InputHandler` cleanly and preserve physical keyboard LED state.

**`kv-ctl`:** separate lightweight `QCoreApplication` binary linked only with `Qt6::Core` and `Qt6::DBus`. It does not start the tray app and does not shell out to `qdbus`; it sends synchronous calls to the running daemon on the session bus.

`Config` is held as `std::unique_ptr<Config>`; `m_osd` is explicitly `delete`d in `~App()`.

Signal wiring:
- `InputHandler` signals (`volume_up`, `volume_down`, `volume_mute`) → `changeVolume()` / `onMute()`
- `VolumeController` signal `volumeChanged(app, vol, muted)` → `OSDWindow::showVolume()`
- `VolumeController` signal `appsReady(list)` → `TrayApp::rebuildMenu()`
- `MprisClient` signals (`trackChanged`, `positionChanged`, `noPlayer`) → `OSDWindow` progress row
- `TrayApp` signals → device/settings changes, OSD preview
- `DbusInterface` sits alongside, caching volume/mute state and forwarding D-Bus calls to `VolumeController`/`TrayApp`/`Config`
- `App::cleanup()` stops evdev, closes PA, unregisters D-Bus objects and services

Build: `cmake -S cpp -B cpp/build && cmake --build cpp/build -j$(nproc)`
Run: `cpp/build/keyboard-volume-app`

### `cpp/src/config.h/cpp` — `Config`

Reads/writes `$XDG_CONFIG_HOME/keyboard-volume-app/config.json` (via `QStandardPaths`). Saves are atomic via `QSaveFile` + `commit()`, so failed writes do not truncate the previous config. Uses deep-merge so new default keys are always present when loading old config files. All setters call `save()` immediately.

Thread-safe — uses `std::mutex` (`m_mutex`) guarding `m_data` and `m_firstRun`. All public methods lock.

`isFirstRun()` returns `true` for a missing file or after invalid JSON has been successfully preserved in a unique `config.json.corrupt-*` backup. Invalid includes non-object JSON roots. Only then may defaults replace the file and `main()` show first-run setup. An open/read error or backup failure instead keeps defaults in memory, leaves `isFirstRun()` false, and sets the mutex-protected `m_saveBlocked` flag: all ordinary saves remain disabled until a successful reload or explicit import. A successful import already preserves the destination through its existing backup path before clearing the flag.

**Config schema:**
```json
{
  "input_device": "/dev/input/event3",
  "selected_app": "youtube-music",
  "language": "en",
  "osd": {
    "screen": 0, "x": 50, "y": 1150,
    "timeout_ms": 1200, "opacity": 85,
    "color_bg": "#1A1A1A", "color_text": "#FFFFFF", "color_bar": "#0078D7",
    "progress_enabled": false,
    "progress_interactive": true,
    "progress_poll_ms": 500,
    "progress_label_mode": "both",
    "tracked_players": ["spotify", "vlc", "strawberry", "harmonoid", "youtube"],
    "media_controls_enabled": true,
    "expose_mpris": false,
    "osd_scale": 1.0,
    "position_controls_enabled": false,
    "position_arrows_enabled": false,
    "position_drag_enabled": false,
    "position_keyboard_enabled": false,
    "layout_hotkeys": {
      "snap_up": 0,
      "snap_down": 0,
      "snap_left": 0,
      "snap_right": 0,
      "scale_up": 0,
      "scale_down": 0
    }
  },
  "volume_step": 5,
  "hotkeys": { "volume_up": 115, "volume_down": 114, "mute": 113 },
  "media_hotkeys": {
    "play_pause": 0,
    "next": 0,
    "previous": 0,
    "stop": 0
  },
  "auto_profile_switch": false,
  "ui": {
    "settings_dialog_width": 0,
    "settings_dialog_height": 0
  },
  "profiles": [
    { "id": "default", "name": "Default", "app": "youtube-music",
      "modifiers": [],
      "hotkeys": { "volume_up": 115, "volume_down": 114, "mute": 113 },
      "ducking": { "enabled": false, "volume": 25, "hotkey": 0 },
      "auto_switch": true,
      "vol_min": 0, "vol_max": 100,
      "sink": "" },
    { "id": "firefox-ctrl", "name": "Firefox (Ctrl)", "app": "firefox",
      "modifiers": ["ctrl"],
      "hotkeys": { "volume_up": 115, "volume_down": 114, "mute": 113 },
      "ducking": { "enabled": true, "volume": 25, "hotkey": 88 },
      "auto_switch": true,
      "vol_min": 10, "vol_max": 80,
      "sink": "alsa_output.usb-headset" }
  ],
  "scenes": [
    { "id": "meeting", "name": "Meeting", "hotkey": 88,
      "targets": [
        { "match": "Spotify", "volume": 10, "muted": false },
        { "match": "Discord", "volume": 80, "sink": "alsa_output.usb-headset" },
        { "match": "Steam", "muted": true }
      ] }
  ]
}
```

Hotkey values are evdev bindings. Legacy integer values still mean `EV_KEY` Linux evdev key codes (`KEY_VOLUMEUP`=115, `KEY_VOLUMEDOWN`=114, `KEY_MUTE`=113). Scroll bindings use object form such as `{ "type": "rel", "code": 8, "direction": 1 }` for `EV_REL / REL_WHEEL`.

**UI persistence (`ui`).** Top-level object for automatic GUI state — not exposed in Settings as editable fields. `settings_dialog_width` / `settings_dialog_height` store the last Settings window size in pixels; `0` means “use `sizeHint()` on next open”. `SettingsDialog::hideEvent()` writes them via `Config::setSettingsDialogSize()` (Qt `accept()`/`reject()` hide without `closeEvent`, so persistence must not rely on `closeEvent` alone). On show, size is clamped to the target screen’s available geometry; Preview/OK/Cancel stay outside a `QScrollArea` so they remain reachable when content is taller than the display.

**Media hotkeys (global, MPRIS dispatch).** `media_hotkeys` is a top-level object with `play_pause`, `next`, `previous`, `stop`. Each accepts the same `EV_KEY` integer or scroll-binding object as profile hotkeys. All four default to `0` (unassigned). Stored as `struct MediaHotkeyConfig { HotkeyBinding playPause, next, previous, stop; }` exposed via `Config::mediaHotkeys()` / `Config::setMediaHotkeys()`. Independent of profiles — `InputHandler` resolves bindings in the order **profile > scene > media**: profile bindings first (modifier-aware via `resolveProfileHotkey()`), then scene apply bindings (`resolveSceneHotkey()`, modifier-agnostic in v1, first scene wins on a duplicate binding), then `resolveMediaHotkey()`. Bound keys dispatch via signals `media_play_pause/next/previous/stop` from the InputHandler thread to `MprisClient` slots in the main thread (queued connection); when auto-profile switching has a focused audio target, `App::onFocusedBinaryChanged()` passes it to `MprisClient::setPreferredApp()` so media controls prefer the matching tracked player. If no focused player matches, `MprisClient` falls back to `tracked_players` priority and then the first Playing → Paused player. The same controls are exposed on D-Bus as `org.keyboardvolumeapp.VolumeControl.Media{PlayPause,Next,Previous,Stop}` and via `kv-ctl media play-pause|next|previous|stop`. Debounce reuses the 100 ms profile debounce table with sentinel keys `__media__` (media) and `__scene__:<id>` (scenes). `OsdConfig::mediaKeysOsdMode` controls optional OSD feedback for these hotkeys: `off` shows nothing, `action` shows only the pressed media action label, and `full` queries the selected/auto-active app volume through `VolumeController::queryVolume()` so the normal volume OSD appears.

**Scene hotkeys (global, scene dispatch).** Each `AudioScene` carries an optional `hotkey` binding. `InputHandler::setScenes()` / `currentScenes()` snapshot the scene list per run; assigned scene hotkeys join the grabbed-binding union so they are swallowed everywhere. A matched scene fires `scene_apply(QString sceneId)` from the InputHandler thread; `App` looks the id up in `Config` and calls `VolumeController::applyScene`. `App::onHotkeysMaybeChanged()` restarts the InputHandler when profiles, media hotkeys, **or scenes** change after Settings is saved.

**OSD playback progress config.** `progress_enabled` is the master toggle. `progress_interactive` allows OSD seek controls when the active MPRIS player is seekable. `progress_poll_ms` is clamped to `200..2000` because many players do not emit position changes.

`progress_label_mode` selects the track label preset:

- `app` — audio app name only (default).
- `title_artist` — `Title — Artist` on a single line.
- `artist_title` — `Artist — Title` on a single line.
- `app_track` — `{app}` on top, `Title — Artist` below.
- `player_track` — MPRIS player display name on top, `Title — Artist` below.
- `player_track_art` — same as `player_track` plus the album art on the left.
- `custom` — render `custom_label_top` and `custom_label_bottom` as templates with tokens `{app}`, `{player}`, `{title}`, `{artist}`, `{album}` (see `formatOsdLabelTemplate` in `osdlabelformat.h`). Empty token values are removed along with the immediately-following separator run, so `{title} — {artist}` collapses cleanly when an artist is missing. `custom_label_show_art` (bool, default `false`) toggles the album-art widget for this preset.

Legacy `progress_label_mode` values are migrated on load and persisted: `"track"` → `"title_artist"`, `"both"` → `"app_track"`. Unknown values collapse to `"app"`.

`tracked_players` is a priority allowlist matched case/format-insensitively against MPRIS service names, so names like `YoutubeMusic` can match config entries like `youtube-music`. When focus auto-switch has a matching audio target, that target is preferred within the allowlist before the priority fallback. `media_controls_enabled` shows or hides the prev/play-pause/next buttons row (default `true`). `media_keys_osd_mode` is `off` / `action` / `full` (default `off`); legacy `show_media_keys_osd: true` migrates to `action`, `false` migrates to `off`, and saves keep `show_media_keys_osd = mode != off` for older builds. `expose_mpris` controls whether `org.mpris.MediaPlayer2.keyboardvolumeapp` is registered on the session bus (default `false` — disabled to avoid false-positive detection by apps like discord-music-presence). `osd_scale` is an application-level size multiplier (0.5–3.0, default 1.0) applied on top of Qt DPI scaling; visible OSD edges/corners can update it at runtime through custom mouse resizing. Optional `position_controls_enabled` (default `false`) enables repositioning while the OSD is visible: `position_arrows_enabled` shows on-OSD edge-snap buttons, `position_drag_enabled` allows dragging the interior to move, and `position_keyboard_enabled` activates evdev bindings from `layout_hotkeys` (all unassigned by default). Layout hotkeys are grabbed only when keyboard repositioning is enabled, but consumed only while the OSD overlay is visible; otherwise events pass through uinput.

**Profiles** (canonical source of truth for hotkey → app mapping). Each entry:
- `struct Profile { QString id, name; QStringList apps; QString appRegex; HotkeyConfig hotkeys; QSet<Modifier> modifiers; DuckingConfig ducking; bool autoSwitch; int volMin; int volMax; QString sink; }` — `sink` is the stable PulseAudio sink **name** (empty = system default; cleared in stream-restore when the user switches back to default in Settings); `appRegex` is an optional case-insensitive regex for Follow Focus / `findProfileByApp` in addition to `apps`
- `struct DuckingConfig { bool enabled; int volume; HotkeyBinding hotkey; }` — manual per-profile Focus Audio. `volume` is clamped to `0..100`; unassigned binding means no hotkey.
- `enum class Modifier { Ctrl, Shift }` — left/right collapsed to canonical (Ctrl/Shift only in v1; Alt/Meta out of scope)
- API: `profiles()`, `setProfiles(QList<Profile>)` (validates non-empty + uniqueifies ids with numeric suffix on collision; clamps `volMin`/`volMax` to `0..100` and swaps when inverted), `defaultProfile()` (= `profiles().first()`), `setDefaultProfileApp(QString)`, `findProfileByApp(QString)` (case-insensitive contains / `app_regex` match among auto_switch-enabled profiles)
- `autoSwitch` (default `true`) — whether this profile participates in auto-profile switching by focused window
- `volMin` / `volMax` (defaults `0` / `100`, percent) — per-profile absolute volume limits. `VolumeController::changeVolume`/`setVolume` clamp the resulting volume to `[volMin/100, volMax/100]` across all 4 fallback paths (active sink-input, stream-restore DB, PipeWire node, parked). Used by profile hotkeys (`App::changeVolume`), bare D-Bus `VolumeUp`/`VolumeDown`/`Volume` setter (against the default profile), and `VolumeUpProfile`/`VolumeDownProfile`. `ApplyScene` and `toggleDucking` intentionally bypass these limits — scenes are explicit mixer presets and ducking is a temporary override.
- `autoProfileSwitch()` / `setAutoProfileSwitch(bool)` — global on/off (default `false`)
- `Modifier` ↔ string helpers: `modifierToString(Modifier)`, `modifierFromString(QString)`

**App identity layer** (aliases + filters). Top-level config keys plus helpers in `appmatcher.h` / `appaudiofilters.{h,cpp}`:
- `struct AppAlias { QString match, display, target; }` — `app_aliases` array; UI shows `display`, volume ops use `target` when set
- `struct AudioAppFiltersConfig` — `extra_system_binaries` / `remove_system_binaries` / `extra_skip_app_names` / `remove_skip_app_names` applied on top of built-in `SYSTEM_BINARIES` / `SKIP_APP_NAMES`
- API: `appAliases()` / `setAppAliases()`, `audioAppFilters()` / `setAudioAppFilters()`, `effectiveSystemBinaries()` / `effectiveSkipAppNames()`
- `VolumeController::setConfig(Config*)` lets `PaWorker` read identity settings on each `listApps` refresh; `AppListWidget` uses the same filters/aliases
- `appMatchCandidates()` treats `limusic-app` and `limusic` as two client names for LiMusic. This keeps an existing `limusic-app` profile working with the `limusic` binary while leaving an embedded `mpv` node separate from a standalone `mpv` profile.

**Audio scenes** (named mixer presets). Each scene:
- `struct AudioScene { QString id, name; QList<SceneTarget> targets; HotkeyBinding hotkey; }`
- `struct SceneTarget { QString match; std::optional<int> volume; std::optional<bool> muted; std::optional<QString> sink; }`
- `match` uses the same app/binary names accepted by `VolumeController`; `volume` is clamped to `0..100`; omitted `volume`/`muted`/`sink` leaves that state unchanged. Sink-only targets are valid.
- `hotkey` is an optional global evdev binding (same key/scroll format as profile hotkeys). Serialized as the JSON `hotkey` field; missing in legacy configs → unassigned. Applying it routes through `scene_apply(id)` → `VolumeController::applyScene`.
- API: `scenes()`, `setScenes(QList<AudioScene>)` (uniqueifies ids and drops malformed targets; preserves each scene's hotkey).
- Editing: the Settings dialog has a Scenes table (name / target summary / hotkey) with Add / Edit / Remove / Duplicate / Apply, backed by `SceneEditDialog` (`sceneeditdialog.h/cpp`). Each target row has a `match` (typed or picked from `AppListWidget`), an optional `0..100` volume, and a mute mode of leave-unchanged / mute / unmute. Duplicating a scene clears the copy's hotkey so two scenes never share a binding by accident.
- Apply is single-sourced through `VolumeController::applyScene(const AudioScene&)` — tray menu, D-Bus `ApplyScene`, the Settings "Apply" button, and scene hotkeys all call it instead of duplicating the per-target loop. Sink routing is applied before volume/mute so per-device default volume can't override the scene's requested level. Scenes intentionally bypass per-profile volume limits.

**Migration & legacy mirror.** `Config::load()` synthesizes a single `default` profile from legacy `selected_app` + top-level `hotkeys` when `profiles` is missing/empty, then `saveUnlocked()` writes the new schema. Top-level `selected_app` and `hotkeys` are kept in sync as a deprecated mirror of `profiles[0]` (one release of compat) — `setSelectedApp()`/`setHotkeys()` mirror into the default profile and vice versa, so existing D-Bus/MPRIS clients keep working.

### `cpp/src/pwutils.h/cpp` (+ `pwsession`, `pwclientfilter`, `pwnodecontrol`) — PipeWire utility

Shared utility for listing idle PipeWire audio clients and controlling PipeWire stream nodes via libpipewire. Used by both `VolumeController` (via `PaWorker`) and the first-run wizard (`AppPage`). Internally split into three layers behind the `pwutils.h` facade:

- **`pwsession.{h,cpp}`** (`pwdetail::PipeWireSession`, `snapshotObjectInfo()`) — libpipewire initialization, thread loop, core/registry lifecycle, sync with timeout, and registry global snapshot.
- **`pwclientfilter.{h,cpp}`** (`clientsFromPipeWireGlobals()`, `pipeWireNodeMatchesApp()`, `pwdetail::populateNodeOwner()`) — pure filtering, client-id owner mapping, and name normalization without libpipewire I/O.
- **`pwnodecontrol.{h,cpp}`** (`PipeWireNode` volume math, `pwdetail::readNodeProps()`, `pwdetail::setNodeProps()`) — `SPA_PARAM_Props` reader/writer.
- **`pwutils.cpp`** — thin `PipeWireVolumeBackend` facade and compatibility one-shot free functions.

Registry callbacks mutate `PipeWireSession::globals` on the PipeWire loop. Read or copy it only while holding that loop's lock, including when resolving the owner of a single node.

- **`PipeWireClient` struct** — `{ QString name; QString binary; QString id; }`
- **`PipeWireNode` struct** — node identity plus `rawVolume`, `channelVolumes`, mute state, and helpers for the mixer-visible and effective levels. `object.serial` distinguishes a newly created node when PipeWire reuses a global id.
- **`SYSTEM_BINARIES` / `SKIP_APP_NAMES`** — built-in `QSet<QString>` defaults in `appaudiofilters.{h,cpp}`; re-exported via `pwutils.h`. User overrides come from `Config::effectiveSystemBinaries()` / `effectiveSkipAppNames()`
- **`listPipeWireClients(systemBinaries, skipAppNames)`** — snapshots the PipeWire registry through libpipewire, filters system binaries, renames skipped app names to their binary, and returns a deduplicated list. Defaults to the built-in constants. Returns empty list on connection failure or timeout.
- **Display name vs control target** — `PipeWireClient::name` is the UI label, `PipeWireClient::binary` is the owning client's control target, and `PipeWireClient::id` is the PipeWire client global id when known. Some apps expose a friendly client (`harmonoid`) but play through a technical stream node (`mpv`). In that case the UI should keep the owner binary as the control target so a separate `mpv` profile cannot claim the embedded stream.
- **Stream node ownership** — when a `PipeWire:Interface:Node` has `client.id`, map it back to the owning `PipeWire:Interface:Client` by object/global id. Do not infer ownership from `application.process.binary` alone; Harmonoid exposes a node with `application.name=mpv`, `application.process.binary=mpv`, `node.name=mpv`, `media.name=Harmonoid`, and `client.id` pointing to the `harmonoid` client.
- **Generic names** — `media.name=Playback` is not an app name. For browser wrappers (for example YouTube Music using Chromium), prefer the process binary (`youtube-music`) over generic `application.name=Chromium` / `media.name=Playback`.
- **`inspectPipeWire()` / `findPipeWireNodesForApp()` / `readPipeWireNode()`** — take read-only snapshots and read `SPA_PARAM_Props` without spawning `pw-cli`. The snapshot includes every output stream so active PA sink inputs can be joined exactly through their `object.id` property.
- **Visible-volume write contract** — PipeWire stores `SPA_PROP_volume` and `SPA_PROP_channelVolumes` as separate linear DSP gains, while PulseAudio-compatible mixers expose the cubic-root channel scale. `setPipeWireNodeVisibleVolume()` / `setPipeWireNodeVisibleChannelVolumes()` therefore write `rawVolume = 1.0` and cube each user-visible channel value. Never write a requested percentage to `SPA_PROP_volume`: WirePlumber persists that hidden multiplier even though KDE Plasma, pavucontrol, and `wpctl` continue to show the unchanged channels.
- **Exact non-volume restore** — `restorePipeWireNodeVolumeState()` is restricted to sink moves and restores the exact pre-move raw/channel representation. Startup, refresh, reconnect, focus/profile switching, routing, and discovery must remain read-only with respect to volume. A pre-existing non-unity raw multiplier is reported through `hiddenVolumeDetected` and normalized only by an explicit volume-changing action, preserving its effective gain.
- **Persistent hot-path backend** — `PaWorker` owns one `PipeWireVolumeBackend` for its lifetime. Reads, visible writes, ducking, pending replay, and routing reuse that connection instead of creating a thread loop/context/registry round-trip per hotkey event. Registry removals are tracked, a failed core is discarded and reconnected lazily on the next operation, and `PaWorker::cleanup()` closes the connection explicitly before its thread exits. Errors from an individual proxy fail its current read or write without invalidating the connection; core and broken-connection errors still trigger reconnection. The compatibility free functions remain short-lived for non-worker callers.

### `cpp/src/applistwidget.h/cpp` — `AppListWidget`

Reusable `QWidget` containing a `QListWidget` + Refresh button for PipeWire audio client selection. Shared between `AppPage` (first-run wizard) and `AppSelectorDialog` (tray).

- **`populate(Config *)`** — calls `listPipeWireClients()`, adds "No default application" (enabled, first), adds "No audio applications found" (disabled) if empty, otherwise lists each client; pre-selects the current `Config::selectedApp()`.
- **`selectedAppName()`** — returns the `Qt::UserRole` data of the selected item. This is the control target (`PipeWireClient::binary`), not necessarily the visible label.
- **`setSelectedApp(name)`** — selects the item with matching data or visible text, case-insensitively, so older configs using display labels still preselect correctly.
- Uses `app_selector.*` translation keys (`app_selector.no_default`, `app_selector.no_apps`, `app_selector.refresh`).

### `cpp/src/appselectordialog.h/cpp` — `AppSelectorDialog`

Modal `QDialog` for changing the default audio application. Opened from the tray menu via "Change default application..." action.

- Embeds an `AppListWidget`, subtitle label, OK/Cancel `QDialogButtonBox`.
- On accept: reads `selectedAppName()` from the widget, saves via `Config::setSelectedApp()`, accepts.
- Window title: `app_selector.title`, subtitle: `app_selector.subtitle`.

### `cpp/src/aboutdialog.h/cpp` — `AboutDialog`

Application-modal, bilingual dialog opened from the tray menu via "About...". The About tab
shows the embedded app icon, `QApplication::applicationVersion()`, author and project links, and
the `GPL-3.0-or-later` identifier. The License tab displays the canonical root `LICENSE` file as a
read-only, selectable `:/license.txt` Qt resource, so installed builds retain the complete license
text without depending on a filesystem or network path. The dialog uses
`centerDialogOnScreenAt()` for the same multi-monitor placement behavior as other tray dialogs.

### `cpp/src/screenutils.h` — `centerDialogOnScreenAt()`

Header-only utility that centers a dialog on the screen containing the given global position. Used to fix dialog placement on XWayland multi-monitor setups where Qt defaults to the primary screen, which is often wrong.

```cpp
inline void centerDialogOnScreenAt(QWidget *window, const QPoint &globalPos,
                                   bool preserveSize = false)
```

- `QApplication::screenAt(globalPos)` → fallback to `primaryScreen()`.
- When `preserveSize` is `false` (default): `ensurePolished()` + `adjustSize()`; final size = `sizeHint` expanded to `minimumSizeHint` and `minimumSize`; `resize()` if needed.
- When `preserveSize` is `true`: skip the resize step — used by `SettingsDialog::showEvent()` after restoring a saved size from config.
- Position centered inside `screen->availableGeometry()`, clamped to screen bounds.
- `window->move(x, y)` — no event filters, QTimer, or window-flag manipulation.

**Call sites:** All 4 parentless dialogs capture `QCursor::pos()` before construction and call `centerDialogOnScreenAt()` before `exec()`:
- `SettingsDialog` and `AppSelectorDialog` in `cpp/src/trayapp.cpp`
- `DeviceSelectorDialog` in `cpp/src/app.cpp` and `FirstRunWizard` in `cpp/src/main.cpp`

### `cpp/src/appmatcher.h` — `matchBinaryToApp()`

Header-only helper that maps a focused-window binary name to an `AudioApp` from the PipeWire app cache, used by `App::onFocusedBinaryChanged()` to drive auto-profile switching.

```cpp
inline QString matchBinaryToApp(const QString &binary, const QList<AudioApp> &apps)
```

- Returns the `AudioApp::name` of the first app whose `name` or `binary` is a case-insensitive substring of the focused binary (or vice versa); empty otherwise.
- **Skips candidate fields that are empty** — `QString::contains("")` returns `true`, so an `AudioApp` with an empty `name` or `binary` would otherwise match every focused window and hijack auto-switching.

### `cpp/src/volumecontroller.h/cpp`, `paworker.h/cpp`, `pawatcherthread.h/cpp`, `pabackend_helpers.h/cpp` — `VolumeController`, `PaWorker`, `PaWatcherThread`, `AudioApp`

`volumecontroller.h/cpp` is a thin main-thread Qt facade (`QThread` lifecycle, caches, `QMetaObject::invokeMethod` dispatch). `paworker.h/cpp` implements `PaWorker`, `pawatcherthread.h/cpp` implements `PaWatcherThread`, and `pabackend_helpers.h/cpp` holds shared PA callback data and volume/stream-restore helpers in namespace `pabackend`.

During shutdown, `VolumeController::close()` posts cleanup to the audio worker. The worker waits for the posting call to return before quitting its event loop. This keeps the Qt dispatcher alive through the final wake-up even if cleanup has already finished. The controller joins the audio thread before the local semaphore goes out of scope.

The PulseAudio operation state callback wakes the waiting worker on completion or cancellation. The worker checks for shutdown at most 20 ms apart while waiting and removes the callback under the mainloop lock before the semaphore leaves scope.

All PulseAudio/PipeWire operations run on a dedicated `PaWorker` thread (moved via `moveToThread`). The public API is **async**: `changeVolume`/`toggleMute`/`toggleDucking` post work via `QMetaObject::invokeMethod`; results come back as signals.

`toggleDucking(keepApp, duckVolume)` is manual per-profile Focus Audio: first call snapshots every active or idle stream except `keepApp` independently, including exact visible channel values, and lowers them to `duckVolume`; the next call restores each stream's channels. Normal shutdown attempts the same restore during either fade and while ducking is active, with a 1500 ms deadline between writes. Each snapshot keeps its stream identity through reconnect. PipeWire writes require the original object's serial and connection generation. For native PulseAudio, a reconnect to the same server preserves the original client and stream indexes, scoped by the server cookie. After a server restart, application and media metadata must identify a stream uniquely in both snapshots. Ambiguous replacements are left untouched. If the original representation contained a hidden raw multiplier, the snapshot folds it into the restored visible channels so normalization preserves the former effective gain. Ducking changes only volume, not mute.

An unrelated stream may disappear during PipeWire enumeration or proxy teardown.
A core ENOENT for that resource does not invalidate the connection generation.
A failed write still fails its own request. Disconnects invalidate old snapshots.


4-level fallback strategy (in hot-path order):

1. **Active sink input** — enumerate through libpulse, then on pipewire-pulse use the exact `object.id` to write visible channel volume through libpipewire; native PulseAudio stays on `pa_context_set_sink_input_volume`
2. **PipeWire node** (libpipewire) — for paused/idle nodes; all matching output streams are updated
3. **Stream restore DB** (libpulse) — persists across pause/resume; on pipewire-pulse the value is also parked so the first live node is normalized to raw unity
4. **Pending watcher** — stores desired volume/mute in `PaWorker` until the application reconnects. Subscription readiness and sink-input changes schedule an apply only when work is pending. On pipewire-pulse, unlinked inputs are skipped until their output is available. The negotiated channel map also supplies the channel count while the initial volume vector is incomplete.

**Output sink routing** (separate from volume): `listSinks()` / `setAppSink(app, sinkName)` / `clearAppSinkOverride(app)` on the PA worker thread. Cascade: snapshot each matching stream's exact raw/channel or PulseAudio channel state → move the sink-input → restore that exact state → update the stream-restore `device` field → park in `m_pendingSinks` until persistence succeeds. Routing never normalizes or otherwise changes volume, including automatic profile/focus routing. `clearAppSinkOverride` writes `device=nullptr` to stream-restore; requests are parked in `m_pendingSinkClears` while PA is down and flushed on reconnect. `PA_SUBSCRIPTION_MASK_SINK` debounces `sinksReady`. `App::activateProfile()` routes profile sinks once per `(profile, focused app)` transition (`m_lastActivatedProfileId` / `m_lastActivatedRouteApp`, cleared on `settingsChanged` and `sinksReady`). It uses `setProfileAppSink()` so `VolumeController` records dynamic `app_regex` targets; Settings includes those targets when clearing stale stream-restore overrides after a profile sink/regex change or removal. Per-profile D-Bus methods call `applyProfileSink()` before volume/mute. PipeWire `target.object` fallback is intentionally out of scope in v1.

`listApps()` returns cached data immediately and posts a background refresh that emits `appsReady(list)`. Configured `audio_app_filters` are applied consistently to active PulseAudio sink inputs and idle PipeWire clients before aliases are applied. Every refresh also performs a read-only hidden-volume scan; each affected node serial is warned once. The background watcher listens for new sink-input events and applies only volumes parked by an earlier explicit operation.

On pipewire-pulse, active sink inputs use the owning PipeWire client identity when available; PulseAudio stream fields are the fallback when owner metadata is unavailable. `listApps()` maps active streams through `client.id` where possible, so an embedded renderer is listed under its owning app and keeps the owner binary as its control target (for example display `harmonoid`, target `harmonoid`, with an embedded node named `mpv`).

`PaWorker` detects `PA_CONTEXT_FAILED` / `PA_CONTEXT_TERMINATED`, tears down the stale libpulse context, and reconnects with exponential backoff (500ms up to 30s). It identifies pipewire-pulse from `pa_server_info::server_name`; without that proof it keeps the native PulseAudio path for compatibility. PA hot paths first check `contextReady()`; if PA is down, they skip libpulse, try the PipeWire libpipewire fallback, and otherwise park pending volume/mute until the app reconnects. Reconnect itself performs no volume write except replaying a value that was already explicitly parked.

`PaWatcherThread` emits both `sinkInputAppeared` (PA NEW event) and `sinkInputRemoved` (PA REMOVE event). It also rebuilds its PA subscription after context loss. `PaWorker` connects both sink-input signals to a 500ms debounce `QTimer` (`m_refreshTimer`) that calls `doListApps(true)` — so the tray menu rebuilds automatically whenever an audio app starts or stops, without any manual Refresh click. The existing `appsReady → TrayApp::rebuildMenu` connection handles the UI update. `doApplyPending` (100ms one-shot) always fires before the debounce timer, so pending volumes are applied before the refreshed list is emitted.

App/binary filter defaults (`SYSTEM_BINARIES`, `SKIP_APP_NAMES`) live in `appaudiofilters.{h,cpp}` (re-exported from `pwutils.h`) and are shared with `AppPage` via `Config::effective*` overrides.

### `cpp/src/inputhandler.h/cpp` — `InputHandler`, `KeyCaptureThread`

**`InputHandler`** (extends `QThread`): reads evdev events from the selected device, its siblings, all other devices advertising any configured hotkey binding (`EV_KEY` keys or scroll `EV_REL` codes), and independent modifier-bearing keyboards (`KEY_LEFTCTRL`/`KEY_RIGHTCTRL`/`KEY_LEFTSHIFT`/`KEY_RIGHTSHIFT`). Only nodes advertising a configured binding are grabbed exclusively and mirrored via uinput so non-hotkey events pass through transparently. Other useful siblings and independent modifier keyboards remain passive read-only readers (no `EVIOCGRAB`, no uinput). Hotkey events that resolve to a profile are swallowed (never re-injected); hotkey events with no matching profile are forwarded so typing/scrolling isn't blocked.

On `EPOLLERR`/`EPOLLHUP` or a fatal evdev read error, retire both poll sources for the affected device before closing it; keep the source storage stable until the current event batch is complete. Remove only that device's entry from per-device held modifiers so modifiers held on other keyboards stay intact. Other devices remain active. `KeyCaptureThread` similarly removes disconnected devices. The `InputPoll` regression uses an isolated uinput device and skips when uinput is unavailable.

For grabbed devices with keyboard LEDs, the physical evdev node is opened read/write when possible. The uinput fd is added to the same `epoll()` loop so output `EV_LED` events from the desktop (`LED_NUML`, `LED_CAPSL`, `LED_SCROLLL`) are mirrored back to the physical keyboard via `libevdev_kernel_set_led_value()`. This keeps logical lock state and hardware indicators in sync while the desktop talks to the virtual uinput mirror. On shutdown, `InputHandler` preserves LED state for all uinput mirrors, destroys all mirrors/grabs, waits briefly for the desktop input stack to settle, then restores the preserved state on the physical devices; do not collapse this into per-device destructor cleanup or later uinput removals can switch LEDs off again.

API: `setProfiles(QList<Profile>)` / `currentProfiles()`. Signals carry the resolved `profileId` so `App` can route to the right audio app:
```cpp
void volume_up(const QString &profileId);
void volume_down(const QString &profileId);
void volume_mute(const QString &profileId);
void ducking_toggle(const QString &profileId);
```

**Modifier tracking.** Per-device raw evdev modifier codes (`KEY_LEFTCTRL`, `KEY_RIGHTCTRL`, `KEY_LEFTSHIFT`, `KEY_RIGHTSHIFT`) are tracked across captured devices, passive siblings, and independent passive modifier keyboards, then aggregated via `aggregateHeldModifiers()`. Captured modifier events are **forwarded to uinput**; passive device events reach the desktop directly. Free helpers (testable, no Qt event loop required):
- `bool isTrackedModifierCode(int code)`
- `QSet<Modifier> normalizeHeldModifiers(const QSet<int> &raw)` — collapses L/R variants
- `QString resolveProfile(HotkeyBinding binding, const QSet<Modifier> &held, const QList<Profile> &profiles)` — picks the profile whose `modifiers` set is a subset of `held` and whose binding matches; tie-broken by **specificity** (most required modifiers wins), then first-in-list. Returns empty string when no profile matches. `int` overloads treat the value as an `EV_KEY` binding.
- `ProfileHotkeyMatch resolveProfileHotkey(...)` — returns both profile id and action (`VolumeUp`, `VolumeDown`, `Mute`, `DuckingToggle`) for runtime dispatch.

**Debounce** is keyed per `(HotkeyBinding, profileId)` so key and scroll bindings with the same numeric code don't block each other (100ms window).

**v1 limitations** (TODO comments in source):
- A modifier key on a separate keyboard with no hotkey bindings won't be observed unless it is a sibling of the selected device.
- `m_heldModifiers` can go stale on focus loss (rare with grabbed devices) — accepted in v1.

Key repeat events (`ev.value == 2`) are handled alongside regular press events (`ev.value == 1`).

`std::atomic<bool>` used for all thread-shared flags (`m_running`) — never `volatile bool`.

**`EvdevDevice`** (RAII, move-only) in `evdevdevice.h/cpp` — manages fd, optional read/write mode for LED mirroring, `libevdev*`, grab/ungrab, and `libevdev_uinput*` with automatic cleanup in destructor. Used by `InputHandler`, `DeviceSelectorDialog`, and `FirstRunWizard`. `getVolumeDevices()` also lives in `inputhandler.h/cpp`.

**Device selection logic:**
- `findSiblingDevices(path)` — finds all nodes sharing the same `phys` prefix
- `findHotkeyDevices(path, bindings)` — one capability scan using sysfs metadata (libevdev fallback if unavailable or malformed); devices with a configured binding are exclusive (grabbed + uinput mirror), while siblings and independent modifier-bearing keyboards are opened passively (read-only, no grab/uinput)

Hot-plug rescans must exclude the event nodes of this process's existing uinput mirrors, obtained from `libevdev_uinput_get_devnode()`. Otherwise a mirror exposing a configured hotkey is discovered as a new physical device and can be grabbed and mirrored recursively.

Startup prepares all mirrors and checks every `epoll` registration before any
exclusive grab. The input loop then drains events that the desktop already
received, leaving each physical node active for its mirror's 500 ms discovery
period. Earlier mirrors settle while later ones are prepared, rather than
adding a global delay after the entire device list is ready. Each mirror
activates only after its physical node has no held keys or buttons and no
queued events. A held key postpones only that node's handoff;
its release still reaches the original desktop device. Configured hotkeys use
the desktop's normal behavior until their node activates. This grace period
allows compositor discovery but is not a compositor readiness acknowledgement;
physical typing/pointer testing is still required for startup changes.
Static `phys` / `ev` / `key` / `rel` capabilities are read from sysfs, without
opening and closing every evdev node (evdev close can wait for kernel RCU).
The parser handles both 32-bit compat and native 64-bit bitmap word layouts;
unavailable or malformed metadata falls back to libevdev. Runtime nodes are
opened writable once, with a read-only retry, so LED keyboards do not need a
second initialization and close/reopen cycle.
Preparation, polling or grab failures leave the affected physical input
ungrabbed. Cancelled startup must not restore LED defaults from mirrors that
never activated. LED output forwarding and startup LED polling begin only for
activated mirrors. Each writable mirror keeps one read-only LED-state fd
instead of opening/closing its evdev node on each 250 ms startup poll; ownership
moves with `EvdevDevice` and cleanup closes it with the uinput mirror. Held
Ctrl/Shift state is seeded from libevdev before the first event, including
passive siblings. The existing shutdown LED restoration order is preserved.
Physical `EV_LED` feedback is never reinjected into uinput, including during
resynchronization: the desktop owns the virtual LED state. Reinjecting echoes
of physical LED writes can make uinput emit another output event and keep the
input thread busy forwarding LED state indefinitely.

**`KeyCaptureThread`** (extends `QThread`): used in the settings dialog to capture a single keypress or wheel scroll for hotkey rebinding. Emits `hotkey_captured(binding)` or `cancelled()`. A press can reach the desktop while the dialog is enumerating devices. Grabbing that node before the matching release can leave the desktop repeating a key such as `KEY_KP0`. Keep busy nodes open for passive capture and retry each one after draining its events. Other nodes can grab independently.

`tryGrabForCapture()` checks `EvdevDevice::readyForGrab()` before and immediately after grabbing. The same readiness check used by mirror activation requires an empty kernel key bitmap (`EVIOCGKEY`) and no pending libevdev events. A failed second check releases the grab immediately. These ioctls are separate, so the checks narrow the race but cannot provide an atomic handoff. The Qt capture path remains available while the thread is observing passively.

### `cpp/src/osdwindow.h/cpp` — `OSDWindow`

Frameless, always-on-top Qt widget. Three height modes (all dimensions scale via `scaled()`):
- `OSD_H_BASE = 70` — volume only
- `OSD_H_PROGRESS = 112` — volume + progress row (no controls)
- `OSD_H_CONTROLS = 138` — volume + progress row + media controls row

Width is `OSD_W = 220` px. All constants are logical base values — `scaled(int base)` multiplies by `OsdConfig::osdScale` (0.5–3.0, default 1.0) and rounds.

Mouse resize. Because the OSD is frameless/layer-shell-capable, resizing is custom: `OSDWindow` detects all edges/corners, shows resize cursors, computes a proportional scale for the current height mode, clamps it to `0.5..3.0`, stops the hide timer while dragging, and persists the final `osd_scale` plus the adjusted `screen/x/y` on mouse release. Left/top drags move the OSD so the opposite edge stays anchored. Do not replace this with platform window decorations or compositor resize calls.

Mouse resize updates use a single-shot precise timer paced by the current screen's refresh rate (60 Hz fallback). Each pending resize retains only the newest event's global position; release applies its coordinate synchronously before saving and stops the timer, while cancellation discards pending work. XWayland moves handle pointer events immediately and reuse the existing backing store. Native layer-shell moves switch into a temporary fullscreen overlay: the layer surface fills the screen with zero margins while the OSD content lives in an inner `m_panel` that is `move()`d with `panelPos = pointerLocal - grabLocal`. That keeps pointer coordinates screen-stable so the grab point stays under the cursor; moving via margins alone fights compositor catch-up and lets the cursor slip off the OSD. After painting the enlarged surface, the drag waits for two window update opportunities before interpreting fullscreen-local coordinates; the first can belong to an older frame. Movement and release coordinates arriving during this transition are ignored, so a quick click preserves the starting position. On release the overlay uses the last processed motion position rather than the button event coordinates, which may be stale after the surface transition; it then restores top-left anchors, returns the panel to `(0,0)`, and writes that position through LayerShellQt margins. Cancellation restores the starting position without showing a window that is being hidden. Volume and media-action refreshes update the content without replacing the live drag position or overlay margins, and do not restart the hide timer while moving. Hiding an individual content widget does not cancel a drag; showing the settings preview cancels it before switching modes. Idle / non-drag positioning still uses margins only. Resizing skips identical updates and uses the same rounded font sizes as the final styles to avoid repeated fractional font layout and a font-size jump on release. All of this stays on the Qt GUI thread.

`showVolume(app, volume, muted)` — main display call, starts the auto-hide timer.
After `show()`, position is also set via `QWindow::setPosition()` for XWayland compatibility. On native Wayland, resize still updates the fixed widget size, and idle position changes go through LayerShellQt margins; live mouse drag uses the fullscreen panel overlay above.

Progress row API:
- `setProgressEnabled(bool)` caches the master toggle and hides the row when disabled.
- `setProgressVisible(bool)` shows or hides the row for player presence and refreshes labels immediately so `progressLabelMode=track` falls back to the app label when the row disappears; it is a no-op while disabled.
- `updateTrack(title, artist, lengthUs, canSeek)` refreshes label mode, seekability and duration. `lengthUs <= 0` is live-stream mode: disabled bar and `LIVE` label.
- `updatePosition(positionUs)` maps the position to the progress bar's 0-1000 range and updates the elapsed/total time label.
- `eventFilter()` handles click/drag seeking on the progress bar. It emits `seekStarted()`, repeated `seekRequested(positionUs)`, applies the release coordinate as the final seek target, and emits `seekFinished()` on release/cancel. Always clear `m_seeking` via `finishSeeking()` before returning through interaction guards, otherwise `MprisClient` polling can remain suspended.
- `progressLabelMode` controls whether the main label shows the app, track, or app plus track row.

App and track labels use `MarqueeLabel` (inner class in `osdwindow.cpp`): when the text exceeds the widget width, it pauses 1.5 s, scrolls left at ~33 fps, pauses 1 s at the end, then resets. Short text that fits displays statically. No config option — always active for both labels.

Track label rendering. `refreshNameLabel()` builds `LabelTokens { app, player, title, artist, album }` and feeds `osd.progressLabelMode` through a switch: built-in presets map to fixed templates, `custom` reads `osd.customLabelTop` / `osd.customLabelBottom`. Both lines run through `formatOsdLabelTemplate(template, tokens)` (free function in `osdlabelformat.h/cpp`) which substitutes `{app|player|title|artist|album}`, then sentinel-walks empty tokens to strip the following separator run — so `"Title — "` collapses to `"Title"` without disturbing `"Spotify: Title"`. Unknown `{tokens}` are left literal for debuggability. An empty bottom-line result hides `m_labelTrack` entirely. `m_playerName` is fed by `App` from `MprisClient::activePlayerChanged` (capitalized for display, e.g. `"Spotify"` vs the service suffix `"spotify"`).

Album art. `m_albumArt` is a square `QLabel` (`scaled(36)`) placed to the left of the progress content via a new outer `QHBoxLayout` on `m_progressRow`. `refreshAlbumArtVisibility()` shows it for `player_track_art` always and for `custom` when `customLabelShowArt` is true. `OSDWindow::setAlbumArt(QPixmap)` (slot) stores the original image and fits it into the current square with `Qt::KeepAspectRatio` and smooth transformation, leaving transparent letterboxing rather than distorting non-square artwork; `refreshAlbumArtPixmap()` repeats this after OSD scaling changes. `App` wires `AlbumArtCache::ready` to it, filtering stale results by comparing against `MprisClient::activePlayer().artUrl`. `AlbumArtCache` (`albumartcache.h/cpp`) backs three schemes: `file://` (synchronous), `data:` (base64 decode), `http(s)://` (`QNetworkAccessManager` async + on-disk SHA1 cache under `QStandardPaths::CacheLocation/keyboard-volume-app/art/`). LRU memory cache caps at 64 entries; no hard disk-size limit in v1.

Media controls row (inside `m_progressRow`, below the progress bar):
- `setMediaControlsEnabled(bool)` — shows/hides `m_controlsRow` (⏮ prev / ⏵⏸ play-pause / ⏭ next buttons) and calls `applySize()` to resize the window. Called from `reloadStyles()`.
- `updatePlaybackStatus(status)` — switches the play/pause button glyph: `\u23F5` (▶) when Paused/Stopped, `\u23F8` (⏸) when Playing. Connected from `MprisClient::playbackStatusChanged`.
- Clicking the buttons emits `playPauseRequested()`, `previousRequested()`, `nextRequested()` — wired to `MprisClient::playPause`, `previous`, `next` in `app.cpp`.
- Button styling: transparent background, OSD text color, hover = bar color; applied in `applyColorStyles()`.
- `applySize()` uses three-way logic: base / progress / progress+controls.

### `cpp/src/mprisclient.h/cpp` — `MprisClient`

Consumes external MPRIS2 players from the session bus. It detects services named `org.mpris.MediaPlayer2.*`, fetches `org.mpris.MediaPlayer2.Player` properties asynchronously, and emits active-player, track, position, playback-status and no-player signals for OSD playback progress wiring.

Selection is deterministic: filter by `Config::osd().trackedPlayers`, sort by that priority list, then prefer the first Playing player over the first Paused player. Matching uses the full service suffix after `org.mpris.MediaPlayer2.`, so instance names like `vlc.7389` still match tracked player `vlc`. `reload()` re-reads tracked players and poll interval, re-evaluates the active player, and re-emits the current track so settings toggles can show an already-active player immediately.

`MprisClient` lives in the main Qt thread only. All D-Bus reads are async via QtDBus; do not call it from `PaWorker` or `InputHandler`. It may keep active-player and metadata state current while progress is disabled, but it must not poll `Position` unless `Config::osd().progressEnabled` is true.

Harmonoid-specific guards: Harmonoid can push high-frequency `Position` via `PropertiesChanged` while an async `Get(Position)` poll briefly returns stale `0`; suppress Harmonoid poll replies that jump backwards by more than ~2s from the last accepted position. Harmonoid may also send transient incomplete metadata; keep the existing track identity/local TagLib duration when the same track briefly lacks URL, title/artist, or length. For live diagnosis, run with `KVA_DEBUG_PROGRESS=1` to log MPRIS→OSD progress decisions.

`PlayerInfo` struct: `service` (D-Bus name), `displayName`, `status` (`Playing`/`Paused`/`Stopped`), `canSeek`, `lengthUs`, `trackId`, `title`, `artist`, `album`, `artUrl`.

`album` and `artUrl` are parsed from `xesam:album` and `mpris:artUrl` metadata respectively. `artUrl` may be a `file://`, `http(s)://`, or `data:` URI; consumers route it through `AlbumArtCache` before rendering. Harmonoid transient-empty guards apply to `album` and `artUrl` too — when a fresh `Metadata` push lacks them but the trackid is unchanged, the previous values are preserved.

`PlayerInfo` includes playback capability flags: `canGoNext`, `canGoPrevious`, `canPause`, `canPlay` — read from D-Bus properties `CanGoNext`, `CanGoPrevious`, `CanPause`, `CanPlay` during initial fetch and `PropertiesChanged` updates.

Signals:
- `activePlayerChanged(PlayerInfo)` — new active player selected or lost
- `trackChanged(title, artist, lengthUs, canSeek)` — track metadata updated
- `albumArtChanged(QString artUrl)` — fired whenever the active player's `mpris:artUrl` changes, including when the player vanishes (empty string). Independent from `trackChanged` so callers can keep the album-art pipeline lean.
- `positionChanged(qint64 positionUs)` — position polled from active player (only when `progressEnabled`)
- `playbackStatusChanged(QString status)` — Playing/Paused/Stopped state changed
- `noPlayer()` — no tracked player available on the session bus

Playback control slots (async D-Bus calls to the active player, no-op when no active player):
- `playPause()` — calls `org.mpris.MediaPlayer2.Player.PlayPause()`
- `next()` — calls `Next()`; no-op when `!canGoNext`
- `previous()` — calls `Previous()`; falls back to `setPosition(0)` (restart track) when `!canGoPrevious`

### `cpp/src/trayapp.h/cpp` — `TrayApp`

System tray icon with context menu. `currentApp()` returns `Config::defaultProfile().app` (the default profile's app, NOT the legacy `selectedApp()` directly). Selecting an app from the tray's radio list calls `Config::setDefaultProfileApp(name)`, which updates the default profile and mirrors to legacy `selected_app` for D-Bus/MPRIS continuity.

Keep the scene submenu attached across app refreshes. Reattaching the same QMenu can leave Plasma requesting the old D-Bus menu ID. Rebuild scene actions only when their IDs or labels change. Destroy the submenu when the last scene disappears or the language changes.
When the tray host is unavailable, hidden-volume warnings use a no-reply org.freedesktop.Notifications.Notify message to keep the Qt event loop responsive during notification service startup.

Rebuilds the app list when `VolumeController::appsReady` fires. If a transient refresh/reconnect list does not contain the configured app, `TrayApp` keeps the default profile's app unchanged instead of auto-selecting the first available app.
The tray icon is loaded from Qt resources (`:/icon.png` via `resources.qrc`) — no external icon file required at runtime.

Menu actions: current app list (checkable radio items), Refresh, **Change default application...** (opens `AppSelectorDialog`), Change input device..., Settings..., Quit.

### `cpp/src/deviceselector.h/cpp` — `DeviceSelectorDialog`

Filters `/dev/input/event*` to show only devices exposing `KEY_VOLUMEUP`/`KEY_VOLUMEDOWN`.
`firstRun=true` shows a different window title ("first launch" variant).

### `cpp/src/firstrunwizard.h/cpp` — `FirstRunWizard`, `WelcomePage`, `DevicePage`, `AppPage`

`QWizard`-based first-run dialog shown when `Config::isFirstRun()` returns `true`.
- **WelcomePage** — welcome text + language selection (`QComboBox` with EN/PL)
- **DevicePage** — reuses evdev scan logic (same as `DeviceSelectorDialog`) to list compatible devices
- **AppPage** — embeds an `AppListWidget` (shared with `AppSelectorDialog`) to let the user pick the default audio application at first launch. Includes a "No default application" option and a Refresh button in case the target app wasn't running
- On accept: saves language, device, and selected app to `Config`; on reject: app exits.

### `cpp/src/dbusinterface.h/cpp` — `DbusInterface`

Exposes `org.keyboardvolumeapp.VolumeControl` on the D-Bus session bus (bus name `org.keyboardvolumeapp`, object path `/org/keyboardvolumeapp`).

Caches volume/mute/app state by listening to `VolumeController::volumeChanged` and `VolumeController::appsReady`; `App::initDbus()` wires `TrayApp::appChanged` to `DbusInterface::onActiveAppChanged()` so the tray drives active-app invalidation without `DbusInterface` having to depend on the GUI stack. D-Bus properties are `Volume`, `Muted`, `ActiveApp`, `Apps`, `VolumeStep`, `Profiles`, `Scenes`, `Sinks`, `ProgressEnabled`, and `AutoProfileSwitch`; setters delegate to `VolumeController`/`Config` async. `Sinks` is a `QVariantList` of `{name, description, is_default}` rebuilt on `sinksReady`. The `Volume` and `Muted` property writers route to absolute setters on `VolumeController` (`setVolume(app, target, vol_min, vol_max)` / `setMuted(app, muted)`) rather than relative delta/toggle calls — the cached values can be stale (startup, external pavucontrol changes), so an absolute set is the only way to honor the requested target. The global `Volume` property applies the default profile's `vol_min`/`vol_max` bounds. `ProgressEnabled` reads current `Config::osd()` to avoid stale cache after GUI settings changes.

D-Bus methods:
- `VolumeUp()`, `VolumeDown()`, `ToggleMute()`, `SetMute(bool)`, `ToggleDucking()`, `RefreshApps()` — bare methods target the default profile / `m_activeApp`, kept for backwards compat and script-friendly default-profile control. `SetMute` and the `Muted` property both drive an absolute mute state via `setMuted`.
- `VolumeUpProfile(QString id)`, `VolumeDownProfile(QString id)`, `ToggleMuteProfile(QString id)`, `SetMuteProfile(QString id, bool muted)`, `ToggleDuckingProfile(QString id)` — per-profile methods, route directly to the profile's app via `m_volumeCtrl`.
- `SetVolumeProfile(QString id, double vol)` — per-profile absolute volume setter. `vol` is `0.0..1.0` (clamped); unknown profile ids are silently a no-op. Used by `kv-ctl set volume X --profile id`.
- `ApplyScene(QString id)` — applies a configured audio scene through `VolumeController::applyScene` (posts `setAppSink` when `sink` set, before absolute volume/mute operations); unknown scene ids are a no-op.
- `SetAppSink(QString app, QString sink)` — ad-hoc per-app sink routing (empty args are no-ops).
- `ShowVolume()` — queries the current volume of `m_activeApp` via `VolumeController::queryVolume()` and emits `volumeChanged` → OSD displays without any value change.
- `ShowVolumeProfile(QString id)` — same as `ShowVolume()` but for the app in the named profile.

`Profiles` property is `QVariantList` of `QVariantMap` entries — `{id, name, app, apps, app_regex, modifiers (QStringList "ctrl"/"shift"), hotkeys ({volume_up, volume_down, mute, show}), ducking ({enabled, volume, hotkey}), sink?}`. Hotkey values are legacy ints for `EV_KEY` bindings or maps for scroll bindings. `reloadProfiles()` rebuilds the cache from `Config` and emits `profilesChanged(QVariantList)` only when the value actually changed; wired from `TrayApp::settingsChanged` in `App`. `kv-ctl` normalizes nested `QDBusArgument` arrays/maps before rendering list-valued properties; profile output preserves its original first six tab-separated columns and appends `apps=` / `regex=` identity fields.
`Scenes` property is `QVariantList` of `QVariantMap` entries — `{id, name, hotkey, targets ([{match, volume?, muted?, sink?}])}`. `hotkey` is a legacy int for `EV_KEY` bindings (0 = unassigned) or a map for scroll bindings, matching the profile hotkey wire format. Rebuilt and signaled by `reloadProfiles()` alongside `Profiles`.
`ProgressEnabled` patches `OsdConfig::progressEnabled` and emits `progressEnabledChanged`; `App::initDbus()` wires that signal to `OSDWindow::reloadStyles()` and `MprisClient::reload()` so `kv-ctl set progress-enabled ...` takes effect without opening Settings or restarting the app. `reloadProgressEnabled()` keeps the D-Bus signal/cache aligned when Settings changes the same field.
`AutoProfileSwitch` maps to `Config::autoProfileSwitch()` and emits `autoProfileSwitchChanged`; `App::initDbus()` wires that signal to `App::onAutoSwitchMaybeChanged()` so `kv-ctl set auto-profile-switch true|false` starts/stops `WindowTracker` at runtime without a restart. `reloadAutoProfileSwitch()` keeps the D-Bus cache aligned when the Settings checkbox changes.

### `cpp/src/kvctl.cpp`, `cpp/src/kvctlcommand.h/cpp` — `kv-ctl`

`kv-ctl` is a small CLI client for scripts and tiling WM keybinds. Commands:
- `kv-ctl up|down|mute [--profile id]` maps to bare D-Bus methods or `VolumeUpProfile` / `VolumeDownProfile` / `ToggleMuteProfile`.
- `kv-ctl mute on|off [--profile id]` maps to `SetMute(bool)` or `SetMuteProfile(id, bool)` for deterministic mute state from scripts. Accepts `on|true|1|yes` and `off|false|0|no`.
- `kv-ctl duck [--profile id]` maps to bare `ToggleDucking` or `ToggleDuckingProfile(id)`; without `--profile`, the daemon resolves the current default profile server-side.
- `kv-ctl show [--profile id]` maps to `ShowVolume()` or `ShowVolumeProfile(id)`; displays the OSD with the current volume without changing it.
- `kv-ctl scene ID` maps to `ApplyScene(ID)`.
- `kv-ctl refresh` maps to `RefreshApps`.
- `kv-ctl get volume|muted|active-app|apps|step|profiles|scenes|sinks|progress-enabled|auto-profile-switch` reads D-Bus properties through `org.freedesktop.DBus.Properties.Get`. `kv-ctl get sink` (singular) is rejected with a hint to use `sinks`.
- `kv-ctl set volume|muted|active-app|step|progress-enabled|auto-profile-switch VALUE` writes properties through `org.freedesktop.DBus.Properties.Set`; volume is given as `0..100` percent and mapped to `0.0..1.0`, while `progress-enabled` and `auto-profile-switch` accept `true|false`. The optional `--profile ID` flag is accepted only for `set volume` and routes through `SetVolumeProfile` instead of the daemon-wide property setter. (Per-profile mute uses `kv-ctl mute on|off --profile id` via `SetMute`/`SetMuteProfile`.)
- `kv-ctl set sink APP DEVICE` calls `SetAppSink` (4-arg form; `--profile` rejected in v1).

Exit codes: `0` success, `1` usage, `2` daemon unavailable, `3` D-Bus error, `4` invalid value. Parser logic lives in `kvctlcommand` so it can be unit-tested without a session bus.

### `cpp/src/mprisinterface.h/cpp` — `MprisRootAdaptor`, `MprisPlayerAdaptor`

`QDBusAbstractAdaptor` subclasses providing MPRIS v2 compliance (bus name `org.mpris.MediaPlayer2.keyboardvolumeapp`, object path `/org/mpris/MediaPlayer2`).

- **`MprisRootAdaptor`** — `org.mpris.MediaPlayer2`: `Identity`="Keyboard Volume App", `CanQuit`=true, `Quit` → `qApp->quit()`.
- **`MprisPlayerAdaptor`** — `org.mpris.MediaPlayer2.Player`: `Volume` (R/W, delegates to `DbusInterface`), `PlaybackStatus`="Stopped", `CanControl`=true, `Metadata` with `xesam:title`=active app name. Play/Pause/Next/Previous are no-ops.

**Registration is controlled by `OsdConfig::exposeMpris` (default `false`).** The adaptors and their parent `QObject` are always created in `App::initDbus()`, but the D-Bus object and service are only registered when `exposeMpris` is `true`. `App::registerMprisEndpoint()` / `App::unregisterMprisEndpoint()` handle the toggle; `App::onMprisExposureChanged()` is wired to `TrayApp::settingsChanged` for live enable/disable without restart. The setting is exposed in Settings → Playback progress as a checkbox. This default-off behaviour prevents false-positive detection by apps like discord-music-presence that expect a fully compliant MPRIS player.

Enables integration with KDE Connect, Plasma widgets, and other MPRIS-aware tools when opted in.

Settings dialog with live OSD position and color preview, a **Playback progress** section, and a **Profiles** section. Playback progress controls patch `OsdConfig` through `Config::setOsd()`: `progressEnabled` checkbox, `progressInteractive` checkbox, `progressPollMs` spinbox (`200..2000`), `progressLabelMode` combo (`app` / `track` / `both`), comma-separated `trackedPlayers`, and `mediaKeysOsdMode` combo (`off` / `action` / `full`). `TrayApp::settingsChanged` is wired to `OSDWindow::reloadStyles()` and `MprisClient::reload()`, so enabling progress in the GUI refreshes the current active track immediately.

Profiles use a `QTableWidget` (`Name | App | Modifiers | VolUp | VolDown | Mute | Ducking`) with Add / Edit / Remove / Set as default buttons. The default profile is row 0 and rendered with a `(default)` suffix; Remove is disabled when only one profile remains. `saveAndAccept()` calls `Config::setProfiles(...)`; the existing `settingsChanged` signal triggers `App::onHotkeysMaybeChanged` which restarts `InputHandler` with the new profile set.

`HotkeyCapture` stops `InputHandler` during capture (releases the grabbed device) and restarts it after. Right-clicking a `HotkeyCapture` button opens a context menu with **Unassign** (`settings.hotkey.unassign`) that resets its binding to `HotkeyBinding{}` (unassigned).

`HotkeyCapture::keyDisplayName(const HotkeyBinding&)` converts a binding to a user-facing string (used in both button labels and the profiles table). Includes `<libevdev/libevdev.h>` in `settingsdialog.cpp` (no header change needed). Three-level fallback for `EV_KEY` bindings:
1. **Friendly-name map** (~95 entries, Title Case) — media keys, F1–F24, special/editing keys, arrows, modifiers, numpad, app-launch keys. Format: `"Volume Up (115)"`.
2. **libevdev symbolic name** — `libevdev_event_code_get_name(EV_KEY, code)`, strip the 4-char `"KEY_"` prefix. Format: `"Q (16)"`, `"F13 (183)"`.
3. **Generic fallback** — `"Key (N)"` for codes unknown to libevdev.
`EV_REL` bindings display as `"Wheel Up"` / `"Wheel Down"` / `"Wheel Right"` / `"Wheel Left"` (or generic `"REL N ±1"`) — unchanged. Unassigned bindings display as `"-"` — unchanged.

**`KeyCaptureDialog`** has two parallel capture paths:
- evdev thread (`KeyCaptureThread`) — catches media/Consumer-Control keys
- Qt `keyPressEvent` + `nativeScanCode()` — catches regular keyboard keys (evdev code = X11 keycode − 8)

### `cpp/src/profileeditdialog.h/cpp` — `ProfileEditDialog`

Sub-dialog launched from the Settings → Profiles section to add or edit a single audio profile. Fields:
- `QLineEdit` — profile name
- `AppListWidget` — picker for the audio app (reused from tray/first-run wizard)
- 2× `QCheckBox` — Ctrl, Shift required modifiers
- 3× `HotkeyCapture` — VolUp / VolDown / Mute hotkey bindings (each is a `HotkeyBinding`, supports `EV_KEY` and `EV_REL`); right-click for **Unassign**
- Ducking controls — enable checkbox, other-apps volume slider/spinbox, and Focus Audio `HotkeyCapture` with the same right-click **Unassign** action
- 2× `QSpinBox` — per-profile **Volume limits** (`vol_min` / `vol_max`, both 0–100%, suffix `%`). Cross-clamped on edit so `vol_min <= vol_max` stays invariant as the user types. Defaults are `0` / `100` (no clamping).

`result()` builds a `Profile` from the widgets and preserves the original `id` when editing (a fresh Add gets the empty id and `Config::setProfiles()` slugifies/uniqueifies it).

An `auto_switch` checkbox (per-profile) controls whether the profile participates in auto-switching.

### `cpp/src/windowtracker.h/cpp` — `WindowTracker`

Runs in a dedicated `QThread`. On KDE Wayland it uses a KWin script to report the focused window's desktop ID; otherwise it uses the `zwlr_foreign_toplevel_management_unstable_v1` protocol where available, then XCB active-window polling. `focusedBinaryChanged(QString)` drives sticky profile and audio-target matching in `App`.

KWin versions that allocate script IDs from the current script count can return an ID whose D-Bus object path is already occupied. Before invoking `run()`, the tracker compares the returned path against the pre-load introspection snapshot. It unloads only its own collided script and holds bounded inert reservations until it finds a free path. A per-instance token must be returned by the script as a startup handshake; focus reports also carry the token so stale scripts cannot redirect a new instance. Failure or timeout cleans up owned scripts, reports an error, and tries the next available backend. The reservation is a workaround, not an atomic allocation API: concurrent third-party KWin script loading can still race the pre-load snapshot; the handshake prevents accepting an unconfirmed tracker.

Each instance uses a unique plugin name, and removes its own tracker before its reservations. An abruptly terminated process can leave stale inert or tracker scripts until KWin is restarted; tokens prevent those scripts from controlling a later instance. `stop()` sets the atomic running flag before waiting on the tracker thread. XCB fallback can only see X11/XWayland windows, not native Wayland windows.

`test_windowtracker` uses a private D-Bus session and a fake KWin with occupied object paths, repeated collisions, bounded attempts, forged tokens, missing handshake and cleanup checks. For an opt-in live KDE focus check, build `kwin_tracker_live` and run it in the desktop session, then focus Strawberry and LiMusic; it uses a separate D-Bus service and does not grab input devices.

The optional `focus_updates_active_app` mode also mirrors the sticky focus target
to the tray and D-Bus without changing the stored default profile. A separate
silent asynchronous volume query updates D-Bus volume/mute without opening OSD;
D-Bus operations use the focused target profile. Disabling the mode restores the
manual selection.


### `cpp/src/i18n.h/cpp`

Static string tables for `en` and `pl`. `tr(key)` falls back to English if a key is missing in the current language.

### `cpp/src/waylandstate.h`

Declares the global boolean `g_nativeWayland` (`extern bool g_nativeWayland;`). It is initialized in `main()` before `QApplication` construction and is read-only thereafter. If `true`, the OSD uses native Wayland layer-shell for positioning; if `false`, it falls back to X11/XWayland window positioning via `move()` / `QWindow::setPosition()`.

---

## Signal Flow

```
Keyboard keypress (evdev)
    └─► InputHandler::run() [QThread]
            ├─ modifier key (Ctrl/Shift L/R) → update m_heldModifiers; forward to uinput
            ├─ hotkey → resolveProfileHotkey(binding, normalizeHeldModifiers(held), profiles)
            │           ├─ matched → emit volume_up/down/mute/ducking_toggle(profileId); swallow
            │           └─ no match → forward to uinput (don't block typing)
            └─ other keys → UInput re-injection

volume_up/volume_down(profileId)
    └─► App::changeVolume(profileId, direction)
            └─► effectiveApp(profileId) — return m_autoActiveApp when auto-switch active
            └─► (fallback) findProfile(profileId) → Profile.app
            └─► VolumeController::changeVolume(app, delta) [async → PaWorker]
                    └─► emit volumeChanged(app, newVol, muted)
                            ├─► OSDWindow::showVolume(app, vol, muted)
                            └─► DbusInterface (cache update → D-Bus signals)

volume_mute(profileId)
    └─► App::onMute(profileId)
            └─► findProfile(profileId) → Profile.app
            └─► VolumeController::toggleMute(app) [async → PaWorker]
                    └─► emit volumeChanged(app, vol, muted=true/false)

ducking_toggle(profileId)
    └─► App::onDuckingToggle(profileId)
            └─► findProfile(profileId) → Profile.app + DuckingConfig
            └─► VolumeController::toggleDucking(app, ducking.volume / 100.0)

D-Bus external call (e.g. qdbus or kv-ctl)
    └─► DbusInterface::VolumeUp/Down/ToggleMute
            └─► VolumeController::changeVolume/toggleMute [async → PaWorker]
                    └─► (same cache update + D-Bus property notification)

MPRIS external call
    └─► MprisPlayerAdaptor::setVolume() / MprisRootAdaptor::Quit()
            └─► DbusInterface / qApp->quit()

Window focus change (X11/XWayland)
    └─► WindowTracker::run() [QThread — 500ms poll]
            ├─ _NET_ACTIVE_WINDOW → window PID via _NET_WM_PID
            ├─ /proc/PID/comm → binary name
            └─► emit focusedBinaryChanged(binary)
                    └─► App::onFocusedBinaryChanged(binary)
                            ├─ matchBinaryToApp(binary) → PipeWire app name
                            ├─ Config::findProfileByApp(app) → auto_switch profile
                            └─► effectiveApp() overrides volume target until focus changes

OSD media control button click
    └─► OSDWindow emits playPauseRequested() / nextRequested() / previousRequested()
            └─► MprisClient::playPause() / next() / previous() [main thread]
                    ├─ playPause → async D-Bus call PlayPause() to active player
                    ├─ next     → async D-Bus call Next() (no-op if !canGoNext)
                    └─ previous → async D-Bus call Previous() (or setPosition(0) fallback)

MprisClient::playbackStatusChanged(status)
    └─► OSDWindow::updatePlaybackStatus(status) — switches ⏵/⏸ glyph on play-pause button
```

---

## Threading Model

| Thread | Type | Purpose |
|---|---|---|---|
| Main | Qt event loop | UI, signals, OSD updates, D-Bus dispatch |
| `InputHandler` | `QThread` | evdev polling with `epoll()` (50ms timeout) |
| `KeyCaptureThread` | `QThread` | One-shot key capture for hotkey rebinding |
| `WindowTracker` | `QThread` | Wayland foreign-toplevel events or XCB active-window polling for auto-profile switching |
| `PaWorker` | `QThread` (via `moveToThread`) | All PulseAudio/libpipewire operations |

D-Bus calls arrive on the main thread and are forwarded to `VolumeController` (which posts to `PaWorker`). `DbusInterface` property reads are served from main-thread caches — no blocking.

---

## D-Bus / MPRIS — `dbus-send` recipes

`kv-ctl` is the recommended client. When debugging without a `kv-ctl` build, or scripting on systems that do not ship `qdbus` (Qt6 makes it an optional package on several distros), use `dbus-send`. End-user `qdbus` examples live in [`docs/en/remote-control.md`](docs/en/remote-control.md) and [`docs/pl/remote-control.md`](docs/pl/remote-control.md).

```bash
# Bump volume / mute on the default profile
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.VolumeUp
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.VolumeDown
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.ToggleMute
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.SetMute boolean:true

# Properties — Set (typed!) and Get
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Set \
  string:org.keyboardvolumeapp.VolumeControl string:Volume variant:double:0.5
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Set \
  string:org.keyboardvolumeapp.VolumeControl string:Muted variant:boolean:true
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Set \
  string:org.keyboardvolumeapp.VolumeControl string:ActiveApp variant:string:"Firefox"
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Set \
  string:org.keyboardvolumeapp.VolumeControl string:VolumeStep variant:int32:10
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Get \
  string:org.keyboardvolumeapp.VolumeControl string:Volume
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.freedesktop.DBus.Properties.Get \
  string:org.keyboardvolumeapp.VolumeControl string:Apps

# Per-profile and scenes
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.SetVolumeProfile \
  string:firefox-ctrl double:0.35
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.SetMuteProfile \
  string:firefox-ctrl boolean:true
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.ApplyScene \
  string:meeting

# Refresh app list
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.RefreshApps

# Media controls (relayed to active MPRIS player)
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.MediaPlayPause
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.MediaNext
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.MediaPrevious
dbus-send --session --dest=org.keyboardvolumeapp --type=method_call --print-reply \
  /org/keyboardvolumeapp org.keyboardvolumeapp.VolumeControl.MediaStop
```

`dbus-send` requires explicit `variant:<type>:` for property writes; missing the variant wrapper or the wrong inner type returns `org.freedesktop.DBus.Error.InvalidArgs` from the property setter. The MPRIS endpoint follows the same recipes against bus name `org.mpris.MediaPlayer2.keyboardvolumeapp` and path `/org/mpris/MediaPlayer2`, but is registered only when `OsdConfig::exposeMpris == true`.

---

### `pkg/arch/` — Arch Linux packaging

**AUR (`PKGBUILD` / `keyboard-volume-app-git`):**
https://aur.archlinux.org/packages/keyboard-volume-app-git

The AUR package builds from the upstream `main` branch via `git clone`. The GitHub source tree keeps `pkg/arch/PKGBUILD` and `pkg/arch/.SRCINFO` as the source-controlled publishing files; regenerate `.SRCINFO` whenever `PKGBUILD` changes. The AUR git repository should contain only those publishing files (`PKGBUILD`, `.SRCINFO`, and any future required patch/install files), not the full upstream source tree.

- `pkgver()` uses `git describe --tags --long` to generate a version like `r0.2.0.24.gc2cd813` (strips a leading `v` or legacy `cpp-rewrite-v` prefix)
- `depends`: `qt6-base libevdev libpulse libpipewire taglib pipewire layer-shell-qt`
- `makedepends`: `cmake gcc pkg-config git wayland layer-shell-qt`
- CMake Release build with `BUILD_TESTING=OFF` and `DESTDIR` install
- Installs: binary → `/usr/bin/`, `.desktop` → `/usr/share/applications/`, icon → `/usr/share/pixmaps/`, systemd user service → `/usr/lib/systemd/user/`

**GitHub Release (`PKGBUILD.stable` / `keyboard-volume-app`):** tagged `.pkg.tar.zst`
assets are built by `pkg/arch/build-release-package.sh` (used from
`.github/workflows/release.yml`). The Arch container installs Git before
checkout so the package script can archive the tagged commit from a real Git
repository. It archives the release tag, fills `pkgver` /
`sha256sums`, and runs `makepkg`. The stable PKGBUILD disables the separate
debug package, and the script requires exactly one expected package before
copying it to the output directory. Conflicts with `keyboard-volume-app-git`.

Local validation from the project checkout:

```bash
cd pkg/arch
rm -rf src pkg *.pkg.tar.*
makepkg -Cfs
namcap PKGBUILD
namcap keyboard-volume-app-git-*.pkg.tar.zst
```

AUR publishing / update workflow:

```bash
cd pkg/arch
makepkg --printsrcinfo > .SRCINFO

git clone ssh://aur@aur.archlinux.org/keyboard-volume-app-git.git /tmp/keyboard-volume-app-git-aur
cp PKGBUILD .SRCINFO /tmp/keyboard-volume-app-git-aur/
cd /tmp/keyboard-volume-app-git-aur
git add PKGBUILD .SRCINFO
git commit -m "Update package"
git push origin master
```

AUR accepts pushes to `master`; do not push the whole upstream repository there. If there is no functional package change and only docs changed upstream, no AUR update is needed.

**Distribution files installed by CMake:**
- `resources/keyboard-volume-app.desktop` — clean `.desktop` without hardcoded paths; tracked in git (the root-level `keyboard-volume-app.desktop` with dev paths remains gitignored)
- `resources/icon.png` — installed to both `share/keyboard-volume-app/` (legacy) and `share/pixmaps/keyboard-volume-app.png` (DE icon lookup)
- `deploy/keyboard-volume-app.service` — systemd user service for non-KDE/WM autostart; installed system-wide to `/usr/lib/systemd/user/`, while `$HOME/.config/systemd/user/` is only for manual per-user copies

---

## Development Workflow

### Build

```bash
cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
cmake --build cpp/build -j$(nproc)
```

### Run

```bash
cpp/build/keyboard-volume-app
```

User must be in the `input` group for evdev access:
```bash
sudo usermod -aG input $USER
# log out and back in
```

### Git Workflow

See **Git Workflow (mandatory)** and **Branch hygiene** in `AGENTS.md` — that file is the canonical source for branch naming, PR rules, force-push policy, and risk/rollback notes.

### Adding a Translation Key

1. Add the key + English string to the `_en` map in `cpp/src/i18n.cpp`
2. Add the Polish translation to the `_pl` map
3. Use `tr("your.key")` in the UI code

### Adding a Config Field

1. Add the field with its default to the merge logic in `Config::load()` in `cpp/src/config.cpp`
2. Add a typed getter/setter pair in `cpp/src/config.h`; setter calls `save()`

For breaking schema changes (new structured field replacing legacy keys), follow the **profiles** pattern: synthesize the new shape from legacy keys in `Config::load()`, write it back via `saveUnlocked()`, and keep legacy keys mirrored on every write for one release cycle so existing D-Bus/MPRIS callers don't break.

For additive structured config like `scenes`, add defaults through `defaultJson()`, typed accessors, sanitizing JSON conversion helpers, D-Bus property exposure, CLI parser coverage, and Config round-trip tests. Do not migrate or mirror unless replacing an existing field.

### OSD Styling

OSD background is not set via stylesheet (Qt skips it for translucent top-level windows). Background is drawn in `OSDWindow::paintEvent()` using `QPainter::drawRoundedRect()`.

---

## Branch Layout

| Branch | Purpose |
|---|---|
| `main` | Primary C++/Qt6 implementation |
| `python-legacy` | Archived Python/PyQt6 implementation |
| `python-last` | Tag pointing to last Python `main` commit |
| `cpp-rewrite` | Preserved migration branch, inactive for new changes |

---

## Tests

Unit tests are in `cpp/tests/`, integrated with CTest:
- `test_config` — load/save regressions (merge, corrupt-file recovery, read/backup failure write protection, atomic save failure, thread-safety, profile migration / round-trip / mirror / ducking / scroll hotkeys / show hotkey / id uniqueification / per-profile vol_min and vol_max, legacy label-mode migration, custom-label defaults)
- `test_i18n` — 7 tests (lookup, fallback)
- `test_aboutdialog` — 3 offscreen GUI tests (EN/PL content, author/project links, version, close action, and byte-identical embedded GPL text)
- `test_kvctlcommand` — 10 tests (subcommand parser, profile option, get/set fields, per-profile set volume, show command, invalid input)
- `test_pwutils` — PipeWire client filtering/ownership plus raw, mixer-visible, and effective volume regressions
- `test_pwerrors` — PipeWire object-local versus fatal connection error handling
- `test_appmatcher` — 11 tests (focused-window → AudioApp lookup, including empty-field regression)
- `test_volumecontroller` — smoke tests run with private, unreachable PulseAudio and PipeWire sockets, including when the binary is invoked directly. A private D-Bus session alone does not isolate audio.
- `test_paworker` — 7 deterministic `PaWorker` unit tests with a fake `IPaBackend` (exponential reconnect backoff and reset, offline parking and ordered pending replay, rejected move / stream-restore persistence retries, mute-only pending pass, per-profile `[volMin, volMax]` clamping across all 4 fallback paths, pipewire-pulse stream-restore parking, and ducking snapshot/restore across context loss + reconnect)
- `test_app` — 6 headless `App` coordinator wiring tests on a private D-Bus session (InputHandler → VolumeController per-profile routing, Follow Focus limits/sink-guard/tray+D-Bus mirror, hotkey reload, media-key OSD modes, live MPRIS expose/unexpose + cleanup, D-Bus `ProgressEnabled`)
- `test_inputhandler` — API and capability tests (API, evdev device listing, modifier normalize, `resolveProfile` / ducking action / scroll binding / show volume action specificity). Run `cpp/build/tests/test_inputhandler --gtest_filter='CaptureGrab.*'` to exercise the capture handoff with simulated evdev clients, without sleeps, hardware or uinput
- `test_mprisclient` — 15 tests (MPRIS player detection, metadata and track-id changes, seek forwarding, reload behavior, instance suffix matching, priority, polling guards, `mpris:artUrl` / `xesam:album` parsing, `albumArtChanged` empty-on-disconnect)
- `test_osdwindow` — OSD progress-row, label-preset, album-art, and mouse-drag regressions (including all eight resize grips across three height modes, scale persistence, edge anchoring, clamp, hide timer, repaint reuse, font stability, event coalescing, release/cancel handling, and seek/media-button interaction)
- `test_osdwindow_wayland` — optional production layer-shell regression, built when LayerShellQt is available. Normal headless runs skip its compositor case. On a compositor advertising `zwlr_layer_shell_v1`, opt in with `QT_QPA_PLATFORM=wayland KVA_TEST_NATIVE_WAYLAND=1 cpp/build/tests/test_osdwindow_wayland`. It creates only an isolated OSD with temporary configuration and checks the fullscreen drag overlay (`m_dragOverlayActive`), early release before the overlay is ready, click and release with stale coordinates after it is ready, panel moves with a locked grab point, release restoring LayerShellQt margins, cancellation on hide without re-showing, volume and media refreshes during a drag, and seek/media-button interaction after drag. Add `WAYLAND_DEBUG=client` when verifying that the post-release margin path still reaches `wl_surface.commit`.
- `test_osdlabelformat` — 9 tests (token substitution, leading/trailing/middle separator trimming, unknown tokens preserved, multi-occurrence, internal whitespace preservation, all-empty)
- `test_windowtracker` — private-D-Bus KWin focus startup/collisions/cleanup plus Hyprland/Niri/Sway IPC parser and live UNIX-socket tests
- `test_dbusinterface` — 6 tests (Volume/Muted property writers route to absolute `setVolume`/`setMuted` instead of relative delta/toggle, clamping, no-op when no active app, `ToggleMute()` method still toggles)
- `test_tray_dbus` — private D-Bus session and offscreen tray menu: manual selection, Follow Focus display override, app-name validation and menu refresh. Requires `dbus-run-session`.
- `test_inputstartup` (opt-in) — runs the production input thread and real `epoll` with pipe-backed evdev/uinput wrappers inside a private user/mount namespace. No physical nodes or desktop-visible uinput devices are opened. Covers prepare-before-grab, pre-grab backlog, normal forwarding/hotkey swallowing, passive sibling modifiers, held-key handoff, stop during preparation, overlapping discovery periods, LED descriptor reuse/moves/cancellation, desktop LED output with physical feedback, read-only fallback, and mirror/poll setup failures. Requires Linux with unprivileged user namespaces and `unshare`.
- `integration_pipewire_visible_volume` (opt-in) — starts private PipeWire, pipewire-pulse, WirePlumber, D-Bus, null sinks, and silent streams in a temporary XDG tree. It also checks that the directly invoked volume-controller smoke test cannot change a stream on an inherited audio server. The fixture waits for the core before launching its session manager and declares null sinks in the core configuration. It verifies clean shutdown and persistent PipeWire connection reuse plus `pw-cli enum-params ... Props`, `wpctl get-volume`, and `pactl` after relative/absolute writes, scene apply, refresh, routing, inactive stream-restore replay, pending apply, per-channel duck/restore, and a pipewire-pulse reconnect. The desktop session, live streams, and user config are inaccessible to the test processes.

Run locally: `cd cpp/build && ctest -E test_mprisclient --output-on-failure` and `cd cpp/build && dbus-run-session -- ctest -R test_mprisclient --output-on-failure`.

Enable the isolated startup handoff regression with
`-DENABLE_INPUT_STARTUP_TESTS=ON`, build normally, then run
`ctest --test-dir cpp/build -R test_inputstartup --output-on-failure`.
The fake backend verifies ordering and forwarding, not compositor discovery
or physical mouse/keyboard responsiveness. Never invoke its binary directly
against the desktop's `/dev/input`.

Run the isolated PipeWire regression with `-DENABLE_PIPEWIRE_INTEGRATION_TESTS=ON`, then `ctest --test-dir cpp/build -R integration_pipewire_visible_volume --output-on-failure`. Its key invariant after every application volume write is `Props:volume == 1.0`, with the intended user-visible value cubed in `Props:channelVolumes` and independently confirmed through `wpctl` and PulseAudio.

GitHub Actions CI is enabled in `.github/workflows/ci.yml` for PRs and pushes to
`main`. It builds and runs CTest in both Debug and Release, and checks
`clang-format` only for changed C++ files under `cpp/src` and `cpp/tests`.
The CI workflow is path-filtered: docs-only changes such as Markdown updates do
not run CI, while changes under `cpp/`, `pkg/`, `deploy/`, `resources/`, CMake
files, `.github/workflows/ci.yml`, or `.clang-tidy` do.
On Release builds it also runs CPack (`DEB`/`RPM`) and uploads the packages as
workflow artifacts.

Tagged releases use `.github/workflows/release.yml` (`on.push.tags: v*`). That
workflow builds the CPack `.deb` on Ubuntu. Both CI and release call
`rpm.yml` to build against Fedora 45 libraries and install the RPM in a clean
Fedora container before upload. This keeps the TagLib ABI aligned with the target.
The release workflow also builds an Arch `.pkg.tar.zst` in
an `archlinux:base-devel` container, writes combined `SHA256SUMS.txt`, and
publishes a GitHub Release whose body is the matching section of `CHANGELOG.md`
(no auto-generated PR dump). Project version comes from
`project(... VERSION ...)` in `cpp/CMakeLists.txt` (injected as `APP_VERSION` /
`CPACK_PACKAGE_VERSION`). For a local candidate pass `-DKVA_VERSION=0.3.2~rc3`
to CMake. The Arch recipe passes its own pkgver (e.g. `0.3.2rc3`).
`clang-tidy` runs in CI as a blocking check ("Clang-Tidy changed C++ files") on
changed `.cpp`/`.cc`/`.cxx` files under `cpp/src` and `cpp/tests`, with
`WarningsAsErrors: "*"` configured in `.clang-tidy` at the repo root. When
`.clang-tidy` or a C++ header changes, that job analyzes the configured translation
units so the configuration and changed headers are checked throughout the tree.
CI enables the optional input
startup and PipeWire helper targets for analysis. The native Wayland OSD test is
reported as skipped when LayerShellQt is unavailable on the runner.

To run clang-tidy locally on changed files (requires a Debug build with
`compile_commands.json`):

```bash
# 1. Configure with compile_commands.json (only needed once / after CMake changes)
cmake -S cpp -B cpp/build-tidy -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++

# 2. Run on a specific file
clang-tidy -p cpp/build-tidy cpp/src/config.cpp

# 3. Run on all changed files vs main
git diff --name-only --diff-filter=ACMR origin/main...HEAD \
  | grep -E '^cpp/(src|tests)/.*\.(cpp|cc|cxx)$' \
  | xargs -r clang-tidy -p cpp/build-tidy
```

`Claude Code Review` is currently temporarily disabled via `if: false` in
`.github/workflows/claude-code-review.yml`.

`.github/workflows/security.yml` runs dependency review for pull requests and
scans the full Git history for exposed secrets on pull requests, pushes to
`main`, a weekly schedule, and manual dispatch. Pull-request runs use
implementation-path filters, so documentation-only PRs skip the scan;
the push to `main` and weekly runs still scan the full history. Workflow actions
are pinned to full commit SHAs, permissions default to none (or read-only in
the security workflow), and the Claude/OpenCode comment commands only accept
requests from repository owners, members, or collaborators.

`.github/dependabot.yml` checks GitHub Actions daily and opens version-update
pull requests against `main`. Dependabot recognizes the full-SHA action pins
and their same-line version comments, so update pull requests preserve both.

`.github/workflows/dependabot-auto-merge.yml` squash-merges eligible Dependabot
pull requests after `Security checks` succeeds. Before merging, it verifies the
Dependabot author and same-repository head, the exact head and current base SHAs,
successful dependency-review and secret-scan jobs, every other registered check
or commit status, and GitHub's conflict-free `clean` merge state. A daily sweep
and manual dispatch recover pull requests whose completion event was missed; a
stale security run never authorizes a merge after `main` advances. The current
base SHA comes directly from the `main` Git ref rather than eventually-consistent
pull-request metadata, is checked again immediately before merge, and only one PR
is merged per workflow run. The workflow does not check out or execute
pull-request code.

---

## Key Conventions

- **No global master volume changes** — all volume operations target a specific app's sink input
- **Evdev hotkey bindings** in config/hotkeys, not Qt key codes. Legacy integer values are `EV_KEY` codes; scroll is stored as `EV_REL` binding objects. Conversion from X11 keys: evdev = X11 keycode − 8
- **Config saves on every setter** — no explicit "save all" step needed
- **All PA/PipeWire operations on PaWorker thread** — never block the Qt event loop with libpulse or libpipewire calls
- **PA reconnect is part of the audio contract** — on context failure/termination, reconnect in `PaWorker` with backoff; do not lose pending volume/mute or the configured `selected_app`.
- **All hotkey devices grabbed exclusively** — siblings of the primary device AND every other device advertising the configured hotkey bindings; non-hotkey events re-injected via uinput so typing/scrolling is unaffected
- **No PipeWire subprocess fallback** — idle-app lookup and PW-node fallback use libpipewire directly, so `pw-dump`/`pw-cli` do not need to be in `PATH`
- **Wayland position workaround** — after every `widget.show()` that positions the OSD, also call `QWindow::setPosition()` on `windowHandle()`
- **Dialog centering on multi-monitor** — use `centerDialogOnScreenAt(window, QCursor::pos())` from `screenutils.h` before `exec()` for parentless dialogs. Never use event filters, QTimer hacks, or `Qt::Dialog` flag changes for positioning.
- **Icon embedded as Qt resource** — loaded via `:/icon.png` from `resources.qrc`; no external file needed at runtime
- **Two-phase App init** — constructor creates only `Config`; `init()` creates the rest after optional first-run wizard
- **`QDBusConnection::sessionBus()` returns by value** in Qt6 (not by reference as in Qt5) — use `auto bus = ...` not `auto &bus`
- **`ExportAdaptors` flag required** when registering objects that have `QDBusAbstractAdaptor` children (like the MPRIS endpoint). Without it, adaptor interfaces are not exported
- **Profiles are the source of truth** for hotkey → app mapping. Legacy `selected_app` and top-level `hotkeys` are deprecated mirrors of `profiles[0]`, kept in sync on every write for one release cycle of backwards compat (D-Bus/MPRIS callers reading the old fields keep working).
- **Scenes are additive mixer presets** — they do not change the active app/profile, and applying one only posts absolute per-app volume/mute operations to the existing audio worker.
- **Modifiers tracked across independent keyboards** — modifier keys on separate keyboards without configured hotkeys are observed passively (read-only, no `EVIOCGRAB` or uinput) and tracked per device so disconnecting one keyboard does not clear modifiers held on another.

## Docsify site

The GitHub Pages site uses Docsify to render the repository Markdown at runtime.
The workflow `.github/workflows/docsify-pages.yml` publishes on relevant changes
to `main` and can also be run manually. GitHub Pages must use GitHub Actions as
its source. `.github/workflows/docsify-check.yml` builds the site and runs
`.github/scripts/check-docs-links.py` (relative-link check) on pull requests that
touch docs or `docsify/`.

Files in `docsify/`:

- `index.html` — page shell (header, backdrop, TOC container) and CDN scripts.
- `app.js` — `$docsify` configuration and the UI plugin: theme selector, mobile
  navigation (backdrop, `Esc`, `inert` on the hidden sidebar), EN/PL language
  detection from the route (sets `<html lang>`, header labels and the language
  switch), collapsible sidebar groups, code-block toolbar with a copy button,
  edit-on-GitHub link, previous/next pager and the on-page table of contents.
  A `beforeEach` hook rewrites GitHub-style `page.md#anchor` links to Docsify's
  `page.md?id=anchor`, so Markdown stays valid on both GitHub and the site.
  It also exposes `window.KVA` (`lang()`, `go(hash)`, `setTheme()`,
  `counterpartRoute()`) for the scripts below. Docsify re-renders the sidebar on
  every route change, so sidebar group state is kept in JS and re-applied.
- `effects.js` — motion and reading aids, registered as an extra Docsify plugin
  (scripts load in the order `app.js`, `effects.js`, `palette.js`, `resize.js`,
  then Docsify):
  page transitions through the View Transitions API (`html.vt-active` names the
  fixed header/sidebar/TOC so only the article animates; the transition callback
  waits for `doneEach`), a keyframe fallback (`html.page-enter`, also used on first
  load and when `?no-vt` is in the URL), route and reading progress bars,
  back-to-top button, TOC scrollspy with a sliding indicator, callouts and the
  theme switch. The theme switch (`KVA.changeTheme`) cross-fades two viewport
  snapshots through a view transition (`html.vt-theme`); do not animate colours
  on every element instead, that drops frames on long pages (thousands of nodes).
  Without the API, or with reduced motion, the theme changes instantly.
- `palette.js` — command palette (`Ctrl/Cmd+K` or `/`) built on a native
  `<dialog>`. It searches sidebar pages, section headings and body text from the
  `docsify.search.index` entry in `localStorage` (built by Docsify's search plugin,
  so keep that plugin), ignores diacritics, and also offers theme/language/GitHub
  actions and recently opened pages (`kva-docs-recent`). The palette replaces the
  plugin's sidebar search box, which is hidden with CSS (`.sidebar .search`) but
  must stay in the plugin configuration because it builds the index.
- `resize.js` — user-adjustable sidebar (200-480 px) and TOC (160-420 px) widths.
  Thin `role="separator"` handles drag with the pointer, move with the arrow keys
  (`Shift` = larger step), jump with `Home`/`End`, and reset on double-click or
  `Enter`. Widths are stored in `localStorage` (`kva-docs-sidebar-width`,
  `kva-docs-toc-width`), applied as the `--sidebar-width` / `--toc-width` CSS
  variables and clamped so the article keeps at least 600 px. Mobile ignores the
  preference (fixed 280 px off-canvas sidebar, no handles).
- `theme.css` — layout and the light/dark/OLED themes layered on Docsify's
  `vue.css`, including Prism token colors (`--tok-*` variables). Docsify's search
  plugin and `vue.css` override some sidebar paddings, so sidebar spacing is set on
  `.sidebar .search`; the page-TOC wraps long headings (`<wbr>` after `/`).
- `motion.css` — motion tokens (`--ease-out`, `--dur-*`), micro-interactions,
  skeleton, progress bars, callout and palette styling. Every animation lives in
  `@media (prefers-reduced-motion: no-preference)`; animate only `transform` and
  `opacity` (the sidebar group collapse is the one `grid-template-rows` exception).
- `_sidebar.md` — navigation; keep it in sync when adding or renaming guides.
- `_404.md` — bilingual not-found page (`notFoundPage: true`).

`build-docsify.sh` copies these files plus the Markdown sources and
`resources/icon.png` (favicon) into the output directory and replaces the
`?v=dev` query on the local assets with the current commit SHA, so no manual
cache-busting is needed. The theme selector supports light, dark and OLED modes;
it remembers the selection in browser local storage and defaults to the system
color scheme. The site loads pinned Docsify and Prism assets from jsDelivr, so
visitors need network access to that CDN. Prism language packs are loaded for
`bash`, `json` and `cpp`; add another pack to `index.html` when the docs start
using a new fence language. The TOC column is shown from 1381 px up; below that
the article uses the full width.

Callouts use GitHub's alert syntax (`> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`,
`[!WARNING]`, `[!CAUTION]` on the first line of a blockquote). GitHub renders them
natively and `effects.js` styles them on the site, so write them in the guides
instead of ad-hoc bold "Note:" paragraphs.

To preview the same assembled files locally:

```bash
.github/scripts/build-docsify.sh /tmp/keyboard-volume-docsify-site
python3 -m http.server --directory /tmp/keyboard-volume-docsify-site 8000
```

Open `http://localhost:8000/`. Use an empty output directory to avoid serving
stale files. The source Markdown remains usable directly on GitHub.
