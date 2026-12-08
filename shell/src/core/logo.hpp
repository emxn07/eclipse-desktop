#pragma once
// The bar's logo widget: a distro's own mark, in its brand colour. `bar_logo = auto` (the
// default) picks the system it runs on from /etc/os-release, so it is the Arch logo on Arch and
// the NixOS snowflake on NixOS; any id below picks that one instead.
// Glyphs checked against JetBrainsMono Nerd Font's glyph names (linux-<id>).
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace logo {

struct Mark {
    const char* id;    // what bar_logo takes; also os-release's ID for most
    const char* glyph;
    uint32_t    rgb;
};

inline constexpr Mark marks[] = {
    {"arch", "", 0x1793d1},      {"nixos", "", 0x7ebae4},     {"fedora", "", 0x51a2da},
    {"debian", "", 0xd70a53},    {"ubuntu", "", 0xe95420},    {"linuxmint", "", 0x86be43},
    {"opensuse", "", 0x73ba25},  {"gentoo", "", 0x9a8fd1},    {"manjaro", "", 0x35bf5c},
    {"endeavouros", "", 0x7f3fbf}, {"cachyos", "", 0x00ccff}, {"garuda", "", 0x9f6bf2},
    {"artix", "", 0x10a0cc},     {"void", "", 0x478061},      {"pop", "", 0x48b9c7},
    {"alpine", "", 0x0d597f},    {"centos", "", 0x9ccd2a},    {"rhel", "", 0xee0000},
    {"almalinux", "", 0xffcb47}, {"rocky", "", 0x10b981},     {"kali", "", 0x367bf0},
    {"zorin", "", 0x15a6f0},     {"elementary", "", 0x64baff}, {"freebsd", "", 0xab2b28},
    {"linux", "", 0xeceff4}, // Tux: anything else
};

// The running system's IDs, most specific first: ID, then each of ID_LIKE ("opensuse-tumbleweed"
// also tries "opensuse"). Read once.
inline const std::vector<std::string>& system_ids() {
    static const std::vector<std::string> ids = [] {
        std::vector<std::string> out;
        std::ifstream f("/etc/os-release");
        if (!f) f.open("/usr/lib/os-release");
        std::string line, id, like;
        while (std::getline(f, line)) {
            auto value = [&](size_t from) {
                std::string v = line.substr(from);
                if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'')) v = v.substr(1, v.size() - 2);
                return v;
            };
            if (line.rfind("ID=", 0) == 0) id = value(3);
            else if (line.rfind("ID_LIKE=", 0) == 0) like = value(8);
        }
        std::istringstream rest(id + " " + like);
        for (std::string w; rest >> w;) {
            out.push_back(w);
            if (auto dash = w.find('-'); dash != std::string::npos) out.push_back(w.substr(0, dash));
        }
        return out;
    }();
    return ids;
}

inline const Mark* by_id(const std::string& id) {
    for (auto& m : marks)
        if (id == m.id) return &m;
    // os-release spellings that differ from the ids above
    if (id == "archarm") return by_id("arch");
    if (id == "endeavour") return by_id("endeavouros");
    if (id == "suse" || id == "sles") return by_id("opensuse");
    if (id == "redhat") return by_id("rhel");
    return nullptr;
}

// What the logo widget draws for a bar_logo value: "auto" or empty is this system's; an
// unknown name falls back to this system's too.
inline const Mark& pick(const std::string& setting) {
    if (!setting.empty() && setting != "auto")
        if (auto* m = by_id(setting)) return *m;
    for (auto& id : system_ids())
        if (auto* m = by_id(id)) return *m;
    return marks[sizeof(marks) / sizeof(marks[0]) - 1];
}

} // namespace logo
