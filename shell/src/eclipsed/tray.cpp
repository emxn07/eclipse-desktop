#include "tray.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "dbus.hpp"

namespace {

constexpr const char* WATCHER      = "org.kde.StatusNotifierWatcher";
constexpr const char* WATCHER_PATH = "/StatusNotifierWatcher";
constexpr const char* ITEM         = "org.kde.StatusNotifierItem";

int m_register_item(sd_bus_message* m, void* ud, sd_bus_error*) { return static_cast<Tray*>(ud)->register_item(m); }
int m_register_host(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, ""); }

int p_items(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void* ud, sd_bus_error*) {
    sd_bus_message_open_container(reply, 'a', "s");
    for (auto& id : static_cast<Tray*>(ud)->ids()) sd_bus_message_append(reply, "s", id.c_str());
    return sd_bus_message_close_container(reply);
}
int p_host(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*, sd_bus_error*) {
    return sd_bus_message_append(reply, "b", 1);
}
int p_version(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*, sd_bus_error*) {
    return sd_bus_message_append(reply, "i", 0);
}

const sd_bus_vtable watcher_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "", m_register_item, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "", m_register_host, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as", p_items, 0, SD_BUS_VTABLE_PROPERTY_EMITS_INVALIDATION),
    SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b", p_host, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("ProtocolVersion", "i", p_version, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
    SD_BUS_VTABLE_END,
};

int on_name_owner_changed(sd_bus_message* m, void* ud, sd_bus_error*) {
    const char *name = "", *old_owner = "", *new_owner = "";
    if (sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) >= 0 && !*new_owner) static_cast<Tray*>(ud)->name_lost(name);
    return 0;
}

// An item said something about itself changed: fetch it again.
struct ItemRef {
    Tray*       tray;
    std::string id;
};
int on_item_signal(sd_bus_message*, void* ud, sd_bus_error*) {
    auto* ref = static_cast<ItemRef*>(ud);
    for (auto& it : ref->tray->items())
        if (it->id == ref->id) {
            ref->tray->refresh(*it);
            break;
        }
    return 0;
}
void free_ref(void* ud) { delete static_cast<ItemRef*>(ud); }

int on_properties(sd_bus_message* reply, void* ud, sd_bus_error*) {
    auto* ref = static_cast<ItemRef*>(ud);
    if (!sd_bus_message_is_method_error(reply, nullptr)) ref->tray->loaded(ref->id, reply);
    return 0;
}

bool readable(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

// The app's own icon folder: sometimes a loose file, sometimes a small theme tree.
std::string find_in_dir(const std::string& dir, const std::string& name) {
    if (dir.empty() || name.empty()) return "";
    for (const char* ext : {".png", ".svg"}) {
        if (readable(dir + "/" + name + ext)) return dir + "/" + name + ext;
        for (const char* size : {"24x24", "22x22", "32x32", "48x48", "scalable", "16x16", "64x64"})
            for (const char* kind : {"apps", "status", "panel"}) {
                std::string p = dir + "/hicolor/" + size + "/" + kind + "/" + name + ext;
                if (readable(p)) return p;
            }
    }
    return "";
}

} // namespace

Tray::Tray(sd_bus* bus, int icon_px) : m_bus(bus), m_icons(icon_px) {
    if (!m_bus) return;
    if (sd_bus_add_object_vtable(m_bus, &m_object, WATCHER_PATH, WATCHER, watcher_vtable, this) < 0) return;
    if (sd_bus_request_name(m_bus, WATCHER, 0) < 0) {
        fprintf(stderr, "eclipse: another program is already the system tray, so the bar's tray stays empty\n");
        sd_bus_slot_unref(m_object);
        m_object = nullptr;
        return;
    }
    m_watcher = true;
    sd_bus_match_signal(m_bus, &m_names, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged",
                        on_name_owner_changed, this);
    sd_bus_emit_signal(m_bus, WATCHER_PATH, WATCHER, "StatusNotifierHostRegistered", "");
}

