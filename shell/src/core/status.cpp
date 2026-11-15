#include "status.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "dbus.hpp"

namespace {

constexpr uint64_t    TIMEOUT_US = 300000; // 0.3 s per call
constexpr const char* MPRIS_PATH = "/org/mpris/MediaPlayer2";
constexpr const char* MPRIS_PLAYER = "org.mpris.MediaPlayer2.Player";
constexpr const char* NM = "org.freedesktop.NetworkManager";
constexpr const char* UPOWER = "org.freedesktop.UPower";
constexpr const char* UPOWER_BATTERY = "/org/freedesktop/UPower/devices/DisplayDevice"; // all batteries as one

sd_bus* open_bus(bool user) {
    sd_bus* b = nullptr;
    if ((user ? sd_bus_open_user(&b) : sd_bus_open_system(&b)) < 0) return nullptr;
    sd_bus_set_method_call_timeout(b, TIMEOUT_US);
    return b;
}

using dbus::drain;
using dbus::Error;
using dbus::Msg;

} // namespace

Status::Status() : m_user(open_bus(true)), m_system(open_bus(false)) {}

namespace {

int on_media(sd_bus_message*, void* ud, sd_bus_error*) {
    static_cast<Status*>(ud)->mark(Status::MediaChanged);
    return 0;
}
int on_network(sd_bus_message*, void* ud, sd_bus_error*) {
    static_cast<Status*>(ud)->mark(Status::NetworkChanged);
    return 0;
}
int on_battery(sd_bus_message*, void* ud, sd_bus_error*) {
    static_cast<Status*>(ud)->mark(Status::BatteryChanged);
    return 0;
}
int on_bluetooth(sd_bus_message*, void* ud, sd_bus_error*) {
    static_cast<Status*>(ud)->mark(Status::BluetoothChanged);
    return 0;
}
// BlueZ reports signal strength several times a second while scanning; only a device
// connecting or the adapter switching on or off changes what the bar shows.
int on_bluez_props(sd_bus_message* m, void* ud, sd_bus_error*) {
    const char* iface = "";
    if (sd_bus_message_read(m, "s", &iface) < 0) return 0;
    if (strcmp(iface, "org.bluez.Adapter1") && strcmp(iface, "org.bluez.Device1")) return 0;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") <= 0) return 0;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key = "";
        sd_bus_message_read(m, "s", &key);
        if (!strcmp(key, "Powered") || !strcmp(key, "Connected")) static_cast<Status*>(ud)->mark(Status::BluetoothChanged);
        sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
    }
    return 0;
}

} // namespace

void Status::watch() {
    constexpr const char* PROPS = "org.freedesktop.DBus.Properties";
    if (m_user) {
        sd_bus_match_signal(m_user, nullptr, nullptr, MPRIS_PATH, PROPS, "PropertiesChanged", on_media, this);
        sd_bus_add_match(m_user, nullptr,
                         "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',arg0namespace='org.mpris.MediaPlayer2'",
                         on_media, this); // a player starting or quitting
    }
    if (m_system) {
        sd_bus_match_signal(m_system, nullptr, "org.bluez", nullptr, PROPS, "PropertiesChanged", on_bluez_props, this);
        sd_bus_match_signal(m_system, nullptr, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded",
                            on_bluetooth, this);
        sd_bus_match_signal(m_system, nullptr, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved",
                            on_bluetooth, this);
        sd_bus_match_signal(m_system, nullptr, NM, "/org/freedesktop/NetworkManager", PROPS, "PropertiesChanged", on_network,
                            this);
        sd_bus_match_signal(m_system, nullptr, UPOWER, UPOWER_BATTERY, PROPS, "PropertiesChanged", on_battery, this);
        sd_bus_add_match(m_system, nullptr,
                         "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',arg0='org.bluez'",
                         on_bluetooth, this); // the services themselves starting or stopping
        sd_bus_add_match(m_system, nullptr,
                         "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',arg0='org.freedesktop.NetworkManager'",
                         on_network, this);
    }
}

int   Status::user_fd() const { return m_user ? sd_bus_get_fd(m_user) : -1; }
int   Status::system_fd() const { return m_system ? sd_bus_get_fd(m_system) : -1; }
short Status::user_events() const { return m_user ? (short)std::max(0, sd_bus_get_events(m_user)) : 0; }
short Status::system_events() const { return m_system ? (short)std::max(0, sd_bus_get_events(m_system)) : 0; }

