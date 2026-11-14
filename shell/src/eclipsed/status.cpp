#include "status.hpp"

#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr uint64_t    TIMEOUT_US = 300000; // 0.3 s per call
constexpr const char* MPRIS_PATH = "/org/mpris/MediaPlayer2";
constexpr const char* MPRIS_PLAYER = "org.mpris.MediaPlayer2.Player";
constexpr const char* NM = "org.freedesktop.NetworkManager";

sd_bus* open_bus(bool user) {
    sd_bus* b = nullptr;
    if ((user ? sd_bus_open_user(&b) : sd_bus_open_system(&b)) < 0) return nullptr;
    sd_bus_set_method_call_timeout(b, TIMEOUT_US);
    return b;
}

// We never subscribe to signals, but drop anything the broker queued (e.g. NameAcquired).
void drain(sd_bus* b) {
    if (b) while (sd_bus_process(b, nullptr) > 0) {}
}

struct Error {
    sd_bus_error e = SD_BUS_ERROR_NULL;
    ~Error() { sd_bus_error_free(&e); }
    sd_bus_error* operator&() { sd_bus_error_free(&e); return &e; }
};

struct Msg {
    sd_bus_message* m = nullptr;
    ~Msg() { sd_bus_message_unref(m); }
};

} // namespace

Status::Status() : m_user(open_bus(true)), m_system(open_bus(false)) {}

Status::~Status() {
    if (m_user) sd_bus_flush_close_unref(m_user);
    if (m_system) sd_bus_flush_close_unref(m_system);
}

// ------------------------------------------------------------------ media
Status::Media Status::media() {
    Media best;
    if (!m_user) return best;
    Error err;
    std::vector<std::string> players;
    {
        Msg r;
        if (sd_bus_call_method(m_user, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "ListNames", &err, &r.m, "") < 0)
            return best;
        char** names = nullptr;
        if (sd_bus_message_read_strv(r.m, &names) >= 0 && names) {
            for (char** n = names; *n; n++) {
                // playerctld mirrors the other players; skip it so nothing is listed twice
                if (!strncmp(*n, "org.mpris.MediaPlayer2.", 23) && strcmp(*n, "org.mpris.MediaPlayer2.playerctld"))
                    players.push_back(*n);
                free(*n);
            }
            free(names);
        }
    }

    for (auto& p : players) {
        Media m;
        m.ok     = true;
        m.player = p;
        char* status = nullptr;
        if (sd_bus_get_property_string(m_user, p.c_str(), MPRIS_PATH, MPRIS_PLAYER, "PlaybackStatus", &err, &status) >= 0) {
            m.playing = !strcmp(status, "Playing");
            free(status);
        }
        Msg r;
        if (sd_bus_get_property(m_user, p.c_str(), MPRIS_PATH, MPRIS_PLAYER, "Metadata", &err, &r.m, "a{sv}") >= 0 &&
            sd_bus_message_enter_container(r.m, 'a', "{sv}") > 0) {
            while (sd_bus_message_enter_container(r.m, 'e', "sv") > 0) {
                const char* key = "";
                sd_bus_message_read(r.m, "s", &key);
                if (!strcmp(key, "xesam:title") && sd_bus_message_enter_container(r.m, 'v', "s") > 0) {
                    const char* t = "";
                    sd_bus_message_read(r.m, "s", &t);
                    m.title = t;
                    sd_bus_message_exit_container(r.m);
                } else if (!strcmp(key, "xesam:artist") && sd_bus_message_enter_container(r.m, 'v', "as") > 0) {
                    char** a = nullptr;
                    if (sd_bus_message_read_strv(r.m, &a) >= 0 && a) {
                        for (char** x = a; *x; x++) {
                            if (!m.artist.empty()) m.artist += ", ";
                            m.artist += *x;
                            free(*x);
                        }
                        free(a);
                    }
                    sd_bus_message_exit_container(r.m);
                } else {
                    sd_bus_message_skip(r.m, "v");
                }
                sd_bus_message_exit_container(r.m);
            }
            sd_bus_message_exit_container(r.m);
        }
        if (!best.ok || (m.playing && !best.playing)) best = m;
        if (best.playing) break;
    }
    drain(m_user);
    return best;
}

void Status::media_command(const std::string& player, const char* method) {
    if (!m_user || player.empty()) return;
    Error err;
    sd_bus_call_method(m_user, player.c_str(), MPRIS_PATH, MPRIS_PLAYER, method, &err, nullptr, "");
    drain(m_user);
}

// ------------------------------------------------------------------ bluetooth
Status::Bluetooth Status::bluetooth() {
    Bluetooth b;
    if (!m_system) return b;
    Error err;
    Msg   r;
    if (sd_bus_call_method(m_system, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", &err,
                           &r.m, "") < 0)
        return b;
    sd_bus_message* m = r.m;
    if (sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") > 0) {
        while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
            const char* path = "";
            sd_bus_message_read(m, "o", &path);
            std::string obj = path;
            sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
            while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
                const char* iface = "";
                sd_bus_message_read(m, "s", &iface);
                bool adapter = !strcmp(iface, "org.bluez.Adapter1"), device = !strcmp(iface, "org.bluez.Device1");
                if (adapter || device) {
                    const char* want = adapter ? "Powered" : "Connected";
                    sd_bus_message_enter_container(m, 'a', "{sv}");
                    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
                        const char* key = "";
                        sd_bus_message_read(m, "s", &key);
                        if (!strcmp(key, want) && sd_bus_message_enter_container(m, 'v', "b") > 0) {
                            int v = 0;
                            sd_bus_message_read(m, "b", &v);
                            sd_bus_message_exit_container(m);
                            if (adapter) {
                                if (!b.ok) {
                                    b.ok      = true;
                                    b.powered = v;
                                    m_adapter = obj;
                                }
                            } else if (v) {
                                b.connected++;
                            }
                        } else {
                            sd_bus_message_skip(m, "v");
                        }
                        sd_bus_message_exit_container(m);
                    }
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "a{sv}");
                }
                sd_bus_message_exit_container(m);
            }
            sd_bus_message_exit_container(m);
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    drain(m_system);
    return b;
}

void Status::bluetooth_toggle() {
    Bluetooth now = bluetooth();
    if (!now.ok || m_adapter.empty()) return;
    Error err;
    sd_bus_set_property(m_system, "org.bluez", m_adapter.c_str(), "org.bluez.Adapter1", "Powered", &err, "b",
                        (int)!now.powered);
    drain(m_system);
}

// ------------------------------------------------------------------ network
std::string Status::network_name() {
    if (!m_system) return "";
    Error       err;
    Msg         r;
    std::string name;
    if (sd_bus_get_property(m_system, NM, "/org/freedesktop/NetworkManager", NM, "PrimaryConnection", &err, &r.m, "o") >= 0) {
        const char* path = "/";
        sd_bus_message_read(r.m, "o", &path);
        if (strcmp(path, "/")) {
            char* id = nullptr;
            if (sd_bus_get_property_string(m_system, NM, path, "org.freedesktop.NetworkManager.Connection.Active", "Id",
                                           &err, &id) >= 0) {
                name = id;
                free(id);
            }
        }
    }
    drain(m_system);
    return name;
}
