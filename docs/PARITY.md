# Feature parity with Noctalia v5

What Noctalia offers, and where Eclipse stands on each item. Noctalia is used here as a list
of what a desktop shell should be able to do. Eclipse is written independently; the one
thing taken from Noctalia so far is its emoji list (MIT, see `shell/third_party/noctalia/`).

The Noctalia column was compiled on 2026-11-15 from the installed package (5.4.1: its
README, `noctalia --help`, `noctalia msg --help`) and the documentation at
<https://docs.noctalia.dev/noctalia/> (bar widgets, launcher, control center, desktop
widgets, shell configuration). Noctalia v5 is itself a native C++ program drawing with
OpenGL ES; it is not the Quickshell/QML shell that v4 was.

**Status:** ✅ done · 🟡 partly (the note says what is missing) · ⬜ planned · ➖ not planned

Counted on 2026-11-27: 90 done, 38 partly, 15 planned, 5 not planned.

## Bar

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Bar on every monitor | ✅ | |
| Top, bottom, left or right; several bars; per-monitor layout | 🟡 | top or bottom; one bar per monitor, each with its own widgets if you like (`bar_left.SCREEN`...) or none (`bar.SCREEN = off`) |
| Widgets chosen and ordered in config, three sections | ✅ | `bar_left`, `bar_center`, `bar_right`; live reload |
| Thickness, margins, radius, opacity, font, capsules | 🟡 | height (`bar_height`), floating or full width, opacity, font; no margins, radius or capsule options |
| Auto-hide, show/hide/toggle, layer, reserved space | ✅ | `bar_autohide` (out when the pointer touches the edge, over windows; back 0.6 s after it leaves), show/hide/toggle (`eclipse-msg bar`, SUPER + SHIFT + B; hidden gives its space back); the layer is fixed (top) |
| Left, right, middle click and scroll actions per widget | 🟡 | built in, not configurable |
| `active_window` | 🟡 | title only, no icon |
| `workspaces` | 🟡 | numbers, occupied dot, click and scroll; no app icons, names or alerts |
| `taskbar` | ✅ | per monitor; click, middle-click close, right-click minimise; no titles, grouping or tooltips |
| `tray` (StatusNotifierItem) | ✅ | icons, clicks, scroll, app menus as panels; no tooltips; tested with a stand-in app so far |
| `clock` | ✅ | strftime format, opens the calendar |
| `media` | ✅ | title and artist, click and scroll actions |
| `audio_visualizer` | ✅ | cava, only while music plays |
| `volume` | ✅ | scroll to change, right-click mute |
| `brightness` | ✅ | scroll to change |
| `battery` | ✅ | |
| `power_profile` | 🟡 | inside the battery panel, not a widget |
| `network` | ✅ | |
| `bluetooth` | ✅ | |
| `notifications` | ✅ | unread count, Do Not Disturb |
| `clipboard` | ✅ | |
| `sysmon` | 🟡 | CPU and memory figures; no graphs, GPU, temperature, disk or network speed |
| `nightlight` | 🟡 | a switch in the brightness panel; no widget, no schedule |
| `caffeine` (idle inhibitor) | ✅ | the `awake` widget and `eclipse-msg awake` |
| `keyboard_layout` | ✅ | click: next layout |
| `lock_keys` | ✅ | Caps Lock, only while it is on, with a popup when it changes; no Num Lock (Hyprland announces neither: the Caps Lock key tells the shell to look) |
| `privacy` (microphone, camera, screen share in use) | ✅ | red icons only while in use: microphones and screen sharing through PipeWire, cameras through PipeWire or opened directly |
| `weather` | ✅ | Open-Meteo, every 30 minutes; click for the forecast |
| `screenshot` | 🟡 | keybinds and scripts, no widget |
| `session` | ✅ | `power` |
| `settings`, `launcher`, `wallpaper`, `control-center` buttons | ✅ | `logo`, `search`, `wallpaper` |
| `theme_mode` (light/dark) | 🟡 | a Settings switch and `eclipse-msg theme-mode toggle`; no bar widget |
| `custom_button`, `text`, `spacer` | 🟡 | a `custom.NAME` widget is a button (click, right-click) showing a command's text; no spacer |
| Script-backed and plugin widgets | 🟡 | `custom.NAME.exec` with an interval or `eclipse-msg custom NAME`; no plugins |

