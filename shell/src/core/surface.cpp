#include "surface.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

void layer_configure(void* data, zwlr_layer_surface_v1*, uint32_t serial, uint32_t w, uint32_t h) {
    static_cast<LayerSurface*>(data)->configure(serial, w, h);
}
void layer_closed(void* data, zwlr_layer_surface_v1*) {
    static_cast<LayerSurface*>(data)->closed();
}
const zwlr_layer_surface_v1_listener layer_listener = {layer_configure, layer_closed};

void frame_callback(void* data, wl_callback* cb, uint32_t) {
    wl_callback_destroy(cb);
    static_cast<LayerSurface*>(data)->frame_done();
}
const wl_callback_listener frame_listener = {frame_callback};

void lock_configure(void* data, ext_session_lock_surface_v1*, uint32_t serial, uint32_t w, uint32_t h) {
    static_cast<LayerSurface*>(data)->configure(serial, w, h);
}
const ext_session_lock_surface_v1_listener lock_listener = {lock_configure};

void surf_enter(void*, wl_surface*, wl_output*) {}
void surf_leave(void*, wl_surface*, wl_output*) {}
void surf_pref_scale(void* data, wl_surface*, int32_t s) {
    static_cast<LayerSurface*>(data)->set_preferred_scale(s);
}
void surf_pref_transform(void*, wl_surface*, uint32_t) {}
const wl_surface_listener surface_listener = {surf_enter, surf_leave, surf_pref_scale, surf_pref_transform};

void buf_release(void* data, wl_buffer*) {
    auto* ref = static_cast<LayerSurface::BufferRef*>(data);
    ref->owner->buffer_released(ref->idx);
}
const wl_buffer_listener buffer_listener = {buf_release};

} // namespace

LayerSurface::LayerSurface(Client& c, const Config& cfg) : m_client(c), m_cfg(cfg) {
    m_surface = wl_compositor_create_surface(c.compositor);
    wl_surface_add_listener(m_surface, &surface_listener, this);
    wl_surface_set_user_data(m_surface, this);

    if (cfg.click_through) {
        wl_region* none = wl_compositor_create_region(c.compositor);
        wl_surface_set_input_region(m_surface, none);
        wl_region_destroy(none);
    }
    if (cfg.lock) {
        m_lock_surface = ext_session_lock_v1_get_lock_surface(cfg.lock, m_surface, cfg.output->wl);
        ext_session_lock_surface_v1_add_listener(m_lock_surface, &lock_listener, this);
    } else {
        m_layer = zwlr_layer_shell_v1_get_layer_surface(c.layer_shell, m_surface, cfg.output ? cfg.output->wl : nullptr,
                                                        cfg.layer, cfg.ns);
        zwlr_layer_surface_v1_add_listener(m_layer, &layer_listener, this);
        zwlr_layer_surface_v1_set_anchor(m_layer, cfg.anchor);
        zwlr_layer_surface_v1_set_size(m_layer, cfg.width, cfg.height);
        zwlr_layer_surface_v1_set_exclusive_zone(m_layer, cfg.exclusive);
        zwlr_layer_surface_v1_set_margin(m_layer, cfg.margin_top, cfg.margin_right, cfg.margin_bottom, cfg.margin_left);
        zwlr_layer_surface_v1_set_keyboard_interactivity(m_layer, cfg.keyboard);
    }
    m_w = cfg.width;
    m_h = cfg.height;
    if (!cfg.lock) wl_surface_commit(m_surface); // a lock surface must not commit before its first configure
    c.surfaces.push_back(this);
}

LayerSurface::~LayerSurface() { close(); }

void LayerSurface::close() {
    auto& v = m_client.surfaces;
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
    if (m_client.pointer_focus == this) m_client.pointer_focus = nullptr;
    if (m_client.keyboard_focus == this) m_client.keyboard_focus = nullptr;
    for (auto& b : m_buf) free_buffer(b);
    if (m_frame) wl_callback_destroy(m_frame);
    m_frame = nullptr;
    if (m_viewport) wp_viewport_destroy(m_viewport);
    if (m_pixel) wl_buffer_destroy(m_pixel);
    if (m_layer) zwlr_layer_surface_v1_destroy(m_layer);
    if (m_lock_surface) ext_session_lock_surface_v1_destroy(m_lock_surface);
    if (m_surface) wl_surface_destroy(m_surface);
    m_viewport = nullptr, m_pixel = nullptr, m_layer = nullptr, m_lock_surface = nullptr, m_surface = nullptr;
    m_configured = false;
}

