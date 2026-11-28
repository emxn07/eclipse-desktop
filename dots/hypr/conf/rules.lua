-- Window and layer rules: yours from the old setup, plus Eclipse's.

-- Tags an array of window matches. If `field` is given, matches should be an
-- array of strings. Otherwise, it should be an array of tables.
local function tagged_rule(tag, matches, field)
    for _, match in ipairs(matches) do
        if field then
            match = { [field] = match }
        end
        hl.window_rule({ match = match, tag = "+" .. tag })
    end
end

local function create_tag(tag, rules)
    local rule = { match = { tag = tag } }
    for k, v in pairs(rules) do
        rule[k] = v
    end
    hl.window_rule(rule)
end

----------------------
---- Window rules ----
----------------------

-- Center all floating windows except xwayland windows (xwayland popups count as windows)
hl.window_rule({ match = { float = true, xwayland = false }, center = true })

-- Picture in picture (move and resize done via resizer in autostart.lua)
hl.window_rule({
    match             = { title = "Picture(-| )in(-| )[Pp]icture" },
    move              = "(monitor_w*0.98-window_w) (monitor_h*0.97-window_h)",
    pin               = true,
    float             = true,
    keep_aspect_ratio = true,
})

-- Claude: a floating window in the middle of the screen (SUPER + A)
hl.window_rule({ name = "claude-window", match = { class = "^eclipse-claude$" }, float = true, size = "1000 680", center = true })

-- btop, nmtui, bluetoothctl and other quick tools opened from the bar
hl.window_rule({ name = "eclipse-tools", match = { class = "^eclipse-float$" }, float = true, size = "960 620", center = true })

-- Keep the screen awake while something is fullscreen
hl.window_rule({ match = { fullscreen = true }, idle_inhibit = "fullscreen" })

-- Fix XWayland drag-and-drop glitches
hl.window_rule({
    name     = "fix-xwayland-drags",
    match    = { class = "^$", title = "^$", xwayland = true, float = true, fullscreen = false, pin = false },
    no_focus = true,
})

----------------------
---- Tagged rules ----
----------------------

-- Opaque apps (other windows go slightly see-through when unfocused)
tagged_rule("opaque", {
    "foot",                          -- Terminal
    "equibop",                       -- Discord client
    "feh|imv|swappy",                -- Image viewers
    "krita|gimp|inkscape|darktable", -- Image editors
    "resolve|kdenlive|shotcut",      -- Video editors
    "blender|godot",                 -- 3D editors
}, "class")

-- Floating apps
tagged_rule("float", {
    "guifetch",                           -- System info
    "yad|zenity",                         -- Dialogs
    "wev",                                -- Input detector
    "org.gnome.FileRoller|file-roller",   -- Archive manager
    "blueman-manager",                    -- Bluetooth GUI
    "nm-connection-editor",               -- Network settings
    "xdg-desktop-portal-gtk",             -- Portal dialogs
    "hyprland-share-picker",              -- Screen share picker
    "feh|imv|swappy",                     -- Image viewers
}, "class")
tagged_rule("float", {
    "File (Operation|Upload)( Progress)?", -- File manager operation progress
    ".* Properties",                       -- File properties
    'Rename ".*"',                         -- File renaming
}, "title")

-- Sized floaters
tagged_rule("float_60_70", {
    "(Select|Open)( a)? (File|Folder)(s)?", -- File dialogs
    "Save (As|File)",                       -- Save dialogs
    "Library",
}, "title")
tagged_rule("float_60_70", {
    { title = "(Save|Export) Image", class = "gimp" },
    { title = "Blender File View", class = "blender" },
})
tagged_rule("float_60_70", {
    "org.pulseaudio.pavucontrol|pavucontrol|com.saivert.pwvucontrol", -- Audio control
    "yad-icon-browser",
}, "class")
tagged_rule("float_70_80", { "org.gnome.Settings" }, "class")
tagged_rule("float_50_60", { "nwg-look", "system-config-printer" }, "class")

-- Games
tagged_rule("game", {
    "steam_app_[0-9]+",  -- Steam games
    "steam_app_default", -- Lutris games
    "gamescope",
}, "class")

-- Xwayland popups
tagged_rule("xwl_popup", {
    { xwayland = true, title = "win[0-9]+" },
    { xwayland = true, title = "", class = "", initial_title = "", initial_class = "" },
})

-- Special workspaces
tagged_rule("system_monitor", { "btop" }, "class")
tagged_rule("music_player", {
    "feishin|Supersonic|Plexamp",
    "Spotify",
    "Cider",
    "com.github.th-ch.youtube-music|com-maxrave-simpmusic-MainKt",
}, "class")
tagged_rule("music_player", { "Spotify|Spotify Free" }, "initial_title")
tagged_rule("communication_app", { "discord|equibop|vesktop", "whatsapp" }, "class")
tagged_rule("todo_app", { "todoist" }, "class")

