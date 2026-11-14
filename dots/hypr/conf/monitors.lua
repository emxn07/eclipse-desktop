-- Any monitor: its best resolution and refresh rate, placed automatically.
-- To pin a specific screen, run `hyprctl monitors` for its name, then add e.g.
-- hl.monitor({ output = "DP-1", mode = "2560x1440@144", position = "0x0", scale = 1 })

hl.monitor({
    output   = "",
    mode     = "preferred",
    position = "auto",
    scale    = "auto",
})
