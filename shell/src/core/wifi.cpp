#include "wifi.hpp"

#include <algorithm>
#include <set>

#include "dbus.hpp"

namespace {

constexpr const char* NM       = "org.freedesktop.NetworkManager";
constexpr const char* NM_PATH  = "/org/freedesktop/NetworkManager";
constexpr const char* DEVICE   = "org.freedesktop.NetworkManager.Device";
constexpr const char* WIRELESS = "org.freedesktop.NetworkManager.Device.Wireless";
constexpr const char* AP       = "org.freedesktop.NetworkManager.AccessPoint";
constexpr const char* ACTIVE   = "org.freedesktop.NetworkManager.Connection.Active";
constexpr const char* PROFILE  = "org.freedesktop.NetworkManager.Settings.Connection";

constexpr uint32_t TYPE_WIFI = 2;
// NM80211ApSecurityFlags
constexpr int64_t KEY_PSK = 0x100, KEY_8021X = 0x200, KEY_SAE = 0x400;
// NMActiveConnectionState
constexpr uint32_t ACTIVATED = 2, DEACTIVATED = 4;

int on_state(sd_bus_message* m, void* ud, sd_bus_error*) {
    uint32_t state = 0, reason = 0;
    if (sd_bus_message_read(m, "uu", &state, &reason) >= 0) static_cast<Wifi*>(ud)->state_changed(state);
    return 0;
}

// The SSID a saved profile is for ("" if it isn't a Wi-Fi profile)
std::string profile_ssid(sd_bus* bus, const std::string& path) {
    dbus::Error err;
    dbus::Msg   r;
    if (sd_bus_call_method(bus, NM, path.c_str(), PROFILE, "GetSettings", &err, &r.m, "") < 0) return "";
    std::string ssid;
    if (sd_bus_message_enter_container(r.m, 'a', "{sa{sv}}") <= 0) return "";
    while (sd_bus_message_enter_container(r.m, 'e', "sa{sv}") > 0) {
        const char* section = "";
        sd_bus_message_read(r.m, "s", &section);
        dbus::Dict d;
        dbus::read_dict(r.m, d);
        if (std::string(section) == "802-11-wireless") ssid = d.bytes["ssid"];
        sd_bus_message_exit_container(r.m);
    }
    return ssid;
}

} // namespace

Wifi::Wifi(sd_bus* bus) : m_bus(bus) {
    if (!m_bus) return;
    for (auto& dev : dbus::paths(m_bus, NM, NM_PATH, NM, "GetDevices")) {
        dbus::Error err;
        uint32_t    type = 0;
        if (sd_bus_get_property_trivial(m_bus, NM, dev.c_str(), DEVICE, "DeviceType", &err, 'u', &type) >= 0 && type == TYPE_WIFI) {
            m_device = dev;
            break;
        }
    }
}

Wifi::~Wifi() { forget_attempt(); }

bool Wifi::enabled() {
    if (!m_bus) return false;
    dbus::Error err;
    int         on = 0;
    return sd_bus_get_property_trivial(m_bus, NM, NM_PATH, NM, "WirelessEnabled", &err, 'b', &on) >= 0 && on;
}

void Wifi::set_enabled(bool on) {
    if (!m_bus) return;
    dbus::Error err;
    sd_bus_set_property(m_bus, NM, NM_PATH, NM, "WirelessEnabled", &err, "b", (int)on);
}

void Wifi::rescan() {
    if (m_device.empty()) return;
    dbus::Error err;
    sd_bus_call_method(m_bus, NM, m_device.c_str(), WIRELESS, "RequestScan", &err, nullptr, "a{sv}", 0);
}

