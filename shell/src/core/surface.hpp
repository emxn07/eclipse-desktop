#pragma once
#include <cairo.h>
#include <xkbcommon/xkbcommon.h>

#include <functional>
#include <string>

#include "client.hpp"

// A wlr-layer-shell surface drawn with cairo into shared-memory buffers.
// Sizes are logical pixels; the buffer is scaled for HiDPI automatically.
class LayerSurface {
  public:
    struct Config {
        zwlr_layer_shell_v1_layer layer     = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
        uint32_t                  anchor    = 0;
        int                       width     = 0, height = 0;
        int                       exclusive = 0;
        int                       margin_top = 0, margin_right = 0, margin_bottom = 0, margin_left = 0;
        zwlr_layer_surface_v1_keyboard_interactivity keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE;
        const char*               ns        = "eclipse";
        Output*                   output    = nullptr; // nullptr: compositor picks
        bool                      keep_one_buffer = false; // for surfaces that rarely change (wallpaper)
    };

    LayerSurface(Client& c, const Config& cfg);
    ~LayerSurface();
    LayerSurface(const LayerSurface&)            = delete;
    LayerSurface& operator=(const LayerSurface&) = delete;

    void set_size(int w, int h);
    // Change size, reserved space and bottom margin together (the auto-hiding dock)
    void set_geometry(int w, int h, int exclusive, int margin_bottom);
    void request_redraw() { m_dirty = true; }
    void render();
    int  width() const { return m_w; }
    int  height() const { return m_h; }

    // Callbacks, all optional. Coordinates are logical.
    std::function<void(cairo_t*, int w, int h)>                 on_draw;
    std::function<void(double x, double y)>                     on_motion;
    std::function<void()>                                       on_leave;
    std::function<void(uint32_t button, double x, double y)>    on_click;
    std::function<void(uint32_t button, double x, double y)>    on_release; // for dragging
    std::function<void(int dir, double x, double y)>            on_scroll; // +1 down, -1 up
    std::function<void(xkb_keysym_t, const std::string& utf8, bool ctrl)> on_key;
    std::function<void()>                                       on_keyboard_leave;
    std::function<void()>                                       on_closed;

    // Optional: the part of the surface that may have changed since last time (logical px).
    // Only that area is cleared, redrawn and sent to the compositor; return false to redraw it all.
    // Worth it for big, mostly-empty surfaces like the full-screen panel layer.
    std::function<bool(int w, int h, double& x, double& y, double& dw, double& dh)> damage_hint;

    // internal, used by listeners
    void configure(uint32_t serial, uint32_t w, uint32_t h);
    void closed();
    void set_preferred_scale(int s);
    void buffer_released(int idx);
    Output*     output() const { return m_cfg.output; }
    struct BufferRef {
        LayerSurface* owner;
        int           idx;
    };
    wl_surface* wl() const { return m_surface; }

  private:
    struct Buffer {
        wl_buffer*       wl    = nullptr;
        cairo_surface_t* cairo = nullptr;
        void*            data  = nullptr;
        size_t           size  = 0;
        int              w = 0, h = 0;
        bool             busy  = false;
        bool             drawn = false; // painted in full at least once
    };
    struct Rect {
        double x = 0, y = 0, w = 0, h = 0;
    };
    bool make_buffer(Buffer& b, int w, int h);
    void free_buffer(Buffer& b);

    Client&                m_client;
    Config                 m_cfg;
    wl_surface*            m_surface = nullptr;
    zwlr_layer_surface_v1* m_layer   = nullptr;
    Buffer                 m_buf[2];
    BufferRef              m_ref[2] = {};
    int                    m_w = 0, m_h = 0;
    int                    m_scale     = 0; // 0 until the compositor tells us
    bool                   m_configured = false;
    bool                   m_dirty      = true;
    int                    m_last       = -1;   // buffer most recently committed
    Rect                   m_hist[2];           // damage of the last two frames (a buffer can be two frames old)
    int                    m_hist_n     = 0;
};
