-- Window and layer rules

-- Ignore apps asking to maximise themselves
hl.window_rule({
    name           = "suppress-maximize",
    match          = { class = ".*" },
    suppress_event = "maximize",
})

-- Claude: a floating window in the middle of the screen
hl.window_rule({
    name   = "claude-window",
    match  = { class = "^eclipse-claude$" },
    float  = true,
    size   = "1000 680",
    center = true,
})

-- btop, nmtui and other quick tools opened from the bar
hl.window_rule({
    name   = "eclipse-tools",
    match  = { class = "^eclipse-float$" },
    float  = true,
    size   = "960 620",
    center = true,
})

-- Small dialogs that should never tile
for _, cls in ipairs({ "^pavucontrol$", "^org.pulseaudio.pavucontrol$", "^nm-connection-editor$",
                       "^blueman-manager$", "^xdg-desktop-portal-gtk$", "^hyprland-share-picker$" }) do
    hl.window_rule({ match = { class = cls }, float = true, center = true })
end
hl.window_rule({ match = { title = "^(Open File|Save File|Open Folder|File Upload).*" }, float = true, center = true })

-- Keep the screen awake while a video is fullscreen
hl.window_rule({ match = { fullscreen = true }, idle_inhibit = "fullscreen" })

-- Fix XWayland drag-and-drop glitches
hl.window_rule({
    name     = "fix-xwayland-drags",
    match    = { class = "^$", title = "^$", xwayland = true, float = true, fullscreen = false, pin = false },
    no_focus = true,
})

-- Blur behind the eclipse bar, launcher and notifications
for _, ns in ipairs({ "^eclipse-bar$", "^eclipse-launcher$", "^eclipse-notifications$" }) do
    hl.layer_rule({ match = { namespace = ns }, blur = true, ignore_alpha = 0.3 })
end
