-- Everything that starts with the session. Each of these is small;
-- together they're the whole desktop.

hl.on("hyprland.start", function()
    hl.exec_cmd(apps.shell)                            -- bar + notifications
    hl.exec_cmd("hyprpaper")                           -- wallpaper
    hl.exec_cmd("hypridle")                            -- dim, lock and sleep when idle
    hl.exec_cmd("systemctl --user start hyprpolkitagent") -- password prompts for admin actions
    hl.exec_cmd("wl-paste --watch cliphist store")     -- clipboard history (SUPER + SHIFT + V)
end)
