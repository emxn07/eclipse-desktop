#pragma once
#include <systemd/sd-bus.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Small conveniences over sd-bus, shared by everything that talks D-Bus.
namespace dbus {

constexpr const char* PROPERTIES = "org.freedesktop.DBus.Properties";

struct Error {
    sd_bus_error e = SD_BUS_ERROR_NULL;
    ~Error() { sd_bus_error_free(&e); }
    sd_bus_error* operator&() { sd_bus_error_free(&e); return &e; }
    const char*   text() const { return e.message ? e.message : "no reply"; }
};

struct Msg {
    sd_bus_message* m = nullptr;
    ~Msg() { sd_bus_message_unref(m); }
};

// The contents of an a{sv}: the kinds of value we ever need, by key. Others are skipped.
struct Dict {
    std::map<std::string, std::string> text;  // strings, object paths
    std::map<std::string, int64_t>     number; // every integer width, and booleans as 0/1
    std::map<std::string, std::string> bytes; // byte arrays ("ay")
    std::map<std::string, double>      real;  // doubles (also rounded into `number`)

    std::string str(const std::string& key, const std::string& fallback = "") const {
        auto it = text.find(key);
        return it == text.end() ? fallback : it->second;
    }
    int64_t num(const std::string& key, int64_t fallback = 0) const {
        auto it = number.find(key);
        return it == number.end() ? fallback : it->second;
    }
    bool flag(const std::string& key) const { return num(key) != 0; }
    bool has(const std::string& key) const { return text.count(key) || number.count(key) || bytes.count(key); }
};

// Read an a{sv} at the message's current position.
bool read_dict(sd_bus_message* m, Dict& out);

// org.freedesktop.DBus.Properties.GetAll for one interface.
bool get_all(sd_bus* bus, const char* dest, const char* path, const char* iface, Dict& out);

// A method that returns a list of object paths ("ao").
std::vector<std::string> paths(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* method);

// One property that is a list of object paths.
std::vector<std::string> path_list_property(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* prop);

// Let queued messages through: signals reach their handlers, anything else is dropped.
void drain(sd_bus* bus);

} // namespace dbus
