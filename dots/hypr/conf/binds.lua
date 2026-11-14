-- Keybinds. The keys themselves live in variables.lua and are the same as your old setup;
-- anything that used to call Noctalia now calls a small local tool instead.
-- Eclipse's own extras are at the bottom, on keys your setup didn't use.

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
-- Tell eclipsed to re-read the volume right away after a volume key
local function vol(cmd) return run(cmd .. " && pkill -USR1 -x eclipsed") end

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

local function create_bind(keybinds, action, flags)
	local get_flags = type(flags) == "function" and flags or function()
		return flags
	end
	for _, key in ipairs(flatten_keybinds(keybinds)) do
		hl.bind(key, action, get_flags(key))
	end
end

local function extend_keybind(base, suffix)
	return valid_keybind(base) and base .. " + " .. suffix or nil
end

-------------------------------------------------- launcher, session, lock
-- Tapping SUPER on its own opens the launcher (type ? in it to ask Claude)
local launcher_default = normalise_keybind("SUPER + SUPER_L")
create_bind(vars.kbLauncher, run(apps.launcher), function(key)
	return normalise_keybind(key) == launcher_default and release or nil
end)

create_bind(vars.kbShowPanels, run(apps.editor .. " " .. os.getenv("HOME") .. "/.config/hypr"))
create_bind(vars.kbLock, run(apps.lock), locked)
create_bind(vars.kbSession, run(apps.power))
create_bind(vars.kbClearNotifs, run("pkill -RTMIN+1 -x eclipsed"))
create_bind(vars.kbSleep, run(vars.sleepGestureCmd), locked)

-------------------------------------------------- workspaces
for i = 1, 10 do
	local key = i % 10 -- 10 maps to key 0
	create_bind(extend_keybind(vars.kbGoToWs, key), fn.wsaction("focus", "", i))
	create_bind(extend_keybind(vars.kbMoveWinToWs, key), fn.wsaction("move", "", i))
	create_bind(extend_keybind(vars.kbGoToWsGroup, key), fn.wsaction("focus", "group", i))
	create_bind(extend_keybind(vars.kbMoveWinToWsGroup, key), fn.wsaction("move", "group", i))
	create_bind(extend_keybind(vars.kbMoveWinToWsSilent, key), fn.wsaction("move_silent", "", i))
end

-- Go to workspace -1/+1
create_bind(vars.kbPrevWs, hl.dsp.focus({ workspace = "-1" }), repeating_unless_mouse)
create_bind(vars.kbNextWs, hl.dsp.focus({ workspace = "+1" }), repeating_unless_mouse)

-- Go to workspace group -1/+1
create_bind(vars.kbPrevWsGroup, hl.dsp.focus({ workspace = "-10" }), repeating_unless_mouse)
create_bind(vars.kbNextWsGroup, hl.dsp.focus({ workspace = "+10" }), repeating_unless_mouse)

-- Move window to workspace -1/+1
create_bind(vars.kbMoveWinToWsNext, hl.dsp.window.move({ workspace = "+1" }), repeating_unless_mouse)
create_bind(vars.kbMoveWinToWsPrev, hl.dsp.window.move({ workspace = "-1" }), repeating_unless_mouse)

-- Move window to/from special workspace
create_bind(vars.kbMoveWinToWsSpecial, hl.dsp.window.move({ workspace = "special:special" }))
create_bind(vars.kbMoveWinFromWsSpecial, hl.dsp.window.move({ workspace = "e+0" }))

-------------------------------------------------- window groups
create_bind(vars.kbWindowCycleNext, hl.dsp.window.cycle_next(), repeating)
create_bind(vars.kbWindowCyclePrev, hl.dsp.window.cycle_next({ next = false }), repeating)
create_bind(vars.kbWindowGroupCycleNext, hl.dsp.group.next(), repeating)
create_bind(vars.kbWindowGroupCyclePrev, hl.dsp.group.prev(), repeating)
create_bind(vars.kbToggleGroup, hl.dsp.group.toggle())
create_bind(vars.kbUngroup, hl.dsp.window.move({ out_of_group = true }))
create_bind(vars.kbGroupLockActive, hl.dsp.group.lock())

-------------------------------------------------- windows
for _, dir in ipairs({ "left", "right", "up", "down" }) do
	create_bind("SUPER + " .. dir, hl.dsp.focus({ direction = dir }))
	create_bind("SUPER + SHIFT + " .. dir, hl.dsp.window.move({ direction = dir }))
end

create_bind(vars.kbWindowDecreaseWidth, fn.resize_active_window(-10, 0), repeating)
create_bind(vars.kbWindowIncreaseWidth, fn.resize_active_window(10, 0), repeating)
create_bind(vars.kbWindowDecreaseHeight, fn.resize_active_window(0, -10), repeating)
create_bind(vars.kbWindowIncreaseHeight, fn.resize_active_window(0, 10), repeating)

