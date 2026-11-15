-- Keyboard, mouse, touchpad and gestures: your settings from the old setup.
local vars = require("variables")
local fn   = require("utils.functions")

hl.config({
    input = {
        kb_layout          = vars.keyboardLayout,
        kb_variant         = vars.keyboardVariant,
        numlock_by_default = false,
        repeat_delay       = 250,
        repeat_rate        = 35,
        focus_on_close     = 1,

        touchpad = {
            natural_scroll       = true,
            disable_while_typing = vars.touchpadDisableTyping,
            scroll_factor        = vars.touchpadScrollFactor,
        },
    },

    binds = {
        scroll_event_delay = 0,
    },

    cursor = {
        hotspot_padding = 1,
    },

    gestures = {
        workspace_swipe_distance                 = 700,
        workspace_swipe_cancel_ratio             = 0.15,
        workspace_swipe_min_speed_to_force       = 5,
        workspace_swipe_direction_lock           = true,
        workspace_swipe_direction_lock_threshold = 10,
        workspace_swipe_create_new               = true,
    },
})

-- 4 fingers sideways: switch workspace. 3 up/down: scratchpad. 4 down: sleep.
hl.gesture({ fingers = vars.workspaceSwipeFingers, direction = "horizontal", action = "workspace" })
hl.gesture({ fingers = vars.gestureFingers, direction = "up", action = "special", workspace_name = "special" })
hl.gesture({ fingers = vars.gestureFingers, direction = "down", action = fn.toggle("specialws") })
hl.gesture({
    fingers   = vars.gestureFingersMore,
    direction = "down",
    action    = function() hl.exec_cmd(vars.sleepGestureCmd) end,
})
