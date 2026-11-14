local c = require("conf.colors")
local function rgba(hex, alpha) return "rgba(" .. hex .. (alpha or "ff") .. ")" end

hl.config({
    general = {
        gaps_in     = 5,
        gaps_out    = 12,
        border_size = 2,

        col = {
            -- the focused window gets a lavender-to-mauve edge, like light around an eclipse
            active_border   = { colors = { rgba(c.lavender), rgba(c.mauve) }, angle = 45 },
            inactive_border = rgba(c.surface0, "cc"),
        },

        resize_on_border = true,
        allow_tearing    = false,
        layout           = "dwindle",

        snap = {
            enabled = true,
        },
    },

    decoration = {
        rounding       = 10,
        rounding_power = 2,

        active_opacity   = 1.0,
        inactive_opacity = 0.94,

        shadow = {
            enabled      = true,
            range        = 18,
            render_power = 3,
            color        = 0x99000000,
        },

        blur = {
            enabled  = true,
            size     = 6,
            passes   = 3,
            vibrancy = 0.17,
            popups   = true,
        },
    },

    animations = {
        enabled = true,
    },

    dwindle = {
        preserve_split = true,
    },

    master = {
        new_status = "master",
    },

    misc = {
        force_default_wallpaper  = 0,
        disable_hyprland_logo    = true,
        disable_splash_rendering = true,
        focus_on_activate        = true,
        mouse_move_enables_dpms  = true,
        key_press_enables_dpms   = true,
        vfr                      = true,
    },

    binds = {
        workspace_back_and_forth         = 1,
        hide_special_on_workspace_change = true,
    },

    ecosystem = {
        no_update_news  = true,
        no_donation_nag = true,
    },
})

-- Animations: quick and smooth, nothing bouncy.
hl.curve("snappy",  { type = "bezier", points = { {0.05, 0.9}, {0.1, 1.0} } })
hl.curve("smooth",  { type = "bezier", points = { {0.25, 1},   {0.5, 1}   } })
hl.curve("linear",  { type = "bezier", points = { {0, 0},      {1, 1}     } })
hl.curve("settle",  { type = "spring", mass = 1, stiffness = 260, damping = 26 })

hl.animation({ leaf = "global",      enabled = true, speed = 8,   bezier = "default" })
hl.animation({ leaf = "windows",     enabled = true, speed = 4.5, spring = "settle" })
hl.animation({ leaf = "windowsIn",   enabled = true, speed = 4,   spring = "settle", style = "popin 90%" })
hl.animation({ leaf = "windowsOut",  enabled = true, speed = 2,   bezier = "smooth", style = "popin 90%" })
hl.animation({ leaf = "border",      enabled = true, speed = 6,   bezier = "smooth" })
hl.animation({ leaf = "borderangle", enabled = true, speed = 60,  bezier = "linear", style = "loop" })
hl.animation({ leaf = "fade",        enabled = true, speed = 3,   bezier = "snappy" })
hl.animation({ leaf = "layers",      enabled = true, speed = 3.5, bezier = "snappy", style = "fade" })
hl.animation({ leaf = "workspaces",  enabled = true, speed = 4,   bezier = "snappy", style = "slide" })
hl.animation({ leaf = "specialWorkspace", enabled = true, speed = 4, bezier = "snappy", style = "slidevert" })
