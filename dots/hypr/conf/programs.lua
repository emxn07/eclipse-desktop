-- Apps the keybinds launch. Change them here and every bind follows.
-- Kept in a global table so binds.lua and autostart.lua can read it.

local bin = os.getenv("HOME") .. "/.local/bin/"

apps = {
    terminal    = "foot",
    browser     = "zen-browser",          -- AUR: zen-browser-bin
    fileManager = "thunar",
    launcher    = bin .. "eclipse-launch",
    power       = bin .. "eclipse-launch --power",
    claude      = "foot --app-id eclipse-claude " .. bin .. "claude",
    editor      = "foot nvim",
    shell       = bin .. "eclipsed",
    scripts     = os.getenv("HOME") .. "/.config/hypr/scripts",
}