-- Per-app
tagged_rule("float", { { class = "steam", title = "Friends List" } })
tagged_rule("xwl_popup", { { class = "steam", title = "" } })
hl.window_rule({ match = { class = "ueberzugpp_.*" }, float = true, no_initial_focus = true })
hl.window_rule({ match = { class = "fusion360.exe", title = "Fusion360|(Marking Menu)" }, no_blur = true })
tagged_rule("float", {
    { class = "com-atlauncher-App", title = "ATLauncher Console" },
    { class = "PandoraLauncher", title = "Minecraft Game Output" },
})

-------------------------
---- Tag definitions ----
-------------------------
-- These have to come after all uses of window tagging.

create_tag("opaque", { opaque = true })
create_tag("float", { float = true })
create_tag("float_50_60", { float = true, size = "(monitor_w*0.5) (monitor_h*0.6)", center = true })
create_tag("float_60_70", { float = true, size = "(monitor_w*0.6) (monitor_h*0.7)", center = true })
create_tag("float_70_80", { float = true, size = "(monitor_w*0.7) (monitor_h*0.8)", center = true })
create_tag("game", { opaque = true, immediate = true, idle_inhibit = "always" })
create_tag("xwl_popup", { no_dim = true, no_shadow = true, no_blur = true, opaque = true, rounding = 10 })
create_tag("system_monitor", { workspace = "special:sysmon" })
create_tag("music_player", { workspace = "special:music" })
create_tag("todo_app", { workspace = "special:todo" })

---------------------
---- Layer rules ----
---------------------

hl.layer_rule({ match = { namespace = "hyprpicker" }, animation = "fade" })
hl.layer_rule({ match = { namespace = "selection" }, animation = "fade" })  -- slurp
hl.layer_rule({ match = { namespace = "launcher" }, animation = "popin 80%", blur = true }) -- fuzzel

-- Eclipse: blur behind everything of its own that is see-through (ignore_alpha: the clear
-- parts, shadows included, stay clear). Blur costs the shell nothing; Hyprland does it.
for _, ns in ipairs({ "^eclipse-bar$", "^eclipse-launcher$", "^eclipse-notifications$", "^eclipse-osd$",
                      "^eclipse-tooltip$", "^eclipse-desk-media$", "^eclipse-desk-calendar$", "^eclipse-side$",
                      "^eclipse-desk-usage$", "^eclipse-desk-timer$", "^eclipse-desk-weather$", "^eclipse-desk-battery$",
                      "^eclipse-desk-analog$", "^eclipse-dock$" }) do
    hl.layer_rule({ match = { namespace = ns }, blur = true, ignore_alpha = 0.3 })
end
-- Movement, only while opening and closing: panels and the launcher grow a little into place,
-- notifications slide in from the edge they sit at, popups and tooltips fade.
hl.layer_rule({ match = { namespace = "^eclipse-launcher$" }, animation = "popin 94%" })
hl.layer_rule({ match = { namespace = "^eclipse-launcher-backdrop$" }, animation = "fade" })
hl.layer_rule({ match = { namespace = "^eclipse-notifications$" }, animation = "slide" })
hl.layer_rule({ match = { namespace = "^eclipse-side$" }, animation = "slide" }) -- the side drawer, from its edge
hl.layer_rule({ match = { namespace = "^eclipse-dock$" }, animation = "slide" }) -- the dock, up from the bottom
-- the desktop's cards and clock fade in and out (at login, with the wallpaper rising under them)
hl.layer_rule({ match = { namespace = "^eclipse-desk-" }, animation = "fade" })
hl.layer_rule({ match = { namespace = "^eclipse-clock$" }, animation = "fade" })
hl.layer_rule({ match = { namespace = "^eclipse-edge$" }, no_anim = true })      -- the strip that opens it
hl.layer_rule({ match = { namespace = "^eclipse-osd$" }, animation = "popin 90%" })
hl.layer_rule({ match = { namespace = "^eclipse-tooltip$" }, animation = "fade" })
-- The wallpaper and the desktop clock just appear; a new wallpaper fades in over the old one
hl.layer_rule({ match = { namespace = "^eclipse-wallpaper$" }, no_anim = true })
hl.layer_rule({ match = { namespace = "^eclipse-wallpaper-fade$" }, animation = "fade" })
hl.layer_rule({ match = { namespace = "^eclipse-clock$" }, no_anim = true })
