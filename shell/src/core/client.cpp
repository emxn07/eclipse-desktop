#include "client.hpp"

#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "surface.hpp"

namespace {

// ---------------------------------------------------------------- outputs
void out_geometry(void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {}
void out_mode(void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {}
void out_done(void* data, wl_output*) { static_cast<Output*>(data)->ready = true; }
void out_scale(void* data, wl_output*, int32_t s) { static_cast<Output*>(data)->scale = s; }
void out_name(void* data, wl_output*, const char* n) { static_cast<Output*>(data)->name = n; }
void out_desc(void*, wl_output*, const char*) {}
const wl_output_listener output_listener = {out_geometry, out_mode, out_done, out_scale, out_name, out_desc};

// ---------------------------------------------------------------- pointer
void ptr_enter(void* data, wl_pointer*, uint32_t serial, wl_surface* s, wl_fixed_t x, wl_fixed_t y) {
    auto* c           = static_cast<Client*>(data);
    c->pointer_focus  = c->find(s);
    c->pointer_serial = serial;
    c->ptr_x          = wl_fixed_to_double(x);
    c->ptr_y          = wl_fixed_to_double(y);
    if (c->cursor_device)
        wp_cursor_shape_device_v1_set_shape(c->cursor_device, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    if (c->pointer_focus && c->pointer_focus->on_motion) c->pointer_focus->on_motion(c->ptr_x, c->ptr_y);
}
void ptr_leave(void* data, wl_pointer*, uint32_t, wl_surface*) {
    auto* c = static_cast<Client*>(data);
    if (c->pointer_focus && c->pointer_focus->on_leave) c->pointer_focus->on_leave();
    c->pointer_focus = nullptr;
}
void ptr_motion(void* data, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
    auto* c  = static_cast<Client*>(data);
    c->ptr_x = wl_fixed_to_double(x);
    c->ptr_y = wl_fixed_to_double(y);
    if (c->pointer_focus && c->pointer_focus->on_motion) c->pointer_focus->on_motion(c->ptr_x, c->ptr_y);
}
void ptr_button(void* data, wl_pointer*, uint32_t, uint32_t, uint32_t button, uint32_t state) {
    auto* c = static_cast<Client*>(data);
    if (!c->pointer_focus) return;
    if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
        if (c->pointer_focus->on_release) c->pointer_focus->on_release(button, c->ptr_x, c->ptr_y);
        return;
    }
    if (c->pointer_focus->on_click) c->pointer_focus->on_click(button, c->ptr_x, c->ptr_y);
}
void ptr_axis(void* data, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t value) {
    auto* c = static_cast<Client*>(data);
    if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) return;
    c->scroll_acc += wl_fixed_to_double(value);
    c->scroll_pending = true;
}
void ptr_frame(void* data, wl_pointer*) {
    auto* c = static_cast<Client*>(data);
    if (!c->scroll_pending) return;
    c->scroll_pending = false;
    // One step per frame at most; touchpads send many small values, wheels send ~10-15.
    if (c->scroll_acc >= 6 || c->scroll_acc <= -6) {
        int dir       = c->scroll_acc > 0 ? 1 : -1;
        c->scroll_acc = 0;
        if (c->pointer_focus && c->pointer_focus->on_scroll) c->pointer_focus->on_scroll(dir, c->ptr_x, c->ptr_y);
    }
}
void ptr_axis_source(void*, wl_pointer*, uint32_t) {}
void ptr_axis_stop(void* data, wl_pointer*, uint32_t, uint32_t) { static_cast<Client*>(data)->scroll_acc = 0; }
void ptr_axis_discrete(void*, wl_pointer*, uint32_t, int32_t) {}
void ptr_axis_value120(void*, wl_pointer*, uint32_t, int32_t) {}
void ptr_axis_rel(void*, wl_pointer*, uint32_t, uint32_t) {}
const wl_pointer_listener pointer_listener = {ptr_enter,       ptr_leave,     ptr_motion,        ptr_button,
                                              ptr_axis,        ptr_frame,     ptr_axis_source,   ptr_axis_stop,
                                              ptr_axis_discrete, ptr_axis_value120, ptr_axis_rel};

// ---------------------------------------------------------------- keyboard
void kb_keymap(void* data, wl_keyboard*, uint32_t format, int32_t fd, uint32_t size) {
    auto* c = static_cast<Client*>(data);
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) { close(fd); return; }
    char* map = (char*)mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    xkb_keymap* km = xkb_keymap_new_from_string(c->xkb_ctx, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (!km) return;
    if (c->xkb_state_) xkb_state_unref(c->xkb_state_);
    if (c->xkb_keymap_) xkb_keymap_unref(c->xkb_keymap_);
    c->xkb_keymap_ = km;
    c->xkb_state_  = xkb_state_new(km);
}
void kb_enter(void* data, wl_keyboard*, uint32_t, wl_surface* s, wl_array*) {
    auto* c           = static_cast<Client*>(data);
    c->keyboard_focus = c->find(s);
}
void stop_repeat(Client* c) {
    c->repeat_key = 0;
    itimerspec off{};
    timerfd_settime(c->m_repeat_fd, 0, &off, nullptr);
}
void kb_leave(void* data, wl_keyboard*, uint32_t, wl_surface*) {
    auto* c = static_cast<Client*>(data);
    stop_repeat(c);
    auto* f           = c->keyboard_focus;
    c->keyboard_focus = nullptr;
    if (f && f->on_keyboard_leave) f->on_keyboard_leave();
}
void kb_key(void* data, wl_keyboard*, uint32_t, uint32_t, uint32_t key, uint32_t state) {
    auto* c = static_cast<Client*>(data);
    if (!c->xkb_state_) return;
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        c->send_key(key);
        if (xkb_keymap_key_repeats(c->xkb_keymap_, key + 8) && c->repeat_rate > 0) {
            c->repeat_key = key;
            itimerspec ts{};
            ts.it_value.tv_sec     = c->repeat_delay / 1000;
            ts.it_value.tv_nsec    = (c->repeat_delay % 1000) * 1000000L;
            ts.it_interval.tv_nsec = 1000000000L / c->repeat_rate;
            timerfd_settime(c->m_repeat_fd, 0, &ts, nullptr);
        }
    } else if (key == c->repeat_key) {
        stop_repeat(c);
    }
}
void kb_mods(void* data, wl_keyboard*, uint32_t, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
    auto* c = static_cast<Client*>(data);
    if (c->xkb_state_) xkb_state_update_mask(c->xkb_state_, dep, lat, lock, 0, 0, group);
    if (c->xkb_state_ && c->keyboard_focus && c->keyboard_focus->on_modifiers)
        c->keyboard_focus->on_modifiers(xkb_state_mod_name_is_active(c->xkb_state_, XKB_MOD_NAME_ALT, XKB_STATE_MODS_DEPRESSED) > 0);
}
void kb_repeat(void* data, wl_keyboard*, int32_t rate, int32_t delay) {
    auto* c         = static_cast<Client*>(data);
    c->repeat_rate  = rate;
    c->repeat_delay = delay;
}
const wl_keyboard_listener keyboard_listener = {kb_keymap, kb_enter, kb_leave, kb_key, kb_mods, kb_repeat};

// ---------------------------------------------------------------- seat
void seat_caps(void* data, wl_seat* seat, uint32_t caps) {
    auto* c = static_cast<Client*>(data);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !c->pointer) {
        c->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(c->pointer, &pointer_listener, c);
        if (c->cursor_mgr) c->cursor_device = wp_cursor_shape_manager_v1_get_pointer(c->cursor_mgr, c->pointer);
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !c->keyboard) {
        c->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(c->keyboard, &keyboard_listener, c);
    }
}
void seat_name(void*, wl_seat*, const char*) {}
const wl_seat_listener seat_listener = {seat_caps, seat_name};