void LayerSurface::set_size(int w, int h) {
    if (!m_layer || (w == m_cfg.width && h == m_cfg.height)) return;
    m_cfg.width  = w;
    m_cfg.height = h;
    zwlr_layer_surface_v1_set_size(m_layer, w, h);
    wl_surface_commit(m_surface);
    m_configured = false; // wait for the new configure before drawing
    m_dirty      = true;
}

void LayerSurface::set_anchor(uint32_t anchor) {
    if (!m_layer || anchor == m_cfg.anchor) return;
    m_cfg.anchor = anchor;
    zwlr_layer_surface_v1_set_anchor(m_layer, anchor);
    if (m_last >= 0 || m_pixel) wl_surface_commit(m_surface);
}

void LayerSurface::set_margins(int top, int right, int bottom, int left) {
    if (!m_layer || (top == m_cfg.margin_top && right == m_cfg.margin_right && bottom == m_cfg.margin_bottom && left == m_cfg.margin_left)) return;
    m_cfg.margin_top = top, m_cfg.margin_right = right, m_cfg.margin_bottom = bottom, m_cfg.margin_left = left;
    zwlr_layer_surface_v1_set_margin(m_layer, top, right, bottom, left);
    if (m_last >= 0 || m_pixel) wl_surface_commit(m_surface); // already on screen: move now. Otherwise it rides along with the first frame.
}

void LayerSurface::configure(uint32_t serial, uint32_t w, uint32_t h) {
    if (m_lock_surface) ext_session_lock_surface_v1_ack_configure(m_lock_surface, serial);
    else zwlr_layer_surface_v1_ack_configure(m_layer, serial);
    m_w          = w ? (int)w : m_cfg.width;
    m_h          = h ? (int)h : m_cfg.height;
    m_configured = true;
    m_dirty      = true;
    if (on_resize) on_resize(m_w, m_h);
    render();
}

void LayerSurface::closed() {
    if (on_closed) on_closed();
}

void LayerSurface::set_preferred_scale(int s) {
    if (s < 1 || s == m_scale) return;
    m_scale = s;
    m_dirty = true;
}

void LayerSurface::buffer_released(int idx) {
    m_buf[idx].busy = false;
    // The compositor has copied the pixels into its own texture; ours are no longer needed.
    if (m_cfg.free_after_upload) free_buffer(m_buf[idx]);
}

bool LayerSurface::make_buffer(Buffer& b, int w, int h) {
    free_buffer(b);
    const int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, w);
    b.size           = (size_t)stride * h;
    int fd           = memfd_create("eclipse-buffer", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)b.size) < 0) {
        perror("eclipse: buffer");
        if (fd >= 0) ::close(fd);
        return false;
    }
    b.data = mmap(nullptr, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (b.data == MAP_FAILED) {
        ::close(fd);
        b.data = nullptr;
        return false;
    }
    wl_shm_pool* pool = wl_shm_create_pool(m_client.shm, fd, (int32_t)b.size);
    b.wl              = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    ::close(fd);
    b.cairo = cairo_image_surface_create_for_data((unsigned char*)b.data, CAIRO_FORMAT_ARGB32, w, h, stride);
    b.w     = w;
    b.h     = h;
    b.busy  = false;
    return true;
}

void LayerSurface::free_buffer(Buffer& b) {
    if (b.cairo) cairo_surface_destroy(b.cairo);
    if (b.wl) wl_buffer_destroy(b.wl);
    if (b.data) munmap(b.data, b.size);
    b = Buffer{};
}

void LayerSurface::frame_done() { m_frame = nullptr; } // stays dirty, so the next loop draws

