# Changelog

The QML API (`import IslandShell`) is unstable until 1.0; breaking changes are
listed here.

## Unreleased

### Added
- `island-shell-run` logs every exit of the shell (status, signal, uptime)
  and the signals it gets itself, and sends the shell's output to the journal
  when not run from a terminal (`journalctl -t island-shell`).
- Google Calendar, synced both ways (settings window → Calendar → Google
  account): OAuth with your own Desktop app client (loopback and PKCE),
  the client and refresh token in the keyring (qtkeychain, Secret
  Service), events over Google's CalDAV endpoint into vdirs under
  `~/.local/share/island-shell/google/`. A switch per calendar
  (`[calendar] google_hidden`), `[calendar] google_interval`, Sync now,
  Disconnect. Read-only calendars take no edits. New `GoogleCalendar`
  singleton; new dependency `qtkeychain-qt6`.
- Editing and deleting calendar events in the settings window, with
  location and notes; for a recurring event, this occurrence or the whole
  series. `Calendar.updateEvent` and `Calendar.deleteEvent`; `addEvent`
  takes a location and description; event maps gain `recurrenceId`,
  `recurring` and `readOnly`, and collections `google`. New events' UIDs
  no longer end in `@island-shell`.
- Game mode (`islandctl gamemode on|off|toggle`, D-Bus `SetGameMode` and
  `GameMode`, a quick settings tile, `keybinds.game_mode`, the `GameMode`
  singleton): Hyprland's blur, shadows, glow and animations off and
  inactive windows opaque, the island's animations and media bars stopped,
  and the island's surface unmapped over fullscreen windows so Hyprland
  can scan them out directly. A gamepad icon next to the clock shows it.
  Turns on by itself while a fullscreen window matches `[game_mode]
  classes` (`auto = true`). `on`/`off` are idempotent, for launcher hooks
  (Lutris pre-launch and post-exit scripts).
- Network management in quick settings, in place of `nmtui` (the arrow on
  the network tile, or `islandctl quick network`, D-Bus
  `ShowQuickSettingsPage`): Ethernet devices with speed, address and an
  up/down switch; the Wi-Fi radio, visible networks and hidden ones; VPN
  profiles; an editor for any saved profile (name, autoconnect, Wi-Fi
  password, IPv4/IPv6 method, address, gateway, DNS; connect, disconnect,
  forget); the list of saved profiles and the computer name. `Network`
  gains `devices`, `connections`, `hostname` and the calls behind them.
- Media keys (`keybinds.media_*`, `islandctl media`) expand the island on
  the focused monitor with the player they acted on, for 4 s, and the
  matching button pulses. Not in fullscreen with `fullscreen = "hide"`.
- System tray (`islandctl tray`, a tile in quick settings, `keybinds.tray`):
  StatusNotifierItem icons of Discord, Steam, nm-applet and other apps,
  with their dbusmenu menus inside the island, as a list with the apps
  that want attention first. The island serves
  `org.kde.StatusNotifierWatcher` unless another program does (`Tray`,
  `TrayMenu`).
- The tray lives in the bubble beside the pill (`tray:apps`, below idle,
  so the clock stays): the icons of apps that want attention
  (NeedsAttention, or an unread count from the Unity LauncherEntry signal,
  as Electron apps send), else a tray glyph; a click opens the tray. An app
  that starts wanting attention expands the island briefly (`[tray]
  alerts`, `[priorities] tray`).
- The bubble widens to fit its `minimal` presentation.
- Live activities can be turned off as a whole: a tile in quick settings
  and `[live] enabled` (`Config.liveEnabled`, `LiveActivities.count`).
- Power modes (`[power_modes.<profile>]`, also in the settings window):
  each power profile can turn off Hyprland's animations, blur and shadows
  and the island's animations, and run commands. Power saver turns
  everything off and performance the blur and shadows by default; the
  island restores Hyprland's values when you leave the profile, when
  Hyprland reloads and when it quits.