Tray::~Tray() {
    for (auto& it : m_items) {
        if (it->signals) sd_bus_slot_unref(it->signals);
        drop_icon(*it);
    }
    if (m_names) sd_bus_slot_unref(m_names);
    if (m_object) sd_bus_slot_unref(m_object);
    if (m_watcher) sd_bus_release_name(m_bus, WATCHER);
}

std::vector<std::string> Tray::ids() const {
    std::vector<std::string> out;
    for (auto& it : m_items) out.push_back(it->id);
    return out;
}

Tray::Item* Tray::find(const std::string& id) {
    for (auto& it : m_items)
        if (it->id == id) return it.get();
    return nullptr;
}

int Tray::register_item(sd_bus_message* m) {
    const char* arg = "";
    if (sd_bus_message_read(m, "s", &arg) < 0) return -EINVAL;
    const char* sender = sd_bus_message_get_sender(m);
    if (!sender) return -EINVAL;
    // Either a bus name (the object is at the standard path) or an object path (the name is the sender's)
    auto item     = std::make_unique<Item>();
    item->service = arg[0] == '/' ? sender : arg;
    item->path    = arg[0] == '/' ? arg : "/StatusNotifierItem";
    item->id      = item->service + item->path;
    if (!find(item->id)) {
        auto* ref = new ItemRef{this, item->id};
        sd_bus_match_signal(m_bus, &item->signals, item->service.c_str(), item->path.c_str(), ITEM, nullptr, on_item_signal, ref);
        if (item->signals) sd_bus_slot_set_destroy_callback(item->signals, free_ref);
        else delete ref;
        Item& added = *item;
        m_items.push_back(std::move(item));
        sd_bus_emit_signal(m_bus, WATCHER_PATH, WATCHER, "StatusNotifierItemRegistered", "s", added.id.c_str());
        refresh(added);
    }
    return sd_bus_reply_method_return(m, "");
}

void Tray::name_lost(const std::string& name) {
    bool any = false;
    for (auto it = m_items.begin(); it != m_items.end();) {
        if ((*it)->service != name) { ++it; continue; }
        sd_bus_emit_signal(m_bus, WATCHER_PATH, WATCHER, "StatusNotifierItemUnregistered", "s", (*it)->id.c_str());
        if ((*it)->signals) sd_bus_slot_unref((*it)->signals);
        drop_icon(**it);
        it  = m_items.erase(it);
        any = true;
    }
    if (any) changed();
}

// Ask the app for everything about its item. It answers when it gets round to it; a busy
// or frozen app never holds the bar up.
void Tray::refresh(Item& it) {
    auto*        ref  = new ItemRef{this, it.id};
    sd_bus_slot* slot = nullptr;
    if (sd_bus_call_method_async(m_bus, &slot, it.service.c_str(), it.path.c_str(), dbus::PROPERTIES, "GetAll", on_properties, ref, "s",
                                 ITEM) < 0) {
        delete ref;
        return;
    }
    sd_bus_slot_set_destroy_callback(slot, free_ref);
    sd_bus_slot_set_floating(slot, 1); // lives until the reply (or the timeout) and then cleans itself up
    sd_bus_slot_unref(slot);
}

void Tray::drop_icon(Item& it) {
    if (it.custom_pixels && it.icon) cairo_surface_destroy(it.icon);
    it.icon          = nullptr;
    it.custom_pixels = false;
}

void Tray::loaded(const std::string& id, sd_bus_message* reply) {
    Item* it = find(id);
    if (!it) return;
    // The reply is an a{sv}; walk it once for the plain values and once more for the pixels.
    dbus::Dict d;
    dbus::read_dict(reply, d);
    it->title     = d.str("Title", d.str("Id"));
    it->icon_name = d.str("AttentionIconName").empty() || d.str("Status") != "NeedsAttention" ? d.str("IconName") : d.str("AttentionIconName");
    it->icon_dir  = d.str("IconThemePath");
    it->status    = d.str("Status", "Active");
    it->menu      = d.str("Menu");
    it->menu_only = d.flag("ItemIsMenu");
    if (it->menu == "/") it->menu.clear();

    drop_icon(*it);
    if (!it->icon_name.empty()) {
        std::string file = find_in_dir(it->icon_dir, it->icon_name);
        it->icon         = m_icons.get(file.empty() ? it->icon_name : file);
    }
    if (!it->icon) {
        sd_bus_message_rewind(reply, 1);
        set_icon(*it, reply);
    }
    changed();
}