// ---------------------------------------------------------------- registry
void reg_global(void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
    auto* c = static_cast<Client*>(data);
    if (!strcmp(iface, wl_compositor_interface.name)) {
        c->compositor_v = std::min<uint32_t>(version, 6);
        c->compositor   = (wl_compositor*)wl_registry_bind(reg, name, &wl_compositor_interface, c->compositor_v);
    } else if (!strcmp(iface, wl_shm_interface.name)) {
        c->shm = (wl_shm*)wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (!strcmp(iface, zwlr_layer_shell_v1_interface.name)) {
        c->layer_shell = (zwlr_layer_shell_v1*)wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface,
                                                                std::min<uint32_t>(version, 4));
    } else if (!strcmp(iface, wl_seat_interface.name) && !c->seat) {
        c->seat = (wl_seat*)wl_registry_bind(reg, name, &wl_seat_interface, std::min<uint32_t>(version, 7));
        wl_seat_add_listener(c->seat, &seat_listener, c);
    } else if (!strcmp(iface, ext_idle_notifier_v1_interface.name)) {
        c->idle_notifier = (ext_idle_notifier_v1*)wl_registry_bind(reg, name, &ext_idle_notifier_v1_interface, 1);
    } else if (!strcmp(iface, wp_viewporter_interface.name)) {
        c->viewporter = (wp_viewporter*)wl_registry_bind(reg, name, &wp_viewporter_interface, 1);
    } else if (!strcmp(iface, wp_single_pixel_buffer_manager_v1_interface.name)) {
        c->single_pixel = (wp_single_pixel_buffer_manager_v1*)wl_registry_bind(reg, name, &wp_single_pixel_buffer_manager_v1_interface, 1);
    } else if (!strcmp(iface, ext_session_lock_manager_v1_interface.name)) {
        c->lock_manager = (ext_session_lock_manager_v1*)wl_registry_bind(reg, name, &ext_session_lock_manager_v1_interface, 1);
    } else if (!strcmp(iface, wp_cursor_shape_manager_v1_interface.name)) {
        c->cursor_mgr = (wp_cursor_shape_manager_v1*)wl_registry_bind(reg, name, &wp_cursor_shape_manager_v1_interface, 1);
    } else if (!strcmp(iface, wl_output_interface.name)) {
        if (version < 4) {
            fprintf(stderr, "eclipse: wl_output v%u is too old (need 4)\n", version);
            return;
        }
        auto o         = std::make_unique<Output>();
        o->global_name = name;
        o->wl          = (wl_output*)wl_registry_bind(reg, name, &wl_output_interface, 4);
        wl_output_add_listener(o->wl, &output_listener, o.get());
        c->outputs.push_back(std::move(o));
    }
}
void reg_remove(void* data, wl_registry*, uint32_t name) {
    auto* c = static_cast<Client*>(data);
    for (auto it = c->outputs.begin(); it != c->outputs.end(); ++it) {
        if ((*it)->global_name != name) continue;
        if (c->on_output_removed) c->on_output_removed(it->get());
        wl_output_release((*it)->wl);
        c->outputs.erase(it);
        return;
    }
}
const wl_registry_listener registry_listener = {reg_global, reg_remove};

} // namespace

