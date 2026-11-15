#include "dbus.hpp"

#include <cstdlib>

namespace dbus {

bool read_dict(sd_bus_message* m, Dict& out) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") <= 0) return false;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key = "";
        sd_bus_message_read(m, "s", &key);
        char        type     = 0;
        const char* contents = nullptr;
        sd_bus_message_peek_type(m, &type, &contents);
        const std::string sig = contents ? contents : "";
        if (sd_bus_message_enter_container(m, 'v', sig.c_str()) > 0) {
            if (sig == "s" || sig == "o" || sig == "g") {
                const char* v = "";
                sd_bus_message_read_basic(m, sig[0], &v);
                out.text[key] = v;
            } else if (sig == "b") {
                int v = 0;
                sd_bus_message_read_basic(m, 'b', &v);
                out.number[key] = v;
            } else if (sig == "y") {
                uint8_t v = 0;
                sd_bus_message_read_basic(m, 'y', &v);
                out.number[key] = v;
            } else if (sig == "n" || sig == "q") {
                uint16_t v = 0;
                sd_bus_message_read_basic(m, sig[0], &v);
                out.number[key] = sig == "n" ? (int16_t)v : v;
            } else if (sig == "i" || sig == "u") {
                uint32_t v = 0;
                sd_bus_message_read_basic(m, sig[0], &v);
                out.number[key] = sig == "i" ? (int64_t)(int32_t)v : (int64_t)v;
            } else if (sig == "x" || sig == "t") {
                uint64_t v = 0;
                sd_bus_message_read_basic(m, sig[0], &v);
                out.number[key] = (int64_t)v;
            } else if (sig == "d") {
                double v = 0;
                sd_bus_message_read_basic(m, 'd', &v);
                out.real[key]   = v;
                out.number[key] = (int64_t)(v < 0 ? v - 0.5 : v + 0.5);
            } else if (sig == "ay") {
                const void* p = nullptr;
                size_t      n = 0;
                if (sd_bus_message_read_array(m, 'y', &p, &n) >= 0) out.bytes[key] = std::string((const char*)p, n);
            } else {
                sd_bus_message_skip(m, sig.c_str());
            }
            sd_bus_message_exit_container(m);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return true;
}

bool get_all(sd_bus* bus, const char* dest, const char* path, const char* iface, Dict& out) {
    if (!bus) return false;
    Error err;
    Msg   r;
    if (sd_bus_call_method(bus, dest, path, PROPERTIES, "GetAll", &err, &r.m, "s", iface) < 0) return false;
    return read_dict(r.m, out);
}

namespace {
std::vector<std::string> read_paths(sd_bus_message* m) {
    std::vector<std::string> out;
    if (sd_bus_message_enter_container(m, 'a', "o") <= 0) return out;
    const char* p = nullptr;
    while (sd_bus_message_read_basic(m, 'o', &p) > 0) out.push_back(p);
    sd_bus_message_exit_container(m);
    return out;
}
} // namespace

std::vector<std::string> paths(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* method) {
    if (!bus) return {};
    Error err;
    Msg   r;
    if (sd_bus_call_method(bus, dest, path, iface, method, &err, &r.m, "") < 0) return {};
    return read_paths(r.m);
}

std::vector<std::string> path_list_property(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* prop) {
    if (!bus) return {};
    Error err;
    Msg   r;
    if (sd_bus_get_property(bus, dest, path, iface, prop, &err, &r.m, "ao") < 0) return {};
    return read_paths(r.m);
}

void drain(sd_bus* bus) {
    if (bus)
        while (sd_bus_process(bus, nullptr) > 0) {}
}

} // namespace dbus
