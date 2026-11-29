-- eclipse-caelestia-profile (install-caelestia.sh made this file and may update it; nothing else)
--
-- Caelestia's shell on your own Eclipse config. Every keybind, window rule, look and setting is
-- the one in ~/.config/hypr.eclipse (and your ~/.config/eclipse/user.lua and hyprland.lua), so
-- an Eclipse update changes this setup too. Only three programs are swapped:
--
--   apps.shell  caelestia shell -d         bar, wallpaper, notifications, OSD, idle and locking
--   apps.msg    eclipse-caelestia          your binds' requests, passed on to Caelestia
--   apps.lock   caelestia shell lock lock  Caelestia's lock screen (SUPER + L)
--
-- Switch with:  eclipse-switch caelestia --now   (back: eclipse-switch eclipse --now)

local home    = os.getenv("HOME")
local cfg     = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
local eclipse = cfg .. "/hypr.eclipse/"
local bin     = home .. "/.local/bin/"

-- Eclipse's modules (variables, conf.*, utils.*) come from hypr.eclipse
package.path = eclipse .. "?.lua;" .. package.path

-- Right after Eclipse fills in `apps` (and before its binds read it), swap the three programs.
local real_require = require
require = function(name)
    local mod = real_require(name)
    if name == "conf.programs" and type(apps) == "table" then
        apps.shell   = "caelestia shell -d"
        apps.msg     = bin .. "eclipse-caelestia"
        apps.lock    = "caelestia shell lock lock"
        apps.scripts = eclipse .. "scripts"   -- ~/.config/hypr is this folder now, so point at Eclipse's
    end
    return mod
end

dofile(eclipse .. "hyprland.lua")
require = real_require

-- Caelestia's layers (from its own Hyprland config)
hl.layer_rule({ match = { namespace = "caelestia-(border-exclusion|area-picker)" }, no_anim = true })
hl.layer_rule({ match = { namespace = "caelestia-(drawers|background)" }, animation = "fade" })
