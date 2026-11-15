-- The colours Hyprland uses (borders, groups, background).
--
-- eclipsed writes the current theme's colours to ~/.config/eclipse/theme/colors.lua whenever
-- the theme changes (eclipse.conf: theme, theme_mode, accent) and asks Hyprland to reload.
-- Until it has, or with theme_desktop = off, these Catppuccin Mocha values are used.

local colors = {
    base     = "1e1e2e",
    mantle   = "181825",
    crust    = "11111b",
    surface0 = "313244",
    surface1 = "45475a",
    overlay0 = "6c7086",
    text     = "cdd6f4",
    subtext  = "a6adc8",
    lavender = "b4befe",
    mauve    = "cba6f7",
    blue     = "89b4fa",
    teal     = "94e2d5",
    green    = "a6e3a1",
    yellow   = "f9e2af",
    red      = "f38ba8",
    peach    = "fab387",
}

local generated = (os.getenv("XDG_CONFIG_HOME") or (os.getenv("HOME") .. "/.config")) .. "/eclipse/theme/colors.lua"
local f = io.open(generated)
if f then
    f:close()
    local ok, theme = pcall(dofile, generated)
    if ok and type(theme) == "table" then
        for k, v in pairs(theme) do
            if type(v) == "string" and v:match("^%x%x%x%x%x%x$") then colors[k] = v end
        end
    end
end

return colors