// IconPixmap: a(iiay), each one width, height and ARGB32 pixels in network byte order.
void Tray::set_icon(Item& it, sd_bus_message* m) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") <= 0) return;
    const int want = m_icons.px();
    int       bw = 0, bh = 0;
    std::string best;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key = "";
        sd_bus_message_read(m, "s", &key);
        if (!strcmp(key, "IconPixmap") && sd_bus_message_enter_container(m, 'v', "a(iiay)") > 0) {
            if (sd_bus_message_enter_container(m, 'a', "(iiay)") > 0) {
                while (sd_bus_message_enter_container(m, 'r', "iiay") > 0) {
                    int32_t     w = 0, h = 0;
                    const void* p = nullptr;
                    size_t      n = 0;
                    sd_bus_message_read(m, "ii", &w, &h);
                    sd_bus_message_read_array(m, 'y', &p, &n);
                    // the smallest one that is big enough, else the biggest there is
                    const bool ok     = w > 0 && h > 0 && n >= (size_t)w * h * 4;
                    const bool better = bw == 0 || (bw < want ? w > bw : (w >= want && w < bw));
                    if (ok && better) bw = w, bh = h, best.assign((const char*)p, (size_t)w * h * 4);
                    sd_bus_message_exit_container(m);
                }
                sd_bus_message_exit_container(m);
            }
            sd_bus_message_exit_container(m);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    if (bw <= 0) return;

    cairo_surface_t* src    = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
    unsigned char*   data   = cairo_image_surface_get_data(src);
    const int        stride = cairo_image_surface_get_stride(src);
    for (int y = 0; y < bh; y++) {
        auto*       row = reinterpret_cast<uint32_t*>(data + (size_t)y * stride);
        const auto* in  = reinterpret_cast<const unsigned char*>(best.data()) + (size_t)y * bw * 4;
        for (int x = 0; x < bw; x++) { // A R G B bytes, not premultiplied -> cairo's premultiplied native word
            const uint32_t a = in[x * 4], r = in[x * 4 + 1], g = in[x * 4 + 2], b = in[x * 4 + 3];
            row[x] = a << 24 | (r * a / 255) << 16 | (g * a / 255) << 8 | (b * a / 255);
        }
    }
    cairo_surface_mark_dirty(src);
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, want, want);
    cairo_t*         cr  = cairo_create(out);
    const double     s   = std::min((double)want / bw, (double)want / bh);
    cairo_translate(cr, (want - bw * s) / 2, (want - bh * s) / 2);
    cairo_scale(cr, s, s);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(src);
    it.icon          = out;
    it.custom_pixels = true;
}

// ------------------------------------------------------------------ clicks
// Sent without waiting for an answer: what the app does with a click is its own business.
void Tray::activate(const Item& it, int x, int y) {
    sd_bus_call_method_async(m_bus, nullptr, it.service.c_str(), it.path.c_str(), ITEM, "Activate", nullptr, nullptr, "ii", x, y);
    sd_bus_flush(m_bus);
}
void Tray::secondary(const Item& it, int x, int y) {
    sd_bus_call_method_async(m_bus, nullptr, it.service.c_str(), it.path.c_str(), ITEM, "SecondaryActivate", nullptr, nullptr, "ii", x, y);
    sd_bus_flush(m_bus);
}
void Tray::context_menu(const Item& it, int x, int y) {
    sd_bus_call_method_async(m_bus, nullptr, it.service.c_str(), it.path.c_str(), ITEM, "ContextMenu", nullptr, nullptr, "ii", x, y);
    sd_bus_flush(m_bus);
}
void Tray::scroll(const Item& it, int delta) {
    sd_bus_call_method_async(m_bus, nullptr, it.service.c_str(), it.path.c_str(), ITEM, "Scroll", nullptr, nullptr, "is", delta, "vertical");
    sd_bus_flush(m_bus);
}