## Launcher

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Applications from `.desktop` files | ✅ | |
| Search across name, generic name, keywords | ✅ | prefix, word start, substring, then letters in order |
| Ranking by how often you use an app | ✅ | |
| App icons from the icon theme, with fallbacks | ✅ | cached on disk |
| Keyboard navigation | ✅ | arrows, Tab, Page Up/Down, Ctrl+N/P/J/K, Ctrl+U |
| Opens instantly | ✅ | standby process; 18 ms measured |
| Categories view and filters | 🟡 | categories are searchable ("games"); no category view |
| Recent / Pinned / All tabs, drag to reorder pins | ⬜ | |
| Grid layout, compact layout, position and width options | ⬜ | list only |
| Desktop actions ("New private window") | ✅ | searchable from the main box |
| Flatpak / Snap / Nix / AppImage origin badge | ⬜ | Flatpak apps are listed, without a badge |
| Calculator (`/calc`, units, currency) | 🟡 | arithmetic and functions; no units or currency |
| Emoji (`/emo`) | ✅ | in the launcher: SUPER + . or `:` in the search; names and keywords (Noctalia's list), most used first; Enter copies |
| Clipboard history | ✅ | its own panel |
| Wallpaper (`/wall`) | ✅ | its own panel |
| Windows (`/win`) | ✅ | in the main search, no prefix needed; restores minimised windows |
| Panels and settings (`/pan`) | ✅ | Settings, Wi-Fi, Bluetooth, Sound, Power are launcher entries |
| Session actions (`/session`) | ✅ | Power entry |
| dmenu mode and custom providers | 🟡 | `eclipse-launch --dmenu [--prompt]`; no custom providers |
| Ask an assistant | ✅ | `?` asks Claude; not in Noctalia |
| Open files, folders and web addresses by type | ✅ | type a path (`/`, `~`) or an address; opens with the app xdg-open would pick, and says which; an extra, not from Noctalia's list |

## Control center

Noctalia has one window with tabs. Eclipse has a control centre (a home page with quick
switches) and a small panel per subject, opened from the bar or the launcher.

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Home: user card, date, shortcuts grid | ✅ | the control centre (`control` widget, `eclipse-launch --control`, or "Control centre" in the launcher): your name, the date and uptime, nine tiles (Wi-Fi, Bluetooth, Do Not Disturb, night light, stay awake, power mode, dark mode, screenshot, Settings), volume, brightness, what's playing |
| Media: players, artwork, controls, visualizer | ✅ | every player with album art, play/pause, next/previous, a seek bar; visualizer on the bar and the desktop card |
| Audio: output and input volume, mute, devices | ✅ | native PipeWire |
| Audio: per-application streams | ✅ | a volume slider per app that is playing |
| Monitor: brightness per display | ✅ | the laptop screen and external monitors (DDC/CI), each with its own slider in the brightness panel |
| System: hardware, uptime, load, graphs | ✅ | processor, memory, temperature, network with the last minute drawn, disks, uptime; btop a click away |
| Network: Wi-Fi list, connect, password | ✅ | NetworkManager over D-Bus |
| Network: details, 802.1X, VPN, cellular, hotspot | 🟡 | handed to nmtui |
| Bluetooth: power, paired devices, connect | ✅ | BlueZ over D-Bus |
| Bluetooth: pairing, discoverable, trust | 🟡 | search, pair, trust and connect in the panel; devices needing a code go to blueman / bluetoothctl |
| Weather | ✅ | its own panel: now, and six days |
| Calendar: month grid | ✅ | |
| Calendar: events from accounts, week numbers | 🟡 | events from iCal feeds (Google, Outlook, university timetables) and .ics files: dots on the month, the coming days, the next one in the clock's tooltip, reminders; no week numbers |
| Notifications: history, Do Not Disturb, clear | ✅ | |
| Screen time | ⬜ | |
| Power: battery, time left, draw, profiles | ✅ | UPower and power-profiles-daemon over D-Bus |
| Power: battery health, peripheral batteries | ✅ | health, Wh and charge cycles from UPower; mice, keyboards, headsets and other devices UPower sees; Bluetooth panel shows a connected device's battery (BlueZ `Battery1`). Peripherals not yet tried with a real device |

## Dock

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Dock with pinned and running apps, auto-hide | ➖ | removed on purpose in 0.2.0 |

## Desktop and wallpaper

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Wallpaper per monitor | ✅ | Ctrl+Enter in the picker, or `wallpaper.SCREEN` |
| Wallpaper picker with a folder | ✅ | a grid of thumbnails, cached |
| Next, previous, random; timed rotation | ➖ | you choose the wallpaper yourself, in the picker |
| Transition effects | 🟡 | fade (Hyprland), circle and wipe (drawn by eclipsed for 0.65 s, then nothing); no random choice or other styles |
| Favourites | ⬜ | |
| Fill modes (cover, fit, centre, tile) | ✅ | `wallpaper_fill`, also in Settings |
| Colours taken from the wallpaper | ✅ | `theme = wallpaper` or `accent = wallpaper`; worked out once per wallpaper |
| Desktop clock widget (digital) | ✅ | position, font, size, format, date, colour, shadow |
| Desktop clock: analog style, time zone, rotation, free placement | 🟡 | an analog clock (`desk_analog`, a wavy-edged face), a stacked digital one; nine positions, no time zones or rotation |
| Desktop widgets: calendar, weather, media, volume, sysmon, visualizers, label, button, sticker | 🟡 | calendar, now-playing (with the visualizer), an analog clock, processor/memory/disk rings; no weather, label, button or sticker |
| Widget editor with drag, snap and resize | ⬜ | |
| Overview backdrop | ⬜ | |

## Notifications and popups

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| `org.freedesktop.Notifications` server | ✅ | |
| Popups with timeout, urgency, replace | ✅ | |
| Default action on click | ✅ | |
| Action buttons, inline reply | 🟡 | up to three buttons; no inline reply |
| Icons and images | ✅ | app icon, image-path, image-data |
| History | ✅ | 50 entries, kept across restarts (file readable only by you; Noctalia's is encrypted) |
| Do Not Disturb | ✅ | critical ones still show |
| Position, per-app rules | ✅ | `notify_position`; `notify_app.NAME` = silent, ignore or a time; Ctrl+Enter in the panel silences an app |
| OSD: volume, brightness | ✅ | |
| OSD: microphone | ✅ | |
| OSD: Wi-Fi, Bluetooth, power profile, Do Not Disturb, lock keys, layout, media, keyboard backlight, custom | 🟡 | Wi-Fi, Bluetooth, Do Not Disturb, stay-awake, Caps Lock |
| OSD position, orientation, delay | ⬜ | |

## Lock screen and session

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Lock through `ext-session-lock-v1` | ✅ | |
| PAM authentication | ✅ | |
| Time and date | ✅ | |
| Wallpaper background, blur, tint | ✅ | fixed amounts |
| Caps Lock warning | ✅ | |
| Every monitor | ✅ | |
| Fingerprint | 🟡 | works if your PAM stack has it, but only after Enter is pressed |
| Keyboard layout shown, password reveal, media and weather on the lock screen | ✅ | reveal with Tab or the eye; `lock_info = off` hides media and weather |
| Session buttons on the lock screen | ✅ | shut down and restart, each needing a second click within 4 s |
| Lock screen widget editor | ⬜ | |
| Lock before suspend | 🟡 | built in (logind inhibitor); not yet exercised by a real suspend |
| Grace period, transitions | 🟡 | `lock_grace` (5 s) after automatic idle locks only, timed on the boot clock; no transitions |
| Idle: lock, screen off and suspend after a time | ✅ | `ext-idle-notify-v1`; suspend is opt-in |
| Session menu: lock, log out, suspend, restart, shut down | ✅ | |
| Custom session actions, countdown, restart to firmware | ⬜ | |
| Polkit agent | 🟡 | polkit-gnome is started; not our own |
| Greeter | ➖ | a separate project for Noctalia too |

## Theming

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Built-in colour schemes | ✅ | Catppuccin, Tokyo Night, Gruvbox, Nord, Dracula |
| Light and dark mode | ✅ | |
| Whole palette generated from the wallpaper | ✅ | one generator; Noctalia offers several schemes |
| Custom and community palettes | 🟡 | a custom accent colour; no palette files |
| Applying the palette to GTK, Qt, terminals, editors, the browser | 🟡 | Hyprland, foot, and with `theme_apps = on` libadwaita, GTK 3 (adw-gtk3) and Qt (qtengine, qt6ct, qt5ct) apps; not plain GTK 4 apps, editors or the browser |
| Fonts, UI scale, corner radius, shadows, animation speed | 🟡 | font, font size, opacity; the rest is fixed |
| Panel transparency modes, blur | 🟡 | one `opacity` setting; blur behind every see-through Eclipse surface comes from Hyprland layer rules; panels have a soft shadow |
| Screen corners, hot corners | ⬜ | |

## Services and system integration

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Audio through PipeWire, event driven | ✅ | |
| Brightness: backlight | ✅ | read from sysfs, changed through logind |
| Brightness: external monitors, keyboard backlight | ✅ | external monitors through ddcutil (DDC/CI), keyboard light through logind, in the brightness panel |
| Battery | ✅ | UPower, by signal |
| Bluetooth through BlueZ | ✅ | |
| Network through NetworkManager | ✅ | enterprise logins and VPN are still handed to nmtui |
| MPRIS | ✅ | event driven |
| Night light | 🟡 | starts hyprsunset; no schedule |
| Idle inhibitor | 🟡 | `awake` holds our own idle steps off; it does not inhibit other clients |
| Calendar accounts, weather, location | ✅ | calendars by iCal address (`calendar.NAME`), no sign-in needed; weather location (a town or coordinates) |
| System monitor | 🟡 | CPU, memory, temperature, network and disks (the system panel); no GPU |
| Clipboard history | 🟡 | through cliphist; Noctalia has its own |
| Screenshots, region select, annotate | ✅ | built in (grim, slurp, swappy underneath), popup with actions |
| Screen recording | 🟡 | wf-recorder script |
| Window switcher overlay | ✅ | Alt+Tab, most recent first, release Alt to switch |
| Workspaces from Hyprland | ✅ | |
| Other compositors (Niri, Sway, ...) | ➖ | Hyprland only, by design |

## Configuration, control and extension

| Noctalia | Eclipse | Notes |
| --- | --- | --- |
| Text config with hot reload | ✅ | `eclipse.conf`, `key = value` |
| Settings changed in the GUI | 🟡 | a Settings panel covering nearly everything, values typed in included (weather town, calendar addresses, notification rules, your own widgets); widget order (Shift + Up/Down), per-screen widgets, the wallpaper folder, which apps things open; the rarer ones (exact colours, helper commands) only in the file; no full settings window |
| Control from scripts and keybinds | ✅ | `eclipse-msg`, 14 command groups to Noctalia's ~110 commands |
| `config-get`, `config-set`, `status` as JSON | ⬜ | |
| Hooks (run a command on an event) | ⬜ | |
| Plugins (Luau) | ➖ | |
| Translations | ⬜ | English only |
| Setup wizard | 🟡 | a welcome notification |
| Keybinds for navigation configurable | ⬜ | |