std::vector<Wifi::Net> Wifi::networks() {
    std::vector<Net> nets;
    if (m_device.empty()) return nets;

    std::string active;
    {
        dbus::Error err;
        dbus::Msg   r;
        const char* p = nullptr;
        if (sd_bus_get_property(m_bus, NM, m_device.c_str(), WIRELESS, "ActiveAccessPoint", &err, &r.m, "o") >= 0 &&
            sd_bus_message_read(r.m, "o", &p) >= 0 && p)
            active = p;
    }
    // Profiles NetworkManager considers usable right now, i.e. for networks in range
    std::set<std::string> saved;
    for (auto& c : dbus::path_list_property(m_bus, NM, m_device.c_str(), DEVICE, "AvailableConnections")) {
        std::string s = profile_ssid(m_bus, c);
        if (!s.empty()) saved.insert(s);
    }

    for (auto& ap : dbus::paths(m_bus, NM, m_device.c_str(), WIRELESS, "GetAllAccessPoints")) {
        dbus::Dict d;
        if (!dbus::get_all(m_bus, NM, ap.c_str(), AP, d)) continue;
        Net n;
        n.ssid = d.bytes["Ssid"];
        if (n.ssid.empty()) continue; // hidden networks have no name to show
        const int64_t keys = d.num("WpaFlags") | d.num("RsnFlags");
        n.ap         = ap;
        n.signal     = (int)d.num("Strength");
        n.secured    = (d.num("Flags") & 1) || keys;
        n.enterprise = keys & KEY_8021X;
        n.sae_only   = (keys & KEY_SAE) && !(keys & KEY_PSK);
        n.saved      = saved.count(n.ssid);
        n.in_use     = ap == active;
        auto it = std::find_if(nets.begin(), nets.end(), [&](auto& x) { return x.ssid == n.ssid; });
        if (it == nets.end()) {
            nets.push_back(std::move(n));
        } else { // one network, several access points: keep the best, and the one we're on
            if (n.in_use || (!it->in_use && n.signal > it->signal)) it->ap = n.ap;
            it->signal = std::max(it->signal, n.signal);
            it->in_use |= n.in_use;
        }
    }
    std::stable_sort(nets.begin(), nets.end(), [](auto& a, auto& b) { return a.in_use != b.in_use ? a.in_use : a.signal > b.signal; });
    return nets;
}

// Ask NetworkManager to connect. `active` is the attempt's object; `created` is the new
// profile, if one had to be made (so it can be removed again if the password was wrong).
bool Wifi::start(const Net& net, const std::string& password, std::string& active, std::string& created) {
    if (m_device.empty() || net.ap.empty()) return false;
    dbus::Error err;
    dbus::Msg   call, reply;
    const bool  fresh = !net.saved;
    if (sd_bus_message_new_method_call(m_bus, &call.m, NM, NM_PATH, NM, fresh ? "AddAndActivateConnection" : "ActivateConnection") < 0)
        return false;
    if (fresh) {
        // Only what NetworkManager can't work out from the access point itself: the key
        sd_bus_message_open_container(call.m, 'a', "{sa{sv}}");
        if (net.secured && !password.empty()) {
            sd_bus_message_open_container(call.m, 'e', "sa{sv}");
            sd_bus_message_append(call.m, "s", "802-11-wireless-security");
            sd_bus_message_open_container(call.m, 'a', "{sv}");
            sd_bus_message_append(call.m, "{sv}", "key-mgmt", "s", net.sae_only ? "sae" : "wpa-psk");
            sd_bus_message_append(call.m, "{sv}", "psk", "s", password.c_str());
            sd_bus_message_close_container(call.m);
            sd_bus_message_close_container(call.m);
        }
        sd_bus_message_close_container(call.m);
    } else {
        sd_bus_message_append(call.m, "o", "/"); // "the best profile you have for this access point"
    }
    sd_bus_message_append(call.m, "oo", m_device.c_str(), net.ap.c_str());
    if (sd_bus_call(m_bus, call.m, 5000000, &err, &reply.m) < 0) return false;
    const char *a = nullptr, *c = nullptr;
    if (fresh) {
        if (sd_bus_message_read(reply.m, "oo", &c, &a) < 0) return false;
        created = c ? c : "";
    } else if (sd_bus_message_read(reply.m, "o", &a) < 0) {
        return false;
    }
    active = a ? a : "";
    return !active.empty();
}

void Wifi::forget_attempt() {
    if (m_slot) sd_bus_slot_unref(m_slot);
    m_slot = nullptr;
    m_done = nullptr;
    m_ssid.clear();
    m_created.clear();
}

bool Wifi::connect_blind(const Net& net, const std::string& password) {
    std::string active, created;
    return start(net, password, active, created);
}

void Wifi::connect(const Net& net, const std::string& password, std::function<void(bool, const std::string&)> done) {
    forget_attempt();
    std::string active, created;
    if (!start(net, password, active, created)) {
        if (done) done(false, net.ssid);
        return;
    }
    m_ssid    = net.ssid;
    m_created = created;
    m_done    = std::move(done);
    sd_bus_match_signal(m_bus, &m_slot, NM, active.c_str(), ACTIVE, "StateChanged", on_state, this);
}

void Wifi::state_changed(uint32_t state) {
    if (state != ACTIVATED && state != DEACTIVATED) return; // still on its way
    const bool ok = state == ACTIVATED;
    if (!ok && !m_created.empty()) { // don't leave a profile with a wrong password behind
        dbus::Error err;
        sd_bus_call_method(m_bus, NM, m_created.c_str(), PROFILE, "Delete", &err, nullptr, "");
    }
    auto        done = std::move(m_done);
    std::string ssid = m_ssid;
    forget_attempt();
    if (done) done(ok, ssid);
}
