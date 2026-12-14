local c = require("conf.colors")
local function rgba(hex, alpha) return "rgba(" .. hex .. (alpha or "ff") .. ")" end

-- One setting from ~/.config/eclipse/eclipse.conf (nil if it isn't set)
local function eclipse_setting(key)
    local f = io.open((os.getenv("XDG_CONFIG_HOME") or (os.getenv("HOME") .. "/.config")) .. "/eclipse/eclipse.conf")
    if not f then return nil end
    for line in f:lines() do
        local k, v = line:match("^%s*([%w_%.]+)%s*=%s*([^#]-)%s*$")
        if k == key then f:close(); return v end
    end
    f:close()
end
local square_corners = eclipse_setting("window_corners") == "square"

local active   = { colors = { rgba(c.lavender), rgba(c.mauve) }, angle = 45 }
local inactive = rgba(c.surface0, "cc")

hl.config({
    general = {
        gaps_in         = 5,
        gaps_out        = 12,
        gaps_workspaces = 20,
        border_size     = 2,

        col = {
            -- the focused window gets a lavender-to-mauve edge, like light around an eclipse
            active_border   = active,
            inactive_border = inactive,
        },

        resize_on_border = true,
        allow_tearing    = false,
        layout           = "dwindle",

        snap = {
            enabled = true,
        },
    },

    decoration = {
        rounding       = square_corners and 0 or 10, -- eclipse.conf: window_corners (Settings → Look)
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
            enabled           = true,
            size              = 6,
            passes            = 2,     -- 3 looked the same and cost a full extra pass every frame
            vibrancy          = 0.17,
            popups            = true,
            new_optimizations = true,
            xray              = false,
        },
    },

    animations = {
        enabled = true,
    },

    -- your tiling behaviour from the old setup
    dwindle = {
        preserve_split = true,
        smart_split    = false,
        smart_resizing = true,
    },

    scrolling = {
        fullscreen_on_one_column = true,
        focus_fit_method         = 1,
        column_width             = 0.5,
        follow_focus             = true,
        follow_min_visible       = 0.0,
        explicit_column_widths   = "0.35, 0.5, 0.65, 1.0",
    },

    master = {
        new_status = "master",
    },

    group = {
        col = {
            border_active          = active,
            border_inactive        = inactive,
            border_locked_active   = active,
            border_locked_inactive = inactive,
        },
        groupbar = {
            font_family      = "JetBrainsMono Nerd Font",
            font_size        = 13,
            gradients        = true,
            gradient_rounding = 5,
            height           = 22,
            indicator_height = 0,
            gaps_in          = 3,
            gaps_out         = 3,
            text_color       = rgba(c.crust),
            col = {
                active          = rgba(c.lavender, "d4"),
                inactive        = rgba(c.surface1, "d4"),
                locked_active   = rgba(c.mauve, "d4"),
                locked_inactive = rgba(c.surface0, "d4"),
            },
        },
    },

    misc = {
        force_default_wallpaper    = 0,
        disable_hyprland_logo      = true,
        disable_splash_rendering   = true,
        background_color           = rgba(c.crust),

        animate_manual_resizes       = false,
        animate_mouse_windowdragging = false,
        on_focus_under_fullscreen    = 2,
        allow_session_lock_restore   = true,
        session_lock_xray            = false, -- the lock screen is opaque, so don't keep drawing windows under it
        middle_click_paste           = false,
        focus_on_activate            = true,
        mouse_move_enables_dpms      = true,
        key_press_enables_dpms       = true,
    },

    ecosystem = {
        no_update_news  = true,
        no_donation_nag = true,
    },

    debug = {
        error_position = 1,
    },
})

-- Animations: quick and smooth, nothing bouncy. The border gradient is static rather than
-- spinning: a looping animation makes Hyprland redraw every frame, forever, even when idle.
hl.curve("snappy",  { type = "bezier", points = { {0.05, 0.9}, {0.1, 1.0} } })
hl.curve("smooth",  { type = "bezier", points = { {0.25, 1},   {0.5, 1}   } })
hl.curve("settle",  { type = "spring", mass = 1, stiffness = 260, damping = 26 })

hl.animation({ leaf = "global",      enabled = true, speed = 8,   bezier = "default" })
hl.animation({ leaf = "windows",     enabled = true, speed = 4.5, spring = "settle" })
hl.animation({ leaf = "windowsIn",   enabled = true, speed = 4,   spring = "settle", style = "popin 90%" })
hl.animation({ leaf = "windowsOut",  enabled = true, speed = 2,   bezier = "smooth", style = "popin 90%" })
hl.animation({ leaf = "border",      enabled = true, speed = 6,   bezier = "smooth" })
hl.animation({ leaf = "borderangle", enabled = false })
hl.animation({ leaf = "fade",        enabled = true, speed = 3,   bezier = "snappy" })
hl.animation({ leaf = "layers",      enabled = true, speed = 3.5, bezier = "snappy", style = "fade" })
hl.animation({ leaf = "workspaces",  enabled = true, speed = 4,   bezier = "snappy", style = "slide" })
hl.animation({ leaf = "specialWorkspace", enabled = true, speed = 4, bezier = "snappy", style = "slidevert" })
