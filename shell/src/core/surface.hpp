#pragma once
#include <cairo.h>
#include <xkbcommon/xkbcommon.h>

#include <functional>
#include <string>

#include "client.hpp"

// A surface drawn with cairo into shared-memory buffers: normally a wlr-layer-shell
// surface (bar, panels, wallpaper...), or a session-lock surface when Config::lock is set.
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
        // For surfaces that rarely change (wallpaper, desktop clock): hand each buffer's memory
        // back as soon as the compositor has taken its copy, instead of keeping it mapped.
        bool                      free_after_upload = false;
        bool                      click_through = false;   // pointer events pass to whatever is underneath
        // Draw a new frame only when the compositor says the last one was shown. Hyprland
        // doesn't say so for a surface that is covered, so a hidden animation costs nothing.
        bool                      paced = false;
        ext_session_lock_v1*      lock      = nullptr;      // set: be a lock-screen surface on `output`
        // One flat colour over the whole surface (straight r, g, b, a in 0..1). Where the compositor
        // supports it this needs no pixel buffer at all, however big the surface: a full-screen
        // click-catcher or dimmer for four bytes. Otherwise it is painted the ordinary way.
        bool                      solid = false;
        double                    solid_rgba[4] = {0, 0, 0, 0};
    };

    LayerSurface(Client& c, const Config& cfg);
    ~LayerSurface();
    LayerSurface(const LayerSurface&)            = delete;
    LayerSurface& operator=(const LayerSurface&) = delete;

    void set_size(int w, int h);
    void close(); // take it off screen now (the object stays, inert); the destructor does the same
    void set_margins(int top, int right, int bottom, int left);
    void set_anchor(uint32_t anchor); // which edges it hangs on (a card being dragged: top and left)
    void request_redraw() { m_dirty = true; }
    // From inside on_draw: draw again on the next frame (an animation). With `paced`, that is
    // one frame per screen refresh, and none while the surface is covered.
    void another_frame() { m_more = true; }
    void render();
    int  width() const { return m_w; }
    // On the overlay layer (popups, notifications): drawn and sent first when several surfaces
    // have changed at once, so a volume popup never waits for the bar's repaint
    bool urgent() const { return m_cfg.layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY; }
    bool dirty() const { return m_dirty; }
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
    std::function<void(bool alt_held)>                          on_modifiers; // a modifier key went down or up
    std::function<void()>                                       on_closed;
    std::function<void(int w, int h)>                           on_resize; // the compositor told us our size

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
    ext_session_lock_surface_v1* m_lock_surface = nullptr;
    wp_viewport*           m_viewport = nullptr; // solid surfaces: stretches the one pixel
    wl_buffer*             m_pixel    = nullptr;
    wl_callback*           m_frame    = nullptr; // paced: waiting for the compositor to show the last frame
  public:
    void frame_done();
  private:
    Buffer                 m_buf[2];
    BufferRef              m_ref[2] = {};
    int                    m_w = 0, m_h = 0;
    int                    m_scale     = 0; // 0 until the compositor tells us
    bool                   m_configured = false;
    bool                   m_dirty      = true;
    bool                   m_more       = false; // another_frame() was asked for during this draw
    int                    m_last       = -1;   // buffer most recently committed
    Rect                   m_hist[2];           // damage of the last two frames (a buffer can be two frames old)
    int                    m_hist_n     = 0;
};
