-- Every screen: its best resolution and refresh rate, placed side by side.
-- To set up a particular screen, run `hyprctl monitors` for its name and add a line
-- to ~/.config/eclipse/hyprland.lua, e.g.
--   hl.monitor({ output = "HDMI-A-1", mode = "2560x1440@144", position = "1920x0", scale = 1 })

hl.monitor({ output = "", mode = "preferred", position = "auto", scale = "auto" })