void LayerSurface::render() {
    if (m_frame) return; // paced: the last frame isn't on screen yet (or we're covered)
    if (!m_surface || !m_configured || !m_dirty || m_w <= 0 || m_h <= 0) return;

    if (m_cfg.solid && m_client.viewporter && m_client.single_pixel) {
        // One pixel of the colour (premultiplied, 32 bits a channel), stretched to our size.
        if (!m_pixel) {
            const double a  = m_cfg.solid_rgba[3];
            auto         ch = [a](double v) { return (uint32_t)(std::clamp(v * a, 0.0, 1.0) * 4294967295.0); };
            m_pixel = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(m_client.single_pixel, ch(m_cfg.solid_rgba[0]),
                                                                              ch(m_cfg.solid_rgba[1]), ch(m_cfg.solid_rgba[2]), ch(1.0));
            m_viewport = wp_viewporter_get_viewport(m_client.viewporter, m_surface);
        }
        wp_viewport_set_destination(m_viewport, m_w, m_h);
        wl_surface_attach(m_surface, m_pixel, 0, 0);
        wl_surface_damage_buffer(m_surface, 0, 0, 1, 1);
        wl_surface_commit(m_surface);
        m_dirty = false;
        return;
    }

    int scale = m_scale;
    if (scale < 1) scale = m_cfg.output ? m_cfg.output->scale : 1;
    if (scale < 1) scale = 1;
    const int bw = m_w * scale, bh = m_h * scale;

    int idx = -1;
    for (int i = 0; i < 2; i++)
        if (!m_buf[i].busy) { idx = i; break; }
    if (idx < 0) return; // both in use; we'll draw when one is released

    Buffer& b = m_buf[idx];
    if (b.w != bw || b.h != bh || !b.wl) {
        if (!make_buffer(b, bw, bh)) return;
        m_ref[idx] = {this, idx};
        wl_buffer_add_listener(b.wl, &buffer_listener, &m_ref[idx]);
    }

    // Work out what to repaint: everything, or just what changed
    int  dx = 0, dy = 0, dw = bw, dh = bh;
    bool partial = false;
    if (damage_hint) {
        Rect cur;
        if (damage_hint(m_w, m_h, cur.x, cur.y, cur.w, cur.h)) {
            Rect u = cur;
            for (int i = 0; i < m_hist_n; i++) { // this buffer may still show either of the last two frames
                double x1 = std::max(u.x + u.w, m_hist[i].x + m_hist[i].w), y1 = std::max(u.y + u.h, m_hist[i].y + m_hist[i].h);
                u.x = std::min(u.x, m_hist[i].x);
                u.y = std::min(u.y, m_hist[i].y);
                u.w = x1 - u.x;
                u.h = y1 - u.y;
            }
            m_hist[1] = m_hist[0];
            m_hist[0] = cur;
            m_hist_n  = std::min(2, m_hist_n + 1);
            if (b.drawn) {
                dx      = std::clamp((int)std::floor(u.x * scale) - 1, 0, bw);
                dy      = std::clamp((int)std::floor(u.y * scale) - 1, 0, bh);
                dw      = std::clamp((int)std::ceil((u.x + u.w) * scale) + 1, 0, bw) - dx;
                dh      = std::clamp((int)std::ceil((u.y + u.h) * scale) + 1, 0, bh) - dy;
                partial = true;
            }
        }
    }

    cairo_t* cr = cairo_create(b.cairo);
    if (partial) {
        cairo_rectangle(cr, dx, dy, dw, dh);
        cairo_clip(cr);
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, scale, scale);
    if (m_cfg.solid) { // no single-pixel buffers here: paint the colour like anything else
        cairo_set_source_rgba(cr, m_cfg.solid_rgba[0], m_cfg.solid_rgba[1], m_cfg.solid_rgba[2], m_cfg.solid_rgba[3]);
        cairo_paint(cr);
    }
    if (on_draw) on_draw(cr, m_w, m_h);
    cairo_destroy(cr);
    cairo_surface_flush(b.cairo);
    b.drawn = true;

    wl_surface_set_buffer_scale(m_surface, scale);
    wl_surface_attach(m_surface, b.wl, 0, 0);
    wl_surface_damage_buffer(m_surface, dx, dy, dw, dh);
    if (m_cfg.paced) {
        m_frame = wl_surface_frame(m_surface);
        wl_callback_add_listener(m_frame, &frame_listener, this);
    }
    wl_surface_commit(m_surface);
    b.busy  = true;
    m_dirty = m_more; // an animation asked for the next frame
    m_more  = false;
    m_last  = idx;
}
