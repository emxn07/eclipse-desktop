-- Eclipse: a light Hyprland desktop. Needs Hyprland 0.57+ (Lua config).
--
--   variables.lua       apps and every keybind
--   conf/binds.lua      what each key does
--   conf/look.lua       gaps, borders, blur, animations
--   conf/rules.lua      window rules
--   conf/autostart.lua  what starts with the session
--
-- Your own changes are safest in ~/.config/eclipse/ (an update never overwrites them):
--   user.lua      overrides for variables.lua, e.g.  return { keyboardLayout = "gb" }
--   hyprland.lua  extra Hyprland config: monitors, extra binds, env
--
-- After editing, reload with SUPER + SHIFT + R, then run `hyprctl configerrors`.

local home = os.getenv("HOME")
local mine = (os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")) .. "/eclipse/"

local function exists(path)
    local f = io.open(path)
    if f then f:close() end
    return f ~= nil
end

-- Personal overrides for variables.lua
if exists(mine .. "user.lua") then
    local overrides = dofile(mine .. "user.lua")
    if type(overrides) == "table" then
        local vars = require("variables")
        for k, v in pairs(overrides) do vars[k] = v end
    end
end

require("conf.programs")
require("conf.monitors")
require("conf.env")
require("conf.look")
require("conf.input")
require("conf.binds")
require("conf.rules")
require("conf.autostart")

-- Personal extra Hyprland config (monitors etc.)
if exists(mine .. "hyprland.lua") then dofile(mine .. "hyprland.lua") end
