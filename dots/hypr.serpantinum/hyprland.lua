-- eclipse-serpantinum-profile (install-serpantinum.sh made this file and may update it; nothing else)
--
-- Serpantinum (github.com/ilyamiro/serpantinum) on your own Eclipse config. Every keybind, window
-- rule, look and setting is the one in ~/.config/hypr.eclipse (and your ~/.config/eclipse/user.lua
-- and hyprland.lua), so an Eclipse update changes this setup too. Only three programs are swapped:
--
--   apps.shell  serpantinumd start    bar, wallpaper, notifications, OSD, idle and locking
--   apps.msg    eclipse-serpantinum   your binds' requests, passed on to Serpantinum
--   apps.lock   serpantinum lock      Serpantinum's lock screen (SUPER + L)
--
-- Switch with:  eclipse-switch serpantinum --now   (back: eclipse-switch eclipse --now)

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
        apps.shell   = bin .. "serpantinumd start"
        apps.msg     = bin .. "eclipse-serpantinum"
        apps.lock    = bin .. "serpantinum lock"
        apps.scripts = eclipse .. "scripts"   -- ~/.config/hypr is this folder now, so point at Eclipse's
    end
    return mod
end

dofile(eclipse .. "hyprland.lua")
require = real_require
