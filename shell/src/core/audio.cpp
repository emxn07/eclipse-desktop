#include "audio.hpp"

#include <algorithm>
#include <pipewire/extensions/metadata.h>
#include <pipewire/impl.h>
#include <pipewire/pipewire.h>
#include <poll.h>
#include <spa/param/audio/raw.h>
#include <spa/param/param.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/utils/result.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>

namespace {

struct Levels {
    std::vector<float> channels; // linear, one per channel
    bool               mute = false;
    bool               have = false;
};

// Volume and mute out of a Props object (a node's, or the one inside a device route).
void read_props(const spa_pod* pod, Levels& out) {
    if (!pod || !spa_pod_is_object(pod)) return;
    const spa_pod_prop* prop;
    SPA_POD_OBJECT_FOREACH((const spa_pod_object*)pod, prop) {
        if (prop->key == SPA_PROP_mute) {
            bool b = false;
            if (spa_pod_get_bool(&prop->value, &b) == 0) out.mute = b, out.have = true;
        } else if (prop->key == SPA_PROP_channelVolumes) {
            float    v[SPA_AUDIO_MAX_CHANNELS];
            uint32_t n = spa_pod_copy_array(&prop->value, SPA_TYPE_Float, v, SPA_AUDIO_MAX_CHANNELS);
            if (n > 0) out.channels.assign(v, v + n), out.have = true;
        }
    }
}

// PipeWire stores linear gain; people expect the cubic curve every Linux mixer shows.
int to_percent(const std::vector<float>& ch) {
    float top = 0;
    for (float c : ch) top = std::max(top, c);
    return (int)std::lround(std::cbrt(top) * 100.0);
}

const char* dict_get(const spa_dict* d, const char* key) { return d ? spa_dict_lookup(d, key) : nullptr; }

// {"name":"alsa_output..."} -> alsa_output...
std::string json_name(const char* value) {
    if (!value) return "";
    const char* k = strstr(value, "\"name\"");
    if (!k) return "";
    const char* a = strchr(k + 6, '"');
    if (!a) return "";
    const char* b = strchr(a + 1, '"');
    return b ? std::string(a + 1, b) : "";
}

} // namespace

struct Audio::Impl {
    struct Node {
        Impl*       owner = nullptr;
        uint32_t    id    = 0;
        pw_node*    proxy = nullptr;
        spa_hook    listener{};
        Kind        kind = Kind::Output;
        bool        stream = false; // an app's playback, not a device
        std::string name, description;
        std::string app, media, icon; // streams: application.name, media.name, application.icon-name
        int         device_id      = -1; // the card this node belongs to, if any
        int         profile_device = -1; // which of the card's routes drives it
        Levels      levels;
    };
    // Recording streams, cameras and screen casts, watched only for whether they are running
    struct Watched {
        enum Kind { Mic, Source, Receiver } kind = Mic; // Stream/Input/Audio, Video/Source, Stream/Input/Video
        Impl*       owner = nullptr;
        pw_node*    proxy = nullptr;
        spa_hook    listener{};
        std::string name, description, app;
        bool        monitor = false; // a recording of the speakers (cava, screen recorders), not a microphone
        bool        running = false;
    };
    struct Route {
        int      index = 0, device = 0;
        uint32_t direction = 0;
    };
    struct Card {
        Impl*              owner = nullptr;
        uint32_t           id    = 0;
        pw_device*         proxy = nullptr;
        spa_hook           listener{};
        std::vector<Route> routes; // the active ones
    };

    Audio&       self;
    pw_loop*     loop     = nullptr;
    pw_context*  context  = nullptr;
    pw_core*     core     = nullptr;
    pw_registry* registry = nullptr;
    pw_metadata* metadata = nullptr;
    spa_hook     core_listener{}, registry_listener{}, metadata_listener{};
    uint32_t     metadata_id = 0;
    int          sync_seq    = 0;
    bool         ready       = false;
    bool         dirty       = false; // something changed during this dispatch
    bool         lost        = false; // PipeWire went away; tear down after the dispatch
    std::string  default_name[2];     // by Kind
    std::map<uint32_t, std::unique_ptr<Node>> nodes;
    std::map<uint32_t, std::unique_ptr<Card>> cards;
    std::map<uint32_t, std::unique_ptr<Watched>> watched;

    explicit Impl(Audio& a) : self(a) {}

    void resync() {
        ready    = false;
        sync_seq = pw_core_sync(core, PW_ID_CORE, sync_seq);
    }

