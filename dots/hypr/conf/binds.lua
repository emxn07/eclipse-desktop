-- Keybinds. The keys live in variables.lua; this file says what they do.
-- Every bind has a description: that's what SUPER + / (the shortcut list) shows.
-- A description like "Go to workspace|SUPER + 1…0" shows the part after | as the keys.

local vars = require("variables")
local fn   = require("utils.functions")
local s    = apps.scripts

-- Flags
local locked           = { locked = true }
local mouse            = { mouse = true }
local release          = { release = true }
local repeating        = { repeating = true }
local locked_repeating = { locked = true, repeating = true }

local function run(cmd) return hl.dsp.exec_cmd(cmd) end
-- The launcher and panels open through eclipsed, which keeps one pre-loaded (instant); if
-- eclipsed isn't running they are started directly
local function open(args) return run(apps.msg .. " launch" .. args .. " || " .. apps.launcher .. args) end
local function panel(name) return open(" --" .. name) end
-- Volume keys go straight to eclipsed, which changes the volume itself and shows the popup
-- (eclipse-msg takes about a millisecond). If eclipsed isn't running, wpctl still does the job.
local function vol(cmd, fallback) return run(apps.msg .. " " .. cmd .. " || " .. fallback) end
-- Brightness keys too: eclipsed asks logind to change it. Without eclipsed, brightnessctl does.
local function bright(cmd, fallback) return run(apps.msg .. " " .. cmd .. " || " .. fallback) end

local function normalise_keybind(key)
	return key:gsub("%s+", ""):lower()
end

local function valid_keybind(key)
	return type(key) == "string" and key:match("%S") ~= nil
end

local function repeating_unless_mouse(key)
	return not normalise_keybind(key):find("mouse", 1, true) and repeating or nil
end

