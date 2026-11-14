-- Keybinds. SUPER is the Windows key.
-- If you had binds you liked before, add them at the bottom of this file.

local mod = "SUPER"
local s   = apps.scripts

local function bind(keys, action, opts) hl.bind(keys, action, opts) end
local function run(cmd) return hl.dsp.exec_cmd(cmd) end

-- Tell eclipsed to re-read the volume right away after a volume key
local function vol(cmd) return run(cmd .. " && pkill -USR1 -x eclipsed") end

-------------------------------------------------- apps
bind(mod .. " + Return",      run(apps.terminal))
bind(mod .. " + Space",       run(apps.launcher))
bind(mod .. " + A",           run(apps.claude))              -- Claude in a floating window
bind(mod .. " + B",           run(apps.browser))
bind(mod .. " + E",           run(apps.fileManager))
bind(mod .. " + Escape",      run(apps.power))
bind(mod .. " + L",           run("loginctl lock-session"))  -- hypridle starts hyprlock

-------------------------------------------------- windows
bind(mod .. " + Q",           hl.dsp.window.close())
bind(mod .. " + F",           hl.dsp.window.fullscreen({ mode = "fullscreen", action = "toggle" }))
bind(mod .. " + M",           hl.dsp.window.fullscreen({ mode = "maximized", action = "toggle" }))
bind(mod .. " + V",           hl.dsp.window.float({ action = "toggle" }))
bind(mod .. " + C",           hl.dsp.window.center())
bind(mod .. " + P",           hl.dsp.window.pin())
bind(mod .. " + J",           hl.dsp.layout("togglesplit"))

-- move focus with SUPER + arrows, move the window itself with SUPER + SHIFT + arrows
for key, dir in pairs({ left = "left", right = "right", up = "up", down = "down" }) do
    bind(mod .. " + " .. key,             hl.dsp.focus({ direction = dir }))
    bind(mod .. " + SHIFT + " .. key,     hl.dsp.window.move({ direction = dir }))
end

-- resize the focused window, hold to keep resizing
bind(mod .. " + CTRL + right", hl.dsp.window.resize({ x = 40,  y = 0,   relative = true }), { repeating = true })
bind(mod .. " + CTRL + left",  hl.dsp.window.resize({ x = -40, y = 0,   relative = true }), { repeating = true })
bind(mod .. " + CTRL + down",  hl.dsp.window.resize({ x = 0,   y = 40,  relative = true }), { repeating = true })
bind(mod .. " + CTRL + up",    hl.dsp.window.resize({ x = 0,   y = -40, relative = true }), { repeating = true })

-- drag with the mouse: SUPER + left button moves, SUPER + right button resizes
bind(mod .. " + mouse:272", hl.dsp.window.drag(),   { mouse = true })
bind(mod .. " + mouse:273", hl.dsp.window.resize(), { mouse = true })

-------------------------------------------------- workspaces
for i = 1, 10 do
    local key = i % 10
    bind(mod .. " + " .. key,         hl.dsp.focus({ workspace = i }))
    bind(mod .. " + SHIFT + " .. key, hl.dsp.window.move({ workspace = i }))
end
bind(mod .. " + Tab",        hl.dsp.focus({ workspace = "previous" }))
bind(mod .. " + mouse_down", hl.dsp.focus({ workspace = "e+1" }))
bind(mod .. " + mouse_up",   hl.dsp.focus({ workspace = "e-1" }))

-- scratchpad: a hidden workspace you can pop over anything
bind(mod .. " + S",         hl.dsp.workspace.toggle_special("scratch"))
bind(mod .. " + SHIFT + S", hl.dsp.window.move({ workspace = "special:scratch" }))

-------------------------------------------------- screenshots, clipboard, colour
bind("Print",                 run(s .. "/screenshot.sh area"))
bind("SHIFT + Print",         run(s .. "/screenshot.sh screen"))
bind(mod .. " + SHIFT + C",   run("hyprpicker -a"))  -- pick a colour, copies its hex
bind(mod .. " + SHIFT + V",   run(s .. "/clipboard.sh"))

-------------------------------------------------- session
bind(mod .. " + SHIFT + R",   hl.dsp.reload_config())
bind(mod .. " + SHIFT + E",   hl.dsp.exit())

-------------------------------------------------- media keys (work on the lock screen too)
bind("XF86AudioRaiseVolume",  vol("wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+"), { locked = true, repeating = true })
bind("XF86AudioLowerVolume",  vol("wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-"),      { locked = true, repeating = true })
bind("XF86AudioMute",         vol("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"),     { locked = true })
bind("XF86AudioMicMute",      run("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"),   { locked = true })
bind("XF86AudioPlay",         run("playerctl play-pause"), { locked = true })
bind("XF86AudioPause",        run("playerctl play-pause"), { locked = true })
bind("XF86AudioNext",         run("playerctl next"),       { locked = true })
bind("XF86AudioPrev",         run("playerctl previous"),   { locked = true })
bind("XF86MonBrightnessUp",   run("brightnessctl -e4 -n2 set 5%+"), { locked = true, repeating = true })
bind("XF86MonBrightnessDown", run("brightnessctl -e4 -n2 set 5%-"), { locked = true, repeating = true })