    Node* default_node(Kind k) {
        Node* first = nullptr;
        for (auto& [id, n] : nodes) {
            if (n->kind != k || n->stream) continue;
            if (!first) first = n.get();
            if (!default_name[(int)k].empty() && n->name == default_name[(int)k]) return n.get();
        }
        return first; // no session manager told us: the first one is as good a guess as any
    }

    // Reading and writing are deliberately different, the same way wpctl does it.
    //  - The level is READ from the node: PipeWire keeps a node's Props current whoever
    //    changes the volume, whereas a card does not re-announce its routes for that.
    //  - It is WRITTEN through the card's route when the node has one, because that is
    //    where the hardware mixer lives and where the session manager saves the setting.
    //    A node with no card behind it (virtual sinks, most Bluetooth) is written directly.
    Route* route_of(Node& n) {
        if (n.device_id < 0 || n.profile_device < 0) return nullptr;
        auto it = cards.find((uint32_t)n.device_id);
        if (it == cards.end()) return nullptr;
        const uint32_t dir = n.kind == Kind::Output ? SPA_DIRECTION_OUTPUT : SPA_DIRECTION_INPUT;
        for (auto& r : it->second->routes)
            if (r.device == n.profile_device && r.direction == dir) return &r;
        return nullptr;
    }

    Levels* levels_of(Node& n) { return n.levels.have ? &n.levels : nullptr; }

    void apply(Kind k, const std::function<void(Levels&)>& change) { apply_to(default_node(k), change); }

    void apply_to(Node* n, const std::function<void(Levels&)>& change) {
        if (!core || !n) return;
        Levels* cur = levels_of(*n);
        if (!cur) return;
        Levels next = *cur;
        change(next);
        if (next.channels.empty()) next.channels.assign(2, 0.f);

        uint8_t         buf[1024];
        spa_pod_builder b;
        spa_pod_builder_init(&b, buf, sizeof buf);
        const uint32_t nch = (uint32_t)next.channels.size();

        if (Route* r = route_of(*n)) {
            spa_pod_frame f[2];
            spa_pod_builder_push_object(&b, &f[0], SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_Route);
            spa_pod_builder_add(&b, SPA_PARAM_ROUTE_index, SPA_POD_Int(r->index), SPA_PARAM_ROUTE_device,
                                SPA_POD_Int(r->device), 0);
            spa_pod_builder_prop(&b, SPA_PARAM_ROUTE_props, 0);
            spa_pod_builder_push_object(&b, &f[1], SPA_TYPE_OBJECT_Props, SPA_PARAM_Route);
            spa_pod_builder_add(&b, SPA_PROP_mute, SPA_POD_Bool(next.mute), SPA_PROP_channelVolumes,
                                SPA_POD_Array(sizeof(float), SPA_TYPE_Float, nch, next.channels.data()), 0);
            spa_pod_builder_pop(&b, &f[1]);
            spa_pod_builder_add(&b, SPA_PARAM_ROUTE_save, SPA_POD_Bool(true), 0);
            auto* pod = (spa_pod*)spa_pod_builder_pop(&b, &f[0]);
            pw_device_set_param(cards[(uint32_t)n->device_id]->proxy, SPA_PARAM_Route, 0, pod);
        } else {
            auto* pod = (spa_pod*)spa_pod_builder_add_object(
                &b, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_mute, SPA_POD_Bool(next.mute),
                SPA_PROP_channelVolumes, SPA_POD_Array(sizeof(float), SPA_TYPE_Float, nch, next.channels.data()));
            pw_node_set_param(n->proxy, SPA_PARAM_Props, 0, pod);
        }
        n->levels = next; // ours is right immediately; PipeWire's confirmation follows and agrees
        self.dispatch();  // send it now
        if (self.on_change) self.on_change();
    }

    void teardown() {
        for (auto& [id, n] : nodes) {
            spa_hook_remove(&n->listener);
            pw_proxy_destroy((pw_proxy*)n->proxy);
        }
        nodes.clear();
        for (auto& [id, c] : cards) {
            spa_hook_remove(&c->listener);
            pw_proxy_destroy((pw_proxy*)c->proxy);
        }
        cards.clear();
        for (auto& [id, w] : watched) {
            spa_hook_remove(&w->listener);
            pw_proxy_destroy((pw_proxy*)w->proxy);
        }
        watched.clear();
        if (metadata) {
            spa_hook_remove(&metadata_listener);
            pw_proxy_destroy((pw_proxy*)metadata);
            metadata = nullptr;
        }
        if (registry) {
            spa_hook_remove(&registry_listener);
            pw_proxy_destroy((pw_proxy*)registry);
            registry = nullptr;
        }
        if (core) {
            spa_hook_remove(&core_listener);
            pw_core_disconnect(core);
            core = nullptr;
        }
        default_name[0].clear();
        default_name[1].clear();
        ready = false;
        lost  = false;
    }
};

