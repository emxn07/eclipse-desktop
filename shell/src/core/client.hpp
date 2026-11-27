#pragma once
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "cursor-shape-v1-client-protocol.h"
#include "ext-idle-notify-v1-client-protocol.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
// The protocol names one argument `namespace`, which is a C++ keyword.
#define namespace namespace_
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace

class LayerSurface;

struct Output {
    wl_output*  wl          = nullptr;
    uint32_t    global_name = 0;
    std::string name;          // e.g. "DP-1"; matches `hyprctl monitors`
    int         scale = 1;
    bool        ready = false; // first `done` received
};

// One connection to the compositor: globals, outputs, pointer and keyboard.
// Surfaces register themselves so input can be routed to them.
class Client {
  public:
    Client() = default;
    ~Client();
    Client(const Client&)            = delete;
    Client& operator=(const Client&) = delete;

    // need_layer_shell: false for the lock screen, which draws on session-lock surfaces instead
    bool connect(bool need_layer_shell = true);
    int  fd() const { return wl_display_get_fd(display); }
    int  repeat_fd() const { return m_repeat_fd; }

    // Call around poll(): before() flushes and prepares a read, after() reads and dispatches.
    void before_poll();
    void after_poll(bool readable);
    void on_repeat_timer();
    void render_dirty();
    // Shift held right now (asked during a key event, e.g. Shift + arrow moves instead of selects)
    bool shift_held() const;

    wl_display*          display       = nullptr;
    wl_compositor*       compositor    = nullptr;
    uint32_t             compositor_v  = 0;
    wl_shm*              shm           = nullptr;
    zwlr_layer_shell_v1* layer_shell   = nullptr;
    wl_seat*             seat          = nullptr;
    wl_pointer*          pointer       = nullptr;
    wl_keyboard*         keyboard      = nullptr;
    wp_cursor_shape_manager_v1* cursor_mgr    = nullptr;
    wp_cursor_shape_device_v1*  cursor_device = nullptr;
    ext_session_lock_manager_v1* lock_manager = nullptr; // only the lock screen uses it
    ext_idle_notifier_v1*        idle_notifier = nullptr; // "nobody has touched anything for N minutes"
    wp_viewporter*                      viewporter   = nullptr; // these two together: a surface of one
    wp_single_pixel_buffer_manager_v1*  single_pixel = nullptr; // colour, any size, with a 4-byte buffer

    std::vector<std::unique_ptr<Output>> outputs;
    std::function<void(Output*)>         on_output_ready;
    std::function<void(Output*)>         on_output_removed;

    // Input routing (internal, used by the listeners in client.cpp)
    std::vector<LayerSurface*> surfaces;
    LayerSurface*              pointer_focus  = nullptr;
    LayerSurface*              keyboard_focus = nullptr;
    double                     ptr_x = 0, ptr_y = 0;
    double                     scroll_acc     = 0;
    bool                       scroll_pending = false;
    uint32_t                   pointer_serial = 0;

    xkb_context* xkb_ctx    = nullptr;
    xkb_keymap*  xkb_keymap_ = nullptr;
    xkb_state*   xkb_state_ = nullptr;
    int32_t      repeat_rate = 25, repeat_delay = 400;
    uint32_t     repeat_key  = 0;
    int          m_repeat_fd = -1;

    void        send_key(uint32_t key);
    LayerSurface* find(wl_surface* s);

  private:
    wl_registry* m_registry = nullptr;
    bool         m_reading  = false;
};