Client::~Client() {
    if (m_repeat_fd >= 0) close(m_repeat_fd);
    if (xkb_state_) xkb_state_unref(xkb_state_);
    if (xkb_keymap_) xkb_keymap_unref(xkb_keymap_);
    if (xkb_ctx) xkb_context_unref(xkb_ctx);
    if (display) wl_display_disconnect(display);
}

bool Client::connect(bool need_layer_shell) {
    display = wl_display_connect(nullptr);
    if (!display) {
        fprintf(stderr, "eclipse: can't connect to a Wayland compositor (is WAYLAND_DISPLAY set?)\n");
        return false;
    }
    xkb_ctx     = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    m_repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    m_registry  = wl_display_get_registry(display);
    wl_registry_add_listener(m_registry, &registry_listener, this);
    wl_display_roundtrip(display); // globals
    if (cursor_mgr && pointer && !cursor_device)
        cursor_device = wp_cursor_shape_manager_v1_get_pointer(cursor_mgr, pointer);
    wl_display_roundtrip(display); // output names, seat caps
    if (!compositor || !shm || (need_layer_shell && !layer_shell)) {
        fprintf(stderr, "eclipse: the compositor doesn't support wlr-layer-shell\n");
        return false;
    }
    return true; // outputs are announced from before_poll()
}

LayerSurface* Client::find(wl_surface* s) {
    for (auto* ls : surfaces)
        if (ls->wl() == s) return ls;
    return nullptr;
}

void Client::send_key(uint32_t key) {
    if (!keyboard_focus || !keyboard_focus->on_key || !xkb_state_) return;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(xkb_state_, key + 8);
    char         buf[64] = {};
    xkb_state_key_get_utf8(xkb_state_, key + 8, buf, sizeof buf);
    bool ctrl = xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
    keyboard_focus->on_key(sym, buf, ctrl);
}

void Client::on_repeat_timer() {
    uint64_t n = 0;
    if (read(m_repeat_fd, &n, sizeof n) != sizeof n) return;
    if (repeat_key) send_key(repeat_key);
}

void Client::before_poll() {
    // Outputs that finished advertising since the last loop get a callback once.
    static std::vector<Output*> announced;
    for (auto& o : outputs) {
        if (!o->ready) continue;
        bool seen = false;
        for (auto* a : announced) seen |= a == o.get();
        if (!seen) {
            announced.push_back(o.get());
            if (on_output_ready) on_output_ready(o.get());
        }
    }
    std::erase_if(announced, [this](Output* a) {
        for (auto& o : outputs) if (o.get() == a) return false;
        return true;
    });

    render_dirty();
    while (wl_display_prepare_read(display) != 0) wl_display_dispatch_pending(display);
    m_reading = true;
    wl_display_flush(display);
}

void Client::after_poll(bool readable) {
    if (m_reading) {
        if (readable) wl_display_read_events(display);
        else wl_display_cancel_read(display);
        m_reading = false;
    }
    wl_display_dispatch_pending(display);
    render_dirty();
    wl_display_flush(display);
}

void Client::render_dirty() {
    // copy: a draw callback may create or destroy surfaces
    auto list = surfaces;
    bool sent = false;
    for (auto* s : list)
        if (s->urgent() && s->dirty()) s->render(), sent = true;
    if (sent) wl_display_flush(display); // on its way before the rest is drawn
    for (auto* s : list)
        if (!s->urgent() || s->dirty()) s->render(); // (an urgent one still dirty: waiting on the compositor)
}

bool Client::shift_held() const {
    return xkb_state_ && xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
}