namespace {

using Impl = Audio::Impl;

// ---------------------------------------------------------------- nodes
void node_info(void* data, const pw_node_info* info) {
    auto* n = static_cast<Impl::Node*>(data);
    if (!info || !(info->change_mask & PW_NODE_CHANGE_MASK_PROPS)) return;
    if (auto* v = dict_get(info->props, PW_KEY_APP_NAME)) n->app = v;
    if (auto* v = dict_get(info->props, PW_KEY_MEDIA_NAME)) n->media = v;
    if (auto* v = dict_get(info->props, PW_KEY_APP_ICON_NAME)) n->icon = v;
    if (auto* v = dict_get(info->props, PW_KEY_NODE_NAME)) n->name = v;
    if (auto* v = dict_get(info->props, PW_KEY_NODE_DESCRIPTION)) n->description = v;
    if (auto* v = dict_get(info->props, PW_KEY_DEVICE_ID)) n->device_id = atoi(v);
    if (auto* v = dict_get(info->props, "card.profile.device")) n->profile_device = atoi(v);
    n->owner->dirty = true;
}
void node_param(void* data, int, uint32_t id, uint32_t, uint32_t, const spa_pod* param) {
    auto* n = static_cast<Impl::Node*>(data);
    if (id != SPA_PARAM_Props) return;
    read_props(param, n->levels);
    n->owner->dirty = true;
}
const pw_node_events node_events = {
    .version = PW_VERSION_NODE_EVENTS,
    .info    = node_info,
    .param   = node_param,
};

void watched_props(Impl::Watched* w, const spa_dict* props) {
    if (auto* v = dict_get(props, PW_KEY_NODE_NAME)) w->name = v;
    if (auto* v = dict_get(props, PW_KEY_NODE_DESCRIPTION)) w->description = v;
    if (auto* v = dict_get(props, PW_KEY_APP_NAME)) w->app = v;
    if (auto* v = dict_get(props, PW_KEY_STREAM_CAPTURE_SINK)) w->monitor = !strcmp(v, "true");
    if (auto* v = dict_get(props, PW_KEY_TARGET_OBJECT)) w->monitor |= strstr(v, ".monitor") != nullptr;
}
void watched_info(void* data, const pw_node_info* info) {
    auto* w = static_cast<Impl::Watched*>(data);
    if (!info) return;
    if (info->change_mask & PW_NODE_CHANGE_MASK_PROPS) watched_props(w, info->props);
    if (info->change_mask & PW_NODE_CHANGE_MASK_STATE) w->running = info->state == PW_NODE_STATE_RUNNING;
    w->owner->dirty = true;
}
const pw_node_events watched_events = {
    .version = PW_VERSION_NODE_EVENTS,
    .info    = watched_info,
};

// ---------------------------------------------------------------- sound cards
void card_param(void* data, int, uint32_t id, uint32_t, uint32_t, const spa_pod* param) {
    auto* c = static_cast<Impl::Card*>(data);
    if (id != SPA_PARAM_Route || !param || !spa_pod_is_object(param)) return;
    Impl::Route r;
    const spa_pod_prop* prop;
    SPA_POD_OBJECT_FOREACH((const spa_pod_object*)param, prop) {
        switch (prop->key) {
            case SPA_PARAM_ROUTE_index: spa_pod_get_int(&prop->value, &r.index); break;
            case SPA_PARAM_ROUTE_device: spa_pod_get_int(&prop->value, &r.device); break;
            case SPA_PARAM_ROUTE_direction: spa_pod_get_id(&prop->value, &r.direction); break;
            default: break;
        }
    }
    // one active route per (direction, device): a newer one replaces the older
    std::erase_if(c->routes, [&](const Impl::Route& x) { return x.device == r.device && x.direction == r.direction; });
    c->routes.push_back(std::move(r));
    c->owner->dirty = true;
}
const pw_device_events card_events = {
    .version = PW_VERSION_DEVICE_EVENTS,
    .info    = nullptr,
    .param   = card_param,
};

// ---------------------------------------------------------------- defaults
int metadata_property(void* data, uint32_t, const char* key, const char*, const char* value) {
    auto* m = static_cast<Impl*>(data);
    if (!key) return 0;
    if (!strcmp(key, "default.audio.sink")) m->default_name[(int)Audio::Kind::Output] = json_name(value);
    else if (!strcmp(key, "default.audio.source")) m->default_name[(int)Audio::Kind::Input] = json_name(value);
    else return 0;
    m->dirty = true;
    return 0;
}
const pw_metadata_events metadata_events = {
    .version  = PW_VERSION_METADATA_EVENTS,
    .property = metadata_property,
};

// ---------------------------------------------------------------- registry
void registry_global(void* data, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* props) {
    auto* m = static_cast<Impl*>(data);
    if (!strcmp(type, PW_TYPE_INTERFACE_Node)) {
        const char* cls = dict_get(props, PW_KEY_MEDIA_CLASS);
        if (!cls) return;
        const bool mic = !strcmp(cls, "Stream/Input/Audio"), source = !strcmp(cls, "Video/Source"), receiver = !strcmp(cls, "Stream/Input/Video");
        if (mic || source || receiver) {
            auto w   = std::make_unique<Impl::Watched>();
            w->owner = m;
            w->kind  = mic ? Impl::Watched::Mic : source ? Impl::Watched::Source : Impl::Watched::Receiver;
            watched_props(w.get(), props);
            w->proxy = (pw_node*)pw_registry_bind(m->registry, id, type, PW_VERSION_NODE, 0);
            if (!w->proxy) return;
            pw_node_add_listener(w->proxy, &w->listener, &watched_events, w.get());
            m->watched[id] = std::move(w);
            m->dirty = true;
            m->resync();
            return;
        }
        bool out = !strcmp(cls, "Audio/Sink"), in = !strcmp(cls, "Audio/Source"), stream = !strcmp(cls, "Stream/Output/Audio");
        if (!out && !in && !stream) return;
        auto n    = std::make_unique<Impl::Node>();
        n->owner  = m;
        n->id     = id;
        n->kind   = in ? Audio::Kind::Input : Audio::Kind::Output;
        n->stream = stream;
        if (auto* v = dict_get(props, PW_KEY_APP_NAME)) n->app = v;
        if (auto* v = dict_get(props, PW_KEY_MEDIA_NAME)) n->media = v;
        if (auto* v = dict_get(props, PW_KEY_NODE_NAME)) n->name = v;
        if (auto* v = dict_get(props, PW_KEY_NODE_DESCRIPTION)) n->description = v;
        if (auto* v = dict_get(props, PW_KEY_DEVICE_ID)) n->device_id = atoi(v);
        n->proxy = (pw_node*)pw_registry_bind(m->registry, id, type, PW_VERSION_NODE, 0);
        if (!n->proxy) return;
        pw_node_add_listener(n->proxy, &n->listener, &node_events, n.get());
        uint32_t ids[] = {SPA_PARAM_Props};
        pw_node_subscribe_params(n->proxy, ids, 1);
        m->nodes[id] = std::move(n);
    } else if (!strcmp(type, PW_TYPE_INTERFACE_Device)) {
        const char* cls = dict_get(props, PW_KEY_MEDIA_CLASS);
        if (!cls || strcmp(cls, "Audio/Device")) return;
        auto c   = std::make_unique<Impl::Card>();
        c->owner = m;
        c->id    = id;
        c->proxy = (pw_device*)pw_registry_bind(m->registry, id, type, PW_VERSION_DEVICE, 0);
        if (!c->proxy) return;
        pw_device_add_listener(c->proxy, &c->listener, &card_events, c.get());
        uint32_t ids[] = {SPA_PARAM_Route};
        pw_device_subscribe_params(c->proxy, ids, 1);
        m->cards[id] = std::move(c);
    } else if (!strcmp(type, PW_TYPE_INTERFACE_Metadata)) {
        const char* name = dict_get(props, PW_KEY_METADATA_NAME);
        if (m->metadata || !name || strcmp(name, "default")) return;
        m->metadata = (pw_metadata*)pw_registry_bind(m->registry, id, type, PW_VERSION_METADATA, 0);
        if (!m->metadata) return;
        m->metadata_id = id;
        pw_metadata_add_listener(m->metadata, &m->metadata_listener, &metadata_events, m);
    } else {
        return;
    }
    m->dirty = true;
    m->resync(); // the new object's state arrives before this sync completes
}
void registry_global_remove(void* data, uint32_t id) {
    auto* m = static_cast<Impl*>(data);
    if (auto it = m->nodes.find(id); it != m->nodes.end()) {
        spa_hook_remove(&it->second->listener);
        pw_proxy_destroy((pw_proxy*)it->second->proxy);
        m->nodes.erase(it);
    } else if (auto iw = m->watched.find(id); iw != m->watched.end()) {
        spa_hook_remove(&iw->second->listener);
        pw_proxy_destroy((pw_proxy*)iw->second->proxy);
        m->watched.erase(iw);
    } else if (auto ic = m->cards.find(id); ic != m->cards.end()) {
        spa_hook_remove(&ic->second->listener);
        pw_proxy_destroy((pw_proxy*)ic->second->proxy);
        m->cards.erase(ic);
    } else if (m->metadata && id == m->metadata_id) {
        spa_hook_remove(&m->metadata_listener);
        pw_proxy_destroy((pw_proxy*)m->metadata);
        m->metadata = nullptr;
    } else {
        return;
    }
    m->dirty = true;
}
const pw_registry_events registry_events = {
    .version       = PW_VERSION_REGISTRY_EVENTS,
    .global        = registry_global,
    .global_remove = registry_global_remove,
};

// ---------------------------------------------------------------- core
void core_done(void* data, uint32_t id, int seq) {
    auto* m = static_cast<Impl*>(data);
    if (id == PW_ID_CORE && seq == m->sync_seq) m->ready = true;
}
void core_error(void* data, uint32_t id, int, int res, const char* message) {
    auto* m = static_cast<Impl*>(data);
    if (id != PW_ID_CORE || res != -EPIPE) return; // other errors are about one object, not the connection
    fprintf(stderr, "eclipse: lost PipeWire (%s); will reconnect\n", message ? message : spa_strerror(res));
    m->lost = true;
}
const pw_core_events core_events = {
    .version = PW_VERSION_CORE_EVENTS,
    .info    = nullptr,
    .done    = core_done,
    .ping    = nullptr,
    .error   = core_error,
};

} // namespace

