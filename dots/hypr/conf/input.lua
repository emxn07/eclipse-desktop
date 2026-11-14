hl.config({
    input = {
        kb_layout  = "gb",   -- UK keyboard
        kb_options = "caps:escape",   -- Caps Lock acts as Escape (handy in Neovim); delete this line to undo

        follow_mouse = 1,
        sensitivity  = 0,    -- -1.0 to 1.0; 0 leaves the mouse as it is
        accel_profile = "flat",

        repeat_rate  = 40,
        repeat_delay = 280,

        touchpad = {
            natural_scroll = true,
        },
    },
})

-- Three-finger swipe switches workspace (only matters on a laptop touchpad)
hl.gesture({
    fingers   = 3,
    direction = "horizontal",
    action    = "workspace",
})
