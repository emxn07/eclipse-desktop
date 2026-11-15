-- What the binds and autostart launch. The everyday apps come from variables.lua.
-- Kept in a global table so binds.lua and autostart.lua can read it.

local vars = require("variables")
local home = os.getenv("HOME")
local bin  = home .. "/.local/bin/"

apps = {
    terminal    = vars.terminal,
    browser     = vars.browser,
    editor      = vars.editor,
    fileManager = vars.fileExplorer,
    audio       = vars.audioSettings,
    launcher    = bin .. "eclipse-launch",
    power       = bin .. "eclipse-launch --power",
    claude      = "foot --app-id eclipse-claude " .. bin .. "claude",
    shell       = bin .. "eclipse-shell",            -- runs eclipsed (bar, wallpaper, notifications...) and restarts it if it crashes
    msg         = bin .. "eclipse-msg",              -- talks to eclipsed (volume keys, popups...)
    lock        = bin .. "eclipse-lock",             -- the lock screen (a second one refuses to start)
    scripts     = home .. "/.config/hypr/scripts",
}