Audio::Audio() : m(std::make_unique<Impl>(*this)) {}

Audio::~Audio() {
    m->teardown();
    if (m->context) pw_context_destroy(m->context);
    if (m->loop) pw_loop_destroy(m->loop);
}

bool Audio::connect() {
    if (m->core) return true;
    if (!m->loop) {
        pw_init(nullptr, nullptr);
        m->loop = pw_loop_new(nullptr);
        if (!m->loop) return false;
        // We only watch and change settings; no audio passes through us. So skip client.conf
        // (which starts a real-time thread and loads the stream modules) and load just the
        // two modules a control client needs: the wire protocol and the "default device" metadata.
        m->context = pw_context_new(m->loop,
                                    pw_properties_new(PW_KEY_CONFIG_NAME, "null", "context.num-data-loops", "0",
                                                      "context.modules.allow-empty", "true", nullptr),
                                    0);
        if (!m->context) return false;
        if (!pw_context_load_module(m->context, "libpipewire-module-protocol-native", nullptr, nullptr)) return false;
        pw_context_load_module(m->context, "libpipewire-module-metadata", nullptr, nullptr);
    }
    m->core = pw_context_connect(m->context, pw_properties_new(PW_KEY_APP_NAME, "Eclipse", nullptr), 0);
    if (!m->core) return false;
    pw_core_add_listener(m->core, &m->core_listener, &core_events, m.get());
    m->registry = pw_core_get_registry(m->core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(m->registry, &m->registry_listener, &registry_events, m.get());
    m->resync();
    dispatch();
    return true;
}

bool Audio::connected() const { return m->core != nullptr; }

int Audio::fd() const { return m->loop ? pw_loop_get_fd(m->loop) : -1; }

void Audio::dispatch() {
    if (!m->loop) return;
    pw_loop_enter(m->loop);
    while (pw_loop_iterate(m->loop, 0) > 0) {}
    pw_loop_leave(m->loop);
    if (m->lost) {
        m->teardown();
        m->dirty = true;
    }
    if (m->dirty) {
        m->dirty = false;
        if (on_change) on_change();
    }
}

bool Audio::wait_ready(int timeout_ms) {
    if (!m->core) return false;
    timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        dispatch();
        if (m->ready || !m->core) return m->ready;
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        long left = timeout_ms - ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) return false;
        pollfd p{fd(), POLLIN, 0};
        poll(&p, 1, (int)left);
    }
}