local function flatten_keybinds(keybinds, keys)
	keys = keys or {}
	if type(keybinds) == "table" then
		for _, keybind in pairs(keybinds) do
			flatten_keybinds(keybind, keys)
		end
	elseif valid_keybind(keybinds) then
		keys[#keys + 1] = keybinds
	end
	return keys
end

-- bind(keys, action, flags, description); keys can be one string or a list
local function create_bind(keybinds, action, flags, desc)
	local get_flags = type(flags) == "function" and flags or function()
		return flags
	end
	for _, key in ipairs(flatten_keybinds(keybinds)) do
		local opts = {}
		for k, v in pairs(get_flags(key) or {}) do opts[k] = v end
		if desc then opts.description = desc end
		hl.bind(key, action, opts)
	end
end

local function extend_keybind(base, suffix)
	return valid_keybind(base) and base .. " + " .. suffix or nil
end

-------------------------------------------------- the essentials
local launcher_default = normalise_keybind("SUPER + SUPER_L")
create_bind(vars.kbLauncher, open(""), function(key)
	return normalise_keybind(key) == launcher_default and release or nil
end, "Open apps (type ? to ask Claude)")
create_bind("SUPER + Space", open(""), nil, "Open apps (type ? to ask Claude)")
create_bind("SUPER + slash", panel("keys"), nil, "Show all keyboard shortcuts")
create_bind(vars.kbShowPanels, panel("settings"), nil, "Settings")
create_bind(vars.kbShowSidebar, panel("notifications"), nil, "Notifications")
create_bind({ vars.kbSession, "SUPER + Escape" }, panel("power"), nil, "Power menu: lock, log out, restart, shut down")
create_bind(vars.kbLock, run(apps.lock), locked, "Lock the screen")
create_bind(vars.kbClearNotifs, run(apps.msg .. " notifications dismiss"), nil, "Dismiss notification popups")
create_bind("SUPER + SHIFT + B", run(apps.msg .. " bar toggle"), nil, "Show / hide the bar")
-- Caps Lock still works as usual; this only tells the shell to look (bar widget, popup)
create_bind("CAPS + Caps_Lock", run(apps.msg .. " lock-keys"), { release = true, non_consuming = true })
create_bind(vars.kbSleep, run(vars.sleepGestureCmd), locked, "Sleep")
create_bind("SUPER + A", run(apps.msg .. " claude || " .. apps.claude), nil, "Claude, in a floating window")
-- The agent (? in the launcher) with something attached: the text you selected, or an area you draw
create_bind("SUPER + SHIFT + A", run("eclipse-agent about selection"), nil, "Ask Claude about the selected text")
create_bind("SUPER + CTRL + A", run("eclipse-agent about screen"), nil, "Ask Claude about an area of the screen")

-------------------------------------------------- apps
create_bind({ vars.kbTerminal, "SUPER + Return" }, run(apps.terminal), nil, "Terminal")
create_bind({ vars.kbBrowser, "SUPER + B" }, run(apps.browser), nil, "Web browser")
create_bind(vars.kbFileExplorer, run(apps.fileManager), nil, "Files")
create_bind(vars.kbEditor, run(apps.editor), nil, "Text editor")
create_bind(vars.kbAudioSettings, panel("audio"), nil, "Sound settings")

-------------------------------------------------- windows
create_bind(vars.kbCloseWindow, hl.dsp.window.close(), nil, "Close the window")
create_bind(vars.kbWindowFullscreen, hl.dsp.window.fullscreen({ mode = "fullscreen" }), nil, "Fullscreen")
create_bind(vars.kbWindowBorderedFullscreen, hl.dsp.window.fullscreen({ mode = "maximized" }), nil, "Maximise")
create_bind(vars.kbToggleWindowFloating, hl.dsp.window.float(), nil, "Float / tile the window")
create_bind(vars.kbPinWindow, hl.dsp.window.pin(), nil, "Pin a floating window on every workspace")
create_bind(vars.kbCenterWindow, hl.dsp.window.center(), nil, "Centre a floating window")
create_bind("SUPER + J", hl.dsp.layout("togglesplit"), nil, "Flip the split direction")

for _, dir in ipairs({ "left", "right", "up", "down" }) do
	create_bind("SUPER + " .. dir, hl.dsp.focus({ direction = dir }), nil, "Move focus|SUPER + arrow keys")
	create_bind("SUPER + SHIFT + " .. dir, hl.dsp.window.move({ direction = dir }), nil, "Move the window|SUPER + SHIFT + arrow keys")
end

create_bind({ vars.kbMoveWindow, "SUPER + mouse:272" }, hl.dsp.window.drag(), mouse, "Drag a window|SUPER + left-drag")
create_bind({ vars.kbResizeWindow, "SUPER + mouse:273" }, hl.dsp.window.resize(), mouse, "Resize a window|SUPER + right-drag")
create_bind(vars.kbWindowDecreaseWidth, fn.resize_active_window(-10, 0), repeating, "Narrower|SUPER + -")
create_bind(vars.kbWindowIncreaseWidth, fn.resize_active_window(10, 0), repeating, "Wider|SUPER + =")
create_bind(vars.kbWindowDecreaseHeight, fn.resize_active_window(0, -10), repeating, "Shorter|SUPER + SHIFT + -")
create_bind(vars.kbWindowIncreaseHeight, fn.resize_active_window(0, 10), repeating, "Taller|SUPER + SHIFT + =")
create_bind(vars.kbNormalizeWindow, function()
	hl.dispatch(hl.dsp.window.resize(fn.resize_by_screen(55, 70)))
	hl.dispatch(hl.dsp.window.center())
end, nil, "Resize to a comfortable size and centre")
create_bind(vars.kbWindowPip, function()
	local a = hl.get_active_window()
	if a then
		local pip = fn.move_actions(a) or {}
		if not a.floating then
			table.insert(pip, 1, hl.dsp.window.float())
		end
		table.insert(pip, hl.dsp.window.pin({ action = "on", window = "address:" .. a.address }))
		for _, x in ipairs(pip) do
			hl.dispatch(x)
		end
	end
end, nil, "Picture-in-picture: shrink to the corner")

-- Groups (tabbed windows)
create_bind(vars.kbWindowCycleNext, open(" --windows"), repeating, "Switch windows (hold Alt, press Tab)")
create_bind(vars.kbWindowCyclePrev, open(" --windows --back"), repeating, "Switch windows, backwards")
create_bind(vars.kbToggleGroup, hl.dsp.group.toggle(), nil, "Tab windows together (group)")
create_bind(vars.kbUngroup, hl.dsp.window.move({ out_of_group = true }), nil, "Take the window out of its group")
create_bind(vars.kbWindowGroupCycleNext, hl.dsp.group.next(), repeating, "Next tab in a group")
create_bind(vars.kbWindowGroupCyclePrev, hl.dsp.group.prev(), repeating, "Previous tab in a group")
create_bind(vars.kbGroupLockActive, hl.dsp.group.lock(), nil, "Lock the group")

-------------------------------------------------- workspaces
for i = 1, 10 do
	local key = i % 10 -- 10 maps to key 0
	local first = i == 1
	create_bind(extend_keybind(vars.kbGoToWs, key), fn.wsaction("focus", "", i), nil,
		first and "Go to workspace 1–10|SUPER + 1…0" or nil)
	create_bind(extend_keybind(vars.kbMoveWinToWsSilent, key), fn.wsaction("move_silent", "", i), nil,
		first and "Send the window to a workspace|SUPER + SHIFT + 1…0" or nil)
	create_bind(extend_keybind(vars.kbMoveWinToWs, key), fn.wsaction("move", "", i), nil,
		first and "Move the window to a workspace and follow it|SUPER + ALT + 1…0" or nil)
	create_bind(extend_keybind(vars.kbGoToWsGroup, key), fn.wsaction("focus", "group", i), nil,
		first and "Go to workspace group 1–10|CTRL + SUPER + 1…0" or nil)
	create_bind(extend_keybind(vars.kbMoveWinToWsGroup, key), fn.wsaction("move", "group", i))
end
create_bind(vars.kbPrevWs, hl.dsp.focus({ workspace = "-1" }), repeating_unless_mouse, "Previous workspace")
create_bind(vars.kbNextWs, hl.dsp.focus({ workspace = "+1" }), repeating_unless_mouse, "Next workspace")
create_bind("SUPER + Tab", hl.dsp.focus({ workspace = "previous" }), nil, "Back to the last workspace")
create_bind(vars.kbPrevWsGroup, hl.dsp.focus({ workspace = "-10" }), repeating_unless_mouse)
create_bind(vars.kbNextWsGroup, hl.dsp.focus({ workspace = "+10" }), repeating_unless_mouse)
create_bind(vars.kbMoveWinToWsNext, hl.dsp.window.move({ workspace = "+1" }), repeating_unless_mouse, "Move the window one workspace right")
create_bind(vars.kbMoveWinToWsPrev, hl.dsp.window.move({ workspace = "-1" }), repeating_unless_mouse, "Move the window one workspace left")

-- Scratchpads: hidden workspaces that pop over everything
create_bind(vars.kbSpecialWs, fn.toggle("specialws"), nil, "Show / hide the scratchpad")
create_bind(vars.kbMoveWinToWsSpecial, hl.dsp.window.move({ workspace = "special:special" }), nil, "Send the window to the scratchpad")
create_bind(vars.kbMoveWinFromWsSpecial, hl.dsp.window.move({ workspace = "e+0" }), nil, "Bring the window back from the scratchpad")
create_bind(vars.kbSystemMonitorWs, fn.toggle("sysmon"), nil, "System monitor (btop)")
create_bind(vars.kbMusicWs, fn.toggle("music"), nil, "Music player workspace")
create_bind(vars.kbCommunicationWs, fn.toggle("communication"), nil, "Chat apps workspace")
create_bind(vars.kbTodoWs, fn.toggle("todo"), nil, "To-do workspace")

-------------------------------------------------- screenshots, recording, clipboard
create_bind(vars.kbScreenshot, run(apps.msg .. " screenshot area || " .. s .. "/screenshot.sh area"), locked, "Screenshot an area")
create_bind(vars.kbScreenshotRegion, run(apps.msg .. " screenshot area || " .. s .. "/screenshot.sh area"), nil, "Screenshot an area")
create_bind(vars.kbScreenshotFreeze, run(apps.msg .. " screenshot annotate || " .. s .. "/screenshot.sh annotate"), nil, "Screenshot an area and draw on it")
create_bind("SHIFT + Print", run(apps.msg .. " screenshot screen || " .. s .. "/screenshot.sh screen"), nil, "Screenshot the whole screen")
create_bind("ALT + Print", run(apps.msg .. " screenshot window"), nil, "Screenshot the focused window")
create_bind(vars.kbRecord, run(s .. "/record.sh screen"), nil, "Start / stop screen recording")
create_bind(vars.kbRecordSound, run(s .. "/record.sh screen sound"), nil, "Start / stop recording with sound")
create_bind(vars.kbRecordRegion, run(s .. "/record.sh area"), nil, "Start / stop recording an area")
create_bind(vars.kbColorPicker, run("hyprpicker -a"), nil, "Pick a colour from the screen (copies it)")
create_bind({ vars.kbClipboard, vars.kbClipboardDel, "SUPER + SHIFT + V" }, panel("clipboard"), nil,
	"Clipboard history (Delete removes an entry)")
create_bind(vars.kbEmoji, panel("emoji"), nil, "Emoji picker (Enter copies one)")
create_bind(
	vars.kbClipboardPasteLatest,
	run('sleep 0.5s && ydotool type -d 1 "$(cliphist list | head -1 | cliphist decode)"'),
	locked,
	"Type out the last thing you copied"
)

-------------------------------------------------- volume, brightness, media (work on the lock screen too)
local vstep = tostring(vars.volumeStep)
local bstep = tostring(vars.brightnessStep)
create_bind({ "F1", vars.kbVolumeMute, "XF86AudioMute" }, vol("volume mute", "wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"), locked, "Mute")
create_bind({ "F2", "XF86AudioLowerVolume" }, vol("volume down " .. vstep, "wpctl set-volume @DEFAULT_AUDIO_SINK@ " .. vstep .. "%-"), locked_repeating, "Volume down")
create_bind({ "F3", "XF86AudioRaiseVolume" }, vol("volume up " .. vstep, "wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ " .. vstep .. "%+"), locked_repeating, "Volume up")
create_bind({ "F4", "XF86AudioMicMute" }, vol("mic mute", "wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"), locked, "Mute the microphone")
create_bind({ "F5", "XF86MonBrightnessDown" }, bright("brightness down " .. bstep, "brightnessctl -e4 -n2 set " .. bstep .. "%-"), locked_repeating, "Screen dimmer")
create_bind({ "F6", "XF86MonBrightnessUp" }, bright("brightness up " .. bstep, "brightnessctl -e4 -n2 set " .. bstep .. "%+"), locked_repeating, "Screen brighter")
-- the media keys: eclipsed works the player the bar shows; playerctl (if installed) when it isn't running
create_bind({ vars.kbMediaToggle, "XF86AudioPlay", "XF86AudioPause" }, run(apps.msg .. " media play-pause || playerctl play-pause"), locked, "Play / pause music")
create_bind({ vars.kbMediaNext, "XF86AudioNext" }, run(apps.msg .. " media next || playerctl next"), locked, "Next track")
create_bind({ vars.kbMediaPrev, "XF86AudioPrev" }, run(apps.msg .. " media previous || playerctl previous"), locked, "Previous track")
create_bind({ vars.kbMediaStop, "XF86AudioStop" }, run(apps.msg .. " media stop || playerctl stop"), locked, "Stop music")

-------------------------------------------------- session
create_bind("SUPER + SHIFT + R", hl.dsp.reload_config(), nil, "Reload the Hyprland config")
create_bind(
	"SUPER + ALT + F12",
	run("notify-send -u low -a 'Eclipse' 'Test notification' 'Notifications are working.'"),
	nil,
	"Send a test notification"
)
