# Serpantinum look-alike: checklist

The user wants Eclipse to look and behave like [Serpantinum](https://github.com/ilyamiro/serpantinum)
(ilyamiro, QML on Quickshell, AGPL-3.0), "near 1:1, with your own spin". Rules for this work:

- **Forking is allowed** (the user, 2026-11-27): Eclipse is AGPL-3.0-or-later like Serpantinum,
  so its code can be translated and its assets (icons, images, fonts, sounds) reused. Keep its
  notice ("Copyright (C) 2026 Illia Miroshnichenko", AGPL-3.0-or-later) in every file that takes
  from it, put whole files under `shell/third_party/serpantinum/`, and record each use in the
  CHANGELOG. Its QML can't run in Eclipse (C++ on Wayland): translate the logic and layout.
- Fonts are fine to share: its default, Adwaita Mono (OFL), is Eclipse's `font` for the user.
- Eclipse's own rules still hold: idle cost measured with `bench/bench.py`, nothing kept running
  that isn't on screen, tests in the nested Hyprland.
- Where a Serpantinum piece costs a lot all the time (video wallpapers and lock screen, shader
  transitions), say so and ask before building it.

Sources looked at (2026-11-27): the README, `docs/assets/previews/preview_{1..4}.png`, the file
tree (`src/quickshell/*`), `config/serpantinum/settings.json` (default font). Re-read the tree
for detail on a piece before building it.

**Status:** ✅ done · 🟡 partly / in a different form · ⬜ not yet · ❓ ask the user first

## Bar (`src/quickshell/bar`)

| Serpantinum | Eclipse | Notes |
| --- | --- | --- |
| Top bar, full width or islands | ✅ | `bar_style` floating / full / islands; top, bottom, or a side bar |
| Side bar (a vertical bar) | ✅ | `SideBar.qml`; `bar_position = left` / `right` (2026-11-28) |
| Workspaces: pills (dots, the active one stretched) | ✅ | `bar_workspaces = pills`; the slide with its stretch (PillsFace.qml's timings) |
| Workspaces: numbers, pacman (morph and trace: README only, not in its code) | ✅ | numbers with a sliding highlight, pacman (2026-11-28) |
| Clock: material (big hour, minutes lower beside it, then the date) | ✅ | `bar_clock = material` (MaterialFace.qml; its seconds variant left out: a wake-up a second) |
| Clock: classic, pill, badge | 🟡 | one format string |
| Weather | ✅ | |
| Media (art, title, time, controls on the bar) | ✅ | `bar_media = card`: art, title over artist, prev / play / next |
| Visualizer | ✅ | |
| System monitor | 🟡 | CPU and memory text |
| Keyboard layout ("EN") | ✅ | |
| Wi-Fi as a filled pill with the network's name | ✅ | `bar_pills = on` |
| Bluetooth "Off" | ✅ | `bar_pills = on` |
| Volume, battery as filled pills | ✅ | `bar_pills = on`; the battery fills with its charge (no wave while charging yet) |
| Focus (pomodoro) on the bar | ✅ | the `focus` widget |
| Tray | ✅ | |
| Actions (left: settings, search...) | 🟡 | `logo`, `search`, `control` |

## Panels and popups

| Serpantinum | Eclipse | Notes |
| --- | --- | --- |
| Music popup: disc, lyrics, equalizer tabs, "select a local file" | 🟡 | the music card (disc, wave, buttons); no lyrics or equalizer tabs |
| Lyrics (synced) | ⬜ | `singletons/audio/Lyrics.qml` |
| Equalizer | ❓ | needs its own audio daemon (serpantinum-audio): skip unless asked |
| Dashboard (`calendar/CalendarPopup.qml`: month, clock in an orbit of hourly weather, weather tiles) | ✅ | `dashboard = on`; no ambient glows or sway (constant frames) |
| Network popup (cards) | ✅ | the orbit: core, cards on two rings, tabs (2026-11-28); no wired tab, no continuous circling |
| Volume popup | 🟡 | sound panel |
| Notification centre and popups (typed: battery, weather...) | 🟡 | popups and the history as cards, grouped by app (2026-11-28); no typed cards (weather, screenshot...) |
| OSD | ✅ | its shape and gliding bar (2026-11-28) |
| Side drawer with quick actions (calculator, timer, notes, system usage, draw) | 🟡 | `side_drawer`: volume, light, timer, session; no calculator, notes, draw |
| Clipboard | ✅ | |
| Launcher, emoji | ✅ | different look |
| Screenshot overlay, colour picker overlay | 🟡 | grim / slurp / swappy, hyprpicker |
| Polkit agent of its own | ⬜ | polkit-gnome |
| Desktop menu (right-click on the desktop) | ✅ | `--desktop-menu` (2026-11-28): right-click the wallpaper or a widget (Remove, Widget settings) |

## Desktop

| Serpantinum | Eclipse | Notes |
| --- | --- | --- |
| Widgets with several faces each (clock analog/digital/material/minimal/stretched; CPU/RAM/disk as text, circle, graph; battery; music, lyrics; timer/stopwatch/pomodoro; notes; image; GitHub; snake) | 🟡 | analog (wavy) clock, clock faces line / stacked / digital, usage rings, timer, now-playing card, calendar, weather (compact) |
| Widget picker; drag, snap and resize | 🟡 | dragged anywhere, snapping to the screen's middle and each other (2026-11-28); chosen in Settings → On the desktop (rows, not a gallery); resized from the bottom-right corner (2026-11-28) |
| Dock (apps, running windows, picker) | 🟡 | back (the user, 2026-11-27): Serpantinum's defaults (44 px, 120 % hover, smart hide, running dots, focus running); no app picker, drag to reorder, or menu yet |
| Wallpaper picker: slanted carousel, colour chips | ✅ | `wallpaper_picker = carousel` |
| Wallpaper transitions (fade, wipe, circle...) | ✅ | fade, circle, wipe, blinds, pixels, slide (its are shaders; these are drawn) |
| Live (video) wallpapers | ❓ | constant cost |

## Lock and session

| Serpantinum | Eclipse | Notes |
| --- | --- | --- |
| Lock clock, lock dashboard, power controls, fingerprint | 🟡 | stacked clock, avatar, pill box, restart/off; the dashboard (2026-11-28, `lock_dashboard`; events in place of notifications); no fingerprint |
| Video lock screen | ❓ | constant cost |
| Idle | ✅ | |
| Greeter (SDDM theme) | ⬜ | separate project |

## Settings ("guide")

| Serpantinum | Eclipse | Notes |
| --- | --- | --- |
| A settings window with a sidebar (General, Display, Theme, Bar, Dock, Launcher, OSD, Notifications, Screenshot, Wellbeing, Idle, About) and search | 🟡 | the window, sidebar, cards and search (2026-11-28); no collapsible groups |
| Welcome tour | 🟡 | a welcome notification |
| Wellbeing (screen time) | ⬜ | |

## Order of work

1. ✅ The bar (2026-11-28): pills workspaces, the material clock, the media card, filled pills,
   the focus widget.
2. ✅ The dashboard (2026-11-28).
3. 🟡 The settings window (2026-11-28: sidebar, cards and search; no collapsible groups).
4. ✅ Notifications (popups) and the network popup (2026-11-28).
5. Desktop widgets: more faces, then a picker with drag and snap.
6. Lock dashboard; lyrics; the desktop menu; the rest.