Audio::State Audio::state(Kind k) const {
    State s;
    auto* n = m->default_node(k);
    if (!n) return s;
    auto* l = m->levels_of(*n);
    if (!l) return s;
    s.ok      = true;
    s.percent = to_percent(l->channels);
    s.muted   = l->mute;
    return s;
}

void Audio::set_volume(Kind k, int percent) {
    percent = std::clamp(percent, 0, 100);
    m->apply(k, [percent](Levels& l) {
        const float want = std::pow(percent / 100.f, 3.f);
        float       top  = 0;
        for (float c : l.channels) top = std::max(top, c);
        // keep the left/right balance when there is one
        for (float& c : l.channels) c = top > 0 ? c / top * want : want;
    });
}

void Audio::change_volume(Kind k, int delta) {
    State s = state(k);
    if (s.ok) set_volume(k, s.percent + delta);
}

void Audio::set_mute(Kind k, bool muted) {
    m->apply(k, [muted](Levels& l) { l.mute = muted; });
}

void Audio::toggle_mute(Kind k) {
    m->apply(k, [](Levels& l) { l.mute = !l.mute; });
}

std::vector<Audio::Device> Audio::devices(Kind k) const {
    std::vector<Device> out;
    auto*               def = m->default_node(k);
    for (auto& [id, n] : m->nodes)
        if (n->kind == k && !n->stream) out.push_back({n->name, n->description.empty() ? n->name : n->description, n.get() == def});
    return out;
}