unsigned Status::process() {
    drain(m_user);
    drain(m_system);
    unsigned c = m_changed;
    m_changed  = 0;
    return c;
}

Status::~Status() {
    if (m_user) sd_bus_flush_close_unref(m_user);
    if (m_system) sd_bus_flush_close_unref(m_system);
}

// ------------------------------------------------------------------ media
std::vector<Status::Media> Status::players() {
    std::vector<Media> out;
    if (!m_user) return out;
    Error err;
    std::vector<std::string> names;
    {
        Msg r;
        if (sd_bus_call_method(m_user, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "ListNames", &err, &r.m, "") < 0)
            return out;
        char** list = nullptr;
        if (sd_bus_message_read_strv(r.m, &list) >= 0 && list) {
            for (char** n = list; *n; n++) {
                // playerctld mirrors the other players; skip it so nothing is listed twice
                if (!strncmp(*n, "org.mpris.MediaPlayer2.", 23) && strcmp(*n, "org.mpris.MediaPlayer2.playerctld"))
                    names.push_back(*n);
                free(*n);
            }
            free(list);
        }
    }

    for (auto& p : names) {
        Media m;
        m.ok     = true;
        m.player = p;
        char* text = nullptr;
        if (sd_bus_get_property_string(m_user, p.c_str(), MPRIS_PATH, MPRIS_PLAYER, "PlaybackStatus", &err, &text) >= 0) {
            m.playing = !strcmp(text, "Playing");
            free(text);
        }
        if (sd_bus_get_property_string(m_user, p.c_str(), MPRIS_PATH, "org.mpris.MediaPlayer2", "Identity", &err, &text) >= 0) {
            m.name = text;
            free(text);
        }
        if (m.name.empty()) m.name = p.substr(p.rfind('.') + 1);
        int seekable = 0;
        if (sd_bus_get_property_trivial(m_user, p.c_str(), MPRIS_PATH, MPRIS_PLAYER, "CanSeek", &err, 'b', &seekable) >= 0) m.can_seek = seekable;
        Msg r;
        if (sd_bus_get_property(m_user, p.c_str(), MPRIS_PATH, MPRIS_PLAYER, "Metadata", &err, &r.m, "a{sv}") >= 0 &&
            sd_bus_message_enter_container(r.m, 'a', "{sv}") > 0) {
            while (sd_bus_message_enter_container(r.m, 'e', "sv") > 0) {
                const char* key = "";
                sd_bus_message_read(r.m, "s", &key);
                if ((!strcmp(key, "xesam:title") || !strcmp(key, "mpris:artUrl")) && sd_bus_message_enter_container(r.m, 'v', "s") > 0) {
                    const char* t = "";
                    sd_bus_message_read(r.m, "s", &t);
                    (key[0] == 'x' ? m.title : m.art) = t;
                    sd_bus_message_exit_container(r.m);
                } else if (!strcmp(key, "mpris:trackid") && (sd_bus_message_enter_container(r.m, 'v', "o") > 0 ||
                                                              sd_bus_message_enter_container(r.m, 'v', "s") > 0)) {
                    const char* t = "";
                    char        type;
                    sd_bus_message_peek_type(r.m, &type, nullptr);
                    sd_bus_message_read_basic(r.m, type, &t);
                    m.track = t;
                    sd_bus_message_exit_container(r.m);
                } else if (!strcmp(key, "mpris:length")) { // int64 by the spec; some players send other integers
                    const char* contents = nullptr;
                    sd_bus_message_peek_type(r.m, nullptr, &contents);
                    if (contents && (!strcmp(contents, "x") || !strcmp(contents, "t") || !strcmp(contents, "i") || !strcmp(contents, "u")) &&
                        sd_bus_message_enter_container(r.m, 'v', contents) > 0) {
                        if (contents[0] == 'i' || contents[0] == 'u') { int32_t v = 0; sd_bus_message_read_basic(r.m, contents[0], &v); m.length = v; }
                        else { int64_t v = 0; sd_bus_message_read_basic(r.m, contents[0], &v); m.length = v; }
                        sd_bus_message_exit_container(r.m);
                    } else {
                        sd_bus_message_skip(r.m, "v");
                    }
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
        out.push_back(std::move(m));
    }
    std::stable_sort(out.begin(), out.end(), [](auto& x, auto& y) { return x.playing > y.playing; });
    drain(m_user);
    return out;
}

Status::Media Status::media() {
    auto all = players();
    return all.empty() ? Media{} : all.front();
}

void Status::media_command(const std::string& player, const char* method) {
    if (!m_user || player.empty()) return;
    Error err;
    sd_bus_call_method(m_user, player.c_str(), MPRIS_PATH, MPRIS_PLAYER, method, &err, nullptr, "");
    drain(m_user);
}

int64_t Status::media_position(const std::string& player) {
    if (!m_user || player.empty()) return -1;
    Error   err;
    int64_t pos = -1;
    if (sd_bus_get_property_trivial(m_user, player.c_str(), MPRIS_PATH, MPRIS_PLAYER, "Position", &err, 'x', &pos) < 0) pos = -1;
    drain(m_user);
    return pos;
}

void Status::media_seek(const std::string& player, const std::string& track, int64_t us) {
    if (!m_user || player.empty() || track.empty()) return;
    Error err;
    sd_bus_call_method(m_user, player.c_str(), MPRIS_PATH, MPRIS_PLAYER, "SetPosition", &err, nullptr, "ox", track.c_str(), us);
    drain(m_user);
}

// ------------------------------------------------------------------ bluetooth
// One walk over everything BlueZ knows: the adapter, and each device it remembers.
void Status::scan_bluez(Bluetooth& b, std::vector<BluetoothDevice>* devices) {
    if (!m_system) return;
    Error err;
    Msg   r;
    if (sd_bus_call_method(m_system, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", &err,
                           &r.m, "") < 0)
        return;
    sd_bus_message* m = r.m;
    if (sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") <= 0) return;
    while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
        const char* path = "";
        sd_bus_message_read(m, "o", &path);
        const std::string obj = path;
        sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
        int    battery = -1;
        size_t mine    = SIZE_MAX; // where this object's device went in `devices`
        while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
            const char* iface = "";
            sd_bus_message_read(m, "s", &iface);
            const bool adapter = !strcmp(iface, "org.bluez.Adapter1"), device = !strcmp(iface, "org.bluez.Device1");
            if (devices && !strcmp(iface, "org.bluez.Battery1")) { // may come before or after Device1
                dbus::Dict d;
                dbus::read_dict(m, d);
                battery = (int)d.num("Percentage", -1);
            } else if (adapter || device) {
                dbus::Dict d;
                dbus::read_dict(m, d);
                if (adapter && !b.ok) { // the first adapter is the one we show and switch
                    b.ok      = true;
                    b.powered = d.flag("Powered");
                    m_adapter = obj;
                } else if (device) {
                    if (d.flag("Connected")) b.connected++;
                    if (devices) {
                        mine = devices->size();
                        devices->push_back({obj, d.str("Alias", d.str("Name", d.str("Address"))), d.str("Address"), d.str("Icon"),
                                            d.flag("Paired"), d.flag("Connected"), d.has("Name"), (int)d.num("RSSI", -999)});
                    }
                }
            } else {
                sd_bus_message_skip(m, "a{sv}");
            }
            sd_bus_message_exit_container(m);
        }
        if (mine != SIZE_MAX) (*devices)[mine].battery = battery;
        sd_bus_message_exit_container(m);
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    drain(m_system);
}

Status::Bluetooth Status::bluetooth() {
    Bluetooth b;
    scan_bluez(b, nullptr);
    return b;
}

std::vector<Status::BluetoothDevice> Status::bluetooth_devices(Bluetooth* summary) {
    Bluetooth                    b;
    std::vector<BluetoothDevice> out;
    scan_bluez(b, &out);
    if (summary) *summary = b;
    return out;
}

void Status::bluetooth_set_power(bool on) {
    if (m_adapter.empty()) bluetooth(); // find the adapter
    if (!m_system || m_adapter.empty()) return;
    Error err;
    sd_bus_set_property(m_system, "org.bluez", m_adapter.c_str(), "org.bluez.Adapter1", "Powered", &err, "b", (int)on);
    drain(m_system);
}

void Status::bluetooth_toggle() {
    Bluetooth now = bluetooth();
    if (now.ok) bluetooth_set_power(!now.powered);
}

namespace {
int on_bluetooth_reply(sd_bus_message* reply, void* ud, sd_bus_error*) {
    auto* done = static_cast<std::function<void(bool)>*>(ud);
    (*done)(!sd_bus_message_is_method_error(reply, nullptr));
    delete done;
    return 0;
}
} // namespace

// Connecting takes as long as the headset takes to answer (seconds), so this never waits:
// `done` is called from process() when BlueZ replies. Without `done` it is just sent.
void Status::bluetooth_connect(const std::string& device, bool connect, std::function<void(bool ok)> done) {
    if (!m_system || device.empty()) {
        if (done) done(false);
        return;
    }
    Msg call;
    if (sd_bus_message_new_method_call(m_system, &call.m, "org.bluez", device.c_str(), "org.bluez.Device1",
                                       connect ? "Connect" : "Disconnect") < 0) {
        if (done) done(false);
        return;
    }
    if (!done) {
        sd_bus_send(m_system, call.m, nullptr);
        sd_bus_flush(m_system);
        return;
    }
    auto* ctx = new std::function<void(bool)>(std::move(done));
    if (sd_bus_call_async(m_system, nullptr, call.m, on_bluetooth_reply, ctx, 30 * 1000000ull) < 0) {
        (*ctx)(false);
        delete ctx;
    }
    sd_bus_flush(m_system);
}

void Status::bluetooth_search(bool on) {
    if (m_adapter.empty()) bluetooth(); // find the adapter
    if (!m_system || m_adapter.empty()) return;
    Error err;
    sd_bus_call_method(m_system, "org.bluez", m_adapter.c_str(), "org.bluez.Adapter1", on ? "StartDiscovery" : "StopDiscovery", &err,
                       nullptr, "");
    drain(m_system);
}

namespace {
struct PairJob {
    Status*                                 status;
    sd_bus*                                 bus;
    std::string                             device;
    std::function<void(const std::string&)> done;
};
int on_paired(sd_bus_message* reply, void* ud, sd_bus_error*) {
    std::unique_ptr<PairJob> job(static_cast<PairJob*>(ud));
    if (sd_bus_message_is_method_error(reply, nullptr)) {
        const sd_bus_error* e    = sd_bus_message_get_error(reply);
        std::string         name = e && e->name ? e->name : "";
        std::string why = name.find("AuthenticationFailed") != std::string::npos || name.find("AuthenticationRejected") != std::string::npos
                              ? "It wants a code typed or confirmed: pair it with Bluetooth Manager (blueman) instead."
                          : name.find("AlreadyExists") != std::string::npos ? "" // paired already: just connect
                          : name.find("UnknownObject") != std::string::npos || name.find("UnknownMethod") != std::string::npos
                              ? "It isn't nearby any more. Search again."
                          : name.find("ConnectionAttemptFailed") != std::string::npos || name.find("PageTimeout") != std::string::npos
                              ? "It didn't answer. Is it in pairing mode and close by?"
                              : (e && e->message ? e->message : "BlueZ said no");
        if (!why.empty()) {
            job->done(why);
            return 0;
        }
    }
    Error err; // trusted: it may reconnect by itself from now on
    sd_bus_set_property(job->bus, "org.bluez", job->device.c_str(), "org.bluez.Device1", "Trusted", &err, "b", 1);
    auto done = job->done;
    job->status->bluetooth_connect(job->device, true, [done](bool ok) { done(ok ? "" : "Paired, but it wouldn't connect yet. Try it from the list."); });
    return 0;
}
} // namespace

void Status::bluetooth_pair(const std::string& device, std::function<void(const std::string&)> done) {
    if (!m_system || device.empty()) {
        done("Bluetooth isn't available");
        return;
    }
    Msg call;
    if (sd_bus_message_new_method_call(m_system, &call.m, "org.bluez", device.c_str(), "org.bluez.Device1", "Pair") < 0) {
        done("Bluetooth isn't available");
        return;
    }
    auto* job = new PairJob{this, m_system, device, std::move(done)};
    // no agent of our own: BlueZ then pairs as "no input, no output", which is what
    // headphones, speakers, mice and controllers expect
    if (sd_bus_call_async(m_system, nullptr, call.m, on_paired, job, 60 * 1000000ull) < 0) {
        job->done("Bluetooth isn't available");
        delete job;
    }
    sd_bus_flush(m_system);
}

// ------------------------------------------------------------------ power profiles
namespace {
// power-profiles-daemon answers to two names: the current one and the one it had before
struct ProfilesService {
    const char *name, *path, *iface;
};
constexpr ProfilesService PROFILES[] = {
    {"org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles"},
    {"net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles"},
};
} // namespace

Status::PowerProfiles Status::power_profiles() {
    PowerProfiles p;
    if (!m_system) return p;
    for (auto& svc : PROFILES) {
        Error err;
        char* active = nullptr;
        if (sd_bus_get_property_string(m_system, svc.name, svc.path, svc.iface, "ActiveProfile", &err, &active) < 0) continue;
        p.ok     = true;
        p.active = active;
        free(active);
        Msg r;
        if (sd_bus_get_property(m_system, svc.name, svc.path, svc.iface, "Profiles", &err, &r.m, "aa{sv}") >= 0 &&
            sd_bus_message_enter_container(r.m, 'a', "a{sv}") > 0) {
            for (;;) {
                dbus::Dict d;
                if (!dbus::read_dict(r.m, d)) break;
                if (d.has("Profile")) p.available.push_back(d.str("Profile"));
            }
        }
        m_profiles = &svc - PROFILES;
        break;
    }
    drain(m_system);
    return p;
}

void Status::set_power_profile(const std::string& profile) {
    if (!m_system) return;
    if (m_profiles < 0) power_profiles();
    if (m_profiles < 0) return;
    const auto& svc = PROFILES[m_profiles];
    Error       err;
    sd_bus_set_property(m_system, svc.name, svc.path, svc.iface, "ActiveProfile", &err, "s", profile.c_str());
    drain(m_system);
}

// ------------------------------------------------------------------ battery
Status::Battery Status::battery() {
    Battery    b;
    dbus::Dict d;
    if (!dbus::get_all(m_system, UPOWER, UPOWER_BATTERY, "org.freedesktop.UPower.Device", d) || !d.flag("IsPresent")) return b;
    const int64_t state = d.num("State"); // 1 charging, 2 discharging, 4 full, 5 waiting to charge
    b.ok       = true;
    b.percent  = std::clamp((int)d.num("Percentage"), 0, 100);
    b.charging = state == 1;
    b.plugged  = state == 1 || state == 4 || state == 5;
    b.seconds  = (long)d.num(b.charging ? "TimeToFull" : "TimeToEmpty");
    b.watts    = d.real.count("EnergyRate") ? d.real["EnergyRate"] : 0;
    drain(m_system);
    return b;
}

std::vector<Status::PowerDevice> Status::power_devices() {
    std::vector<PowerDevice> out;
    if (!m_system) return out;
    for (auto& path : dbus::paths(m_system, UPOWER, "/org/freedesktop/UPower", UPOWER, "EnumerateDevices")) {
        if (path.find("/line_power_") != std::string::npos) continue; // chargers and USB-C ports: no battery
        dbus::Dict d;
        if (!dbus::get_all(m_system, UPOWER, path.c_str(), "org.freedesktop.UPower.Device", d) || !d.flag("IsPresent")) continue;
        PowerDevice p;
        p.type   = (int)d.num("Type");
        if (p.type == 1) continue; // line power after all
        p.laptop = d.flag("PowerSupply");
        p.name   = d.str("Model");
        // Some only say "low" or "full" (BatteryLevel 3..8); those get no number.
        if (d.num("BatteryLevel", 1) <= 1 || d.num("Percentage") > 0) p.percent = std::clamp((int)d.num("Percentage"), 0, 100);
        if (auto c = d.real.find("Capacity"); c != d.real.end()) p.health = c->second;
        if (auto e = d.real.find("EnergyFull"); e != d.real.end()) p.full_wh = e->second;
        if (auto e = d.real.find("EnergyFullDesign"); e != d.real.end()) p.design_wh = e->second;
        p.cycles = (int)d.num("ChargeCycles", -1);
        out.push_back(std::move(p));
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.laptop > b.laptop; });
    drain(m_system);
    return out;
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
