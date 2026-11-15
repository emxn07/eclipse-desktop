local vars = require("variables")

-- The eclipse tools and Claude Code live in ~/.local/bin; make sure apps launched
-- from Hyprland (not just your terminal) can find them.
hl.env("PATH", os.getenv("HOME") .. "/.local/bin:" .. (os.getenv("PATH") or "/usr/local/bin:/usr/bin"))

-- Cursor
if vars.cursorTheme then
    hl.env("XCURSOR_THEME", vars.cursorTheme)
    hl.env("HYPRCURSOR_THEME", vars.cursorTheme)
end
hl.env("XCURSOR_SIZE", vars.cursorSize)
hl.env("HYPRCURSOR_SIZE", vars.cursorSize)

-- Run Qt, GTK, SDL and Electron apps natively on Wayland
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
hl.env("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1")
hl.env("QT_AUTO_SCREEN_SCALE_FACTOR", "1")
hl.env("GDK_BACKEND", "wayland,x11,*")
hl.env("SDL_VIDEODRIVER", "wayland,x11")
hl.env("CLUTTER_BACKEND", "wayland")
hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")

-- XDG
hl.env("XDG_CURRENT_DESKTOP", "Hyprland")
hl.env("XDG_SESSION_TYPE", "wayland")
hl.env("XDG_SESSION_DESKTOP", "Hyprland")

hl.env("_JAVA_AWT_WM_NONREPARENTING", "1")
