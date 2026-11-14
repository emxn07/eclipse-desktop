-- Eclipse: a Hyprland setup for emxn. Needs Hyprland 0.57+ (Lua config).
--
-- Your keybinds and window behaviour are carried over from the caelestia/Noctalia
-- setup; the look, bar, wallpaper, launcher and notifications are Eclipse.
--
--   variables.lua       your apps and every keybind (change keys here)
--   conf/binds.lua      what each key does
--   conf/look.lua       gaps, borders, blur, animations
--   conf/rules.lua      window rules
--   conf/autostart.lua  what starts with the session
--
-- After editing, reload with SUPER + SHIFT + R, then run `hyprctl configerrors`.

local home = os.getenv("HOME")
package.path = package.path .. ";" .. home .. "/.config/caelestia/?.lua"

local function exists(path)
    local f = io.open(path)
    if f then f:close() end
    return f ~= nil
end

-- Optional overrides kept from the caelestia setup
if exists(home .. "/.config/caelestia/hypr-vars.lua") then
    local overrides = require("hypr-vars")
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

if exists(home .. "/.config/caelestia/hypr-user.lua") then require("hypr-user") end