Audio::Privacy Audio::privacy() const {
    Privacy p;
    auto add = [](std::vector<std::string>& v, const std::string& s) {
        if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
    };
    for (auto& [id, w] : m->watched) {
        if (!w->running) continue;
        if (w->kind == Impl::Watched::Mic) {
            if (!w->monitor && w->app != "cava" && w->app != "Eclipse") add(p.mic, w->app.empty() ? "an app" : w->app);
        } else if (w->kind == Impl::Watched::Source) {
            if (w->name.rfind("v4l2", 0) == 0 || w->name.rfind("libcamera", 0) == 0)
                add(p.camera, w->description.empty() ? "camera" : w->description);
            else
                p.screen = true; // xdg-desktop-portal-hyprland's stream, or another app's virtual source
        } else if (!w->app.empty()) {
            add(p.video_apps, w->app);
        }
    }
    return p;
}

std::vector<Audio::Stream> Audio::streams() const {
    std::vector<Stream> out;
    for (auto& [id, n] : m->nodes) {
        if (!n->stream || !n->levels.have) continue;
        Stream s;
        s.id      = id;
        s.app     = !n->app.empty() ? n->app : !n->description.empty() ? n->description : n->name;
        s.title   = n->media == s.app ? "" : n->media;
        s.icon    = n->icon;
        s.percent = to_percent(n->levels.channels);
        s.muted   = n->levels.mute;
        out.push_back(std::move(s));
    }
    return out;
}

void Audio::set_stream_volume(uint32_t id, int percent) {
    auto it = m->nodes.find(id);
    if (it == m->nodes.end() || !it->second->stream) return;
    percent = std::clamp(percent, 0, 100);
    m->apply_to(it->second.get(), [percent](Levels& l) {
        const float want = std::pow(percent / 100.f, 3.f);
        float       top  = 0;
        for (float c : l.channels) top = std::max(top, c);
        for (float& c : l.channels) c = top > 0 ? c / top * want : want;
    });
}

void Audio::set_stream_mute(uint32_t id, bool muted) {
    auto it = m->nodes.find(id);
    if (it == m->nodes.end() || !it->second->stream) return;
    m->apply_to(it->second.get(), [muted](Levels& l) { l.mute = muted; });
}

void Audio::set_default(Kind k, const std::string& node_name) {
    if (!m->metadata || node_name.empty()) return;
    std::string json = "{ \"name\": \"" + node_name + "\" }";
    pw_metadata_set_property(m->metadata, 0, k == Kind::Output ? "default.configured.audio.sink" : "default.configured.audio.source",
                             "Spa:String:JSON", json.c_str());
    m->default_name[(int)k] = node_name; // the session manager confirms it a moment later
    dispatch();
    if (on_change) on_change();
}