- Search in the settings window (Ctrl+F): matches option names, hints,
  sections and pages, accents ignored; a result opens its page, scrolls to
  the option and highlights it.
- Calendar in the settings window (`islandctl settings calendar`): the
  month with its events, an event in detail, and a form for new events.
  Clicking an event in the expanded island opens it there.
- Timers from the launcher: `15 min`, `15'`, `90''`, `1 h`, `1h30`,
  `timer 5 pasta`. The pill counts down; a finished timer rings, expands
  the island and stays until dismissed (`Timers`). Its sound and volume
  are picked in the settings window (`[timer]`).
- Per-app volume in quick settings, under the output devices
  (`Audio.streams`, `AudioStream`, `setStreamVolume`, `setStreamMuted`).
- Pending updates in quick settings (checkupdates, plus paru or yay for the
  AUR); the button runs the upgrade in the terminal (`[updates]`, `Updates`).
  The package manager (paru, yay or pacman) is picked in the settings
  window (`[updates] manager`).
- Default apps page in the settings window, through xdg-mime
  (`DefaultApps`).
- Hide over fullscreen windows (`[island] fullscreen`), with an empty input
  region so the island never blocks the fullscreen window;
  `Activity.ambient`.
- Audio output and input device picker; microphone level and mute in quick
  settings; microphone mute OSD.
- Launcher modes: open windows, calculator (`=`, or automatic for math),
  commands (`>`), web search (`?`, `[launcher] search_url`), emoji (`:`).
- `LauncherSearch` in the public module.
- System gauges (CPU, GPU, VRAM, RAM, SSD) in the expanded view and a
  sustained-heat alert (`[system]`).
- Weather for `[weather] city` (Open-Meteo) with hourly forecast and a rain
  alert.
- Night light toggle (wlsunset) in quick settings.
- `islandctl screenshot` with a result activity (open, copy, edit, delete).
- Wallpaper picker (`islandctl wallpaper`), random wallpaper.
- `[wallpaper] backend` (awww, swww, hyprpaper, swaybg, waypaper or a
  command), `backend_args` and `pywal`, also in the settings window, which
  now has on/off switches. `Wallpapers.backend` and `Wallpapers.refresh()`.
- Calendar events from the launcher (`+ mañana 15:00 dentista`) and a form.
- Settings window (`islandctl settings`) that edits config.toml in place,
  keeping comments.
- Wi-Fi network list and connection, Bluetooth device list, discovery and
  pairing, laptop and peripheral batteries with low-battery alerts.
- `RoundedImage` in the public module: an Image clipped to rounded corners.
- `[launcher] search_engine` (DuckDuckGo, Google, Bing, Brave, Startpage,
  Ecosia, Kagi or a custom `search_url`), a selector in the settings window.
- Emoji from the launcher are typed into the focused window (with `wtype`)
  as well as copied.
- `Hyprland.exec()`, `focusWorkspace()` and `focusWindow()`, which work with
  both hyprland.conf and hyprland.lua.
- Live activities for browser downloads (`.part`, `.crdownload` in the
  downloads folder) and for the progress apps report over the Unity
  LauncherEntry signal (`[live]`); `island-dl URL` downloads with aria2c or
  curl showing its progress.
- `island-run CMD` and a zsh hook (`/usr/share/island-shell/island-shell.zsh`)
  that show terminal commands in the island: yay, make and the like while
  they run, anything else that took 30 s when it ends.
- An island expanded on a live activity collapses when the activity ends,
  instead of showing the idle view.
- `[priorities]`: change which activity takes the pill (e.g. live
  activities above the microphone indicator), and `[privacy]` microphone /
  camera / screen switches; both in the settings window.
- `[keybinds]`: island actions bound in Hyprland while the island runs,
  re-added after Hyprland reloads its config, and a Keybindings page in the
  settings window that records combinations. `Keybinds` in the public
  module.
