-- Eclipse: a Hyprland setup for emxn
-- Needs Hyprland 0.57 or newer (Lua config). Check with: hyprctl version
--
-- Each part lives in its own file under ~/.config/hypr/conf/.
-- After editing, reload with SUPER + SHIFT + R, then run `hyprctl configerrors`.

require("conf.programs")
require("conf.monitors")
require("conf.env")
require("conf.look")
require("conf.input")
require("conf.binds")
require("conf.rules")
require("conf.autostart")
