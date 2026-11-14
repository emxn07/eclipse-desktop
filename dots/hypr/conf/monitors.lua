-- Your screens, as in the old setup. Run `hyprctl monitors` to see their names.

hl.monitor({ output = "eDP-1",    mode = "preferred",       position = "0x0",    scale = 1 })
hl.monitor({ output = "HDMI-A-1", mode = "2560x1440@74.97", position = "1920x0", scale = 1 })

-- Anything else you plug in: best mode, placed to the right
hl.monitor({ output = "", mode = "preferred", position = "auto", scale = 1 })