- Media and volume keys: `islandctl media play-pause|next|previous` (on the
  player the island shows) and `islandctl volume up|down|+N|-N|N|mute|mic-mute`,
  with `[keybinds]` actions for each; volume binds repeat while held, media
  and volume binds work on the lock screen.

### Fixed
- Next and previous did nothing while a browser video was the newest
  player: they now go to another player that can skip (a playing one
  first), and the island switches to it (`Mpris.controlTarget`).
- Screenshots use grim and slurp directly instead of hyprshot. Without
  hyprshot installed, the first screenshot failed and every later one was
  refused as "already in progress".
- Privacy indicator no longer flickers and re-alerts while a voice chat
  toggles capture.
- Fuzzy search ranks literal matches first (`fire` → 🔥, not 🇮🇪).
- Bluetooth devices added after startup were never seen (the
  InterfacesAdded slot did not connect).
- Album art, screenshot and wallpaper thumbnails and notification images
  had square corners inside their rounded frames.
- An app's desktop actions in the launcher could squeeze its name to a few
  letters; only the actions that fit are shown now.
- Quick settings tiles overlapped the icon and the title with fonts that
  have tall line heights (Noto Sans).
- The settings window cut off "Screenshots & wallpaper" in its sidebar, and
  showed "&&" in that page's title.
- With a Lua Hyprland config (hyprland.lua) nothing launched: apps, web
  search, wallpapers, focusing windows and workspace dots used
  hyprland.conf dispatch syntax, which Lua configs reject. island-shell now
  falls back to `hl.dsp.*` when Hyprland asks for it.
- The launcher ranks apps by how often you open their windows, from any
  source, and with an empty query by the plain count (similar counts used
  to tie and fall back to alphabetical order).
- Only one modal is open at a time. Opening the wallpaper picker over quick
  settings and closing it uncovered quick settings again, so the next
  `islandctl quick` closed it instead of opening it.
- A maximized window counted as fullscreen and hid the island; only real
  fullscreen windows do now.
- The wallpaper picker only marked the current wallpaper when pywal had set
  it. It now asks the backend, so it follows awww, swww, hyprpaper, swaybg
  and changes made outside the island.

- Idle CPU use: 2–5% down to ~0. Something on the desktop opening and
  closing /dev/video0 every 3 s made the camera indicator scan every file
  descriptor of every process each time; probes (opened and closed again
  while nobody used the camera) no longer trigger a scan, and the scan uses
  plain readlinkat. The night light check reads the known wlsunset's
  /proc entry instead of all of /proc every 3 s.
- `SystemStats` samples every 2 s only while gauges are shown
  (`addViewer()`/`removeViewer()`), else temperatures every 10 s for the
  heat alert, and only notifies when a value changed.
- `Clock.minute` (and `Clock.formatHasSeconds`): the built-in clocks,
  calendar and event lists no longer re-evaluate every second.
- The media bars step 8 times a second instead of animating continuously,
  which kept the island drawing at the monitor's refresh rate while music
  played (1.7% → 0.3% CPU).

### Changed
- Power modes and game mode share one record of Hyprland's original
  option values, saved to `$XDG_STATE_HOME/island-shell/hypr-options.json`
  while they are changed: an island that crashed puts them back on its next
  start.
- `Network.setWatching` nests: each `setWatching(true)` needs its
  `setWatching(false)`, so two views can watch at once.
- The network tile's arrow shows on Ethernet-only machines too, and a click
  on the tile there opens network management (there is no radio to
  switch).
- SIGTERM, SIGINT and SIGHUP quit through the event loop, so cleanup runs;
  the exit status is still 128 + signal.
- D-Bus properties are read again when their service restarts or changes
  hands (power-profiles-daemon replaced by tuned-ppd).
- The rain alert leaves the pill a minute after alerting, and alerts again
  only after a dry spell instead of every rainy hour.