create_bind({ vars.kbMoveWindow, "SUPER + mouse:272" }, hl.dsp.window.drag(), mouse)
create_bind({ vars.kbResizeWindow, "SUPER + mouse:273" }, hl.dsp.window.resize(), mouse)
create_bind(vars.kbCenterWindow, hl.dsp.window.center())
create_bind(vars.kbNormalizeWindow, function()
	hl.dispatch(hl.dsp.window.resize(fn.resize_by_screen(55, 70)))
	hl.dispatch(hl.dsp.window.center())
end)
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
end)
create_bind(vars.kbPinWindow, hl.dsp.window.pin())
create_bind(vars.kbWindowFullscreen, hl.dsp.window.fullscreen({ mode = "fullscreen" }))
create_bind(vars.kbWindowBorderedFullscreen, hl.dsp.window.fullscreen({ mode = "maximized" }))
create_bind(vars.kbToggleWindowFloating, hl.dsp.window.float())
create_bind(vars.kbCloseWindow, hl.dsp.window.close())

-------------------------------------------------- special workspaces
create_bind(vars.kbSpecialWs, fn.toggle("specialws"))
create_bind(vars.kbSystemMonitorWs, fn.toggle("sysmon"))
create_bind(vars.kbMusicWs, fn.toggle("music"))
create_bind(vars.kbCommunicationWs, fn.toggle("communication"))
create_bind(vars.kbTodoWs, fn.toggle("todo"))

-------------------------------------------------- apps
create_bind(vars.kbTerminal, run(apps.terminal))
create_bind(vars.kbBrowser, run(apps.browser))
create_bind(vars.kbEditor, run(apps.editor))
create_bind(vars.kbFileExplorer, run(apps.fileManager))
create_bind(vars.kbAudioSettings, run(apps.audio))

-------------------------------------------------- screenshots, recording, colour
create_bind(vars.kbScreenshot, run(s .. "/screenshot.sh area"), locked)
create_bind(vars.kbScreenshotRegion, run(s .. "/screenshot.sh area"))
create_bind(vars.kbScreenshotFreeze, run(s .. "/screenshot.sh annotate"))

-- Recording still goes through the caelestia CLI (it works without the caelestia shell)
create_bind(vars.kbRecord, run("caelestia record"))
create_bind(vars.kbRecordSound, run("caelestia record -s"))
create_bind(vars.kbRecordRegion, run("caelestia record -r"))

create_bind(vars.kbColorPicker, run("hyprpicker -a"))

-------------------------------------------------- brightness (F5/F6 as before, plus the brightness keys)
local bstep = tostring(vars.brightnessStep)
create_bind({ "F5", "XF86MonBrightnessDown" }, run("brightnessctl -e4 -n2 set " .. bstep .. "%-"), locked_repeating)
create_bind({ "F6", "XF86MonBrightnessUp" }, run("brightnessctl -e4 -n2 set " .. bstep .. "%+"), locked_repeating)

-------------------------------------------------- media
create_bind({ vars.kbMediaToggle, "XF86AudioPlay", "XF86AudioPause" }, run("playerctl play-pause"), locked)
create_bind({ vars.kbMediaNext, "XF86AudioNext" }, run("playerctl next"), locked)
create_bind({ vars.kbMediaPrev, "XF86AudioPrev" }, run("playerctl previous"), locked)
create_bind({ vars.kbMediaStop, "XF86AudioStop" }, run("playerctl stop"), locked)

-------------------------------------------------- volume
local vstep = tostring(vars.volumeStep)
-- F1 = speaker mute, F2 = down, F3 = up, F4 = microphone mute
create_bind({ "F1", vars.kbVolumeMute, "XF86AudioMute" }, vol("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"), locked)
create_bind({ "F2", "XF86AudioLowerVolume" }, vol("wpctl set-volume @DEFAULT_AUDIO_SINK@ " .. vstep .. "%-"), locked_repeating)
create_bind({ "F3", "XF86AudioRaiseVolume" }, vol("wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ " .. vstep .. "%+"), locked_repeating)
create_bind({ "F4", "XF86AudioMicMute" }, run("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"), locked)

-------------------------------------------------- clipboard and emoji (caelestia CLI + fuzzel, as before)
create_bind(vars.kbClipboard, run("pkill fuzzel || caelestia clipboard"))
create_bind(vars.kbClipboardDel, run("pkill fuzzel || caelestia clipboard -d"))
create_bind(vars.kbEmoji, run("pkill fuzzel || caelestia emoji -p"))
create_bind(
	vars.kbClipboardPasteLatest,
	run('sleep 0.5s && ydotool type -d 1 "$(cliphist list | head -1 | cliphist decode)"'),
	locked
)

-- Test notification
create_bind(
	"SUPER + ALT + F12",
	run(
		"notify-send -u low -i dialog-information-symbolic 'Test notification' "
			.. [["Here's a really long message to test truncation and wrapping\nClick to dismiss it."]]
			.. " -a 'Shell'"
	)
)

-------------------------------------------------- Eclipse extras (keys you weren't using)
create_bind("SUPER + Return", run(apps.terminal))
create_bind("SUPER + Space", run(apps.launcher))
create_bind("SUPER + A", run(apps.claude))          -- Claude in a floating window
create_bind("SUPER + B", run(apps.browser))
create_bind("SUPER + Escape", run(apps.power))      -- lock / log out / suspend / reboot / shut down
create_bind("SUPER + Tab", hl.dsp.focus({ workspace = "previous" }))
create_bind("SUPER + J", hl.dsp.layout("togglesplit"))
create_bind("SHIFT + Print", run(s .. "/screenshot.sh screen"))
create_bind("SUPER + SHIFT + R", hl.dsp.reload_config())