- Settings: each page groups its options in titled sections.
- Default `[island] surface_height` is 560 so the richer expanded view fits.
- Tapping the island over background information (music, microphone,
  camera or screen in use) opens the dashboard: calendar, gauges, a line
  saying who uses what and a now-playing card with controls; tapping the
  card opens the full player. The short privacy list is only shown for the
  alert when a device turns on.
- `>command` in the launcher runs terminal programs (yay, htop, scripts) in
  a terminal on Enter; they used to run hidden and exit at once. Graphical
  apps still start on their own; Shift+Enter swaps the two.
- The expanded view always shows the month. Without calendars, the first
  new event creates a local one in the last `[calendar] paths` folder.

### Notes
- The empty input region uses a Qt QPA header: rebuild after Qt minor
  upgrades.
- `docs/api-review.md`: what changes before the API is frozen as 1.0.

## 0.1.0 — 2026-10-15

First release.

### Safety
- Power actions are always dry runs under a nested Hyprland (detected from
  the compositor's own environment), whatever `ISLAND_SHELL_DRY_RUN` says;
  `scripts/dev-nested.sh` also defaults it to 1. Before this, a nested test
  session could power off the host through logind.

### Release
- Spanish translation, picked from the system locale.
- `island-shell-run` restarts the shell after crashes; optional systemd user
  unit for sessions with `graphical-session.target`.
- Arch package (`packaging/arch/PKGBUILD`, `island-shell-git`) and
  `scripts/test-pkg.sh` to build and install it in a clean container.
- `docs/migration.md`: replacing a bar, notification daemon, launcher and
  power menu.

### Fixed
- Startup could stall for ~10 s (and freeze the compositor) when Hyprland IPC
  requests were in flight while a window was being created. Hyprland IPC now
  runs on its own thread.

### Added
- Quick settings (right click or `islandctl quick`): network, Bluetooth,
  do-not-disturb, volume and brightness sliders, power profiles.
- Privacy indicators for microphone, camera and screen sharing.
- Calendar: month view and upcoming events in the expanded idle view, and an
  "event starting soon" activity; reads vdir/.ics folders via libical.
- `Network`, `Bluetooth`, `PowerProfiles`, `Privacy`, `Calendar` and
  `IslandSlider` in the public module; `Audio.setVolume/setMuted`,
  `Brightness.setLevel`.
- The clock stays visible while media plays.
- Shortcuts row (search, quick settings, DND, power) in the expanded idle view.
- Notification server (`org.freedesktop.Notifications`): popups in the island,
  actions, inline reply, images, per-app rules, do-not-disturb, history saved
  across restarts and shown in the expanded idle view.
- Volume OSD from PipeWire and brightness OSD from the backlight.
- Media activity (MPRIS) with art, progress, seeking and player switching.
- Live activities over D-Bus (`org.islandshell.LiveActivities`) and
  `islandctl push/update/end/live`.
- Launcher with fuzzy search, usage ranking and desktop actions.
- Power menu through logind; shut down and restart need press-and-hold.
- `Activity.modal` and `Activity.dismiss()`; `IconImage`, `IconButton`,
  `ProgressRing`, `Icons`, `Notifications`, `Audio`, `Brightness`, `Mpris`,
  `LiveActivities`, `Apps`, `Power` in the public module.
- Activity framework: `Activity` with compact, minimal and expanded
  presentations; per-monitor arbiter with primary and secondary bubble.
- User activities loaded from `~/.config/island-shell/activities/` with hot
  reload and per-file error isolation.
- `config.toml` with hot reload; theme with optional pywal colors and blur style.
- D-Bus interface `org.islandshell.Control` and the `islandctl` client.
- Hyprland IPC service; built-in idle activity with workspaces and clock.
- Fixed-size layer surface per monitor with a fixed exclusive zone; the island
  animates inside it with springs and only the input region follows it.
