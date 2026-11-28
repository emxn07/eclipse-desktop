#include "hypr.hpp"

#include <cmath>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <nlohmann/json.hpp>

#include "util.hpp"

namespace {

int open_socket(const std::string& path, bool nonblock) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | (nonblock ? SOCK_NONBLOCK : 0), 0);
    if (fd < 0) return -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) { close(fd); return -1; }
    strcpy(addr.sun_path, path.c_str());
    if (::connect(fd, (sockaddr*)&addr, sizeof addr) < 0) {
        if (!(nonblock && errno == EINPROGRESS)) { close(fd); return -1; }
    }
    return fd;
}

} // namespace

bool Hypr::connect() {
    std::string sig = util::env_or("HYPRLAND_INSTANCE_SIGNATURE", "");
    if (sig.empty()) {
        fprintf(stderr, "eclipse: not running under Hyprland, workspaces disabled\n");
        return false;
    }
    m_dir       = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/hypr/" + sig;
    m_events_fd = open_socket(m_dir + "/.socket2.sock", true);
    if (m_events_fd < 0) {
        fprintf(stderr, "eclipse: can't open Hyprland's event socket in %s\n", m_dir.c_str());
        return false;
    }
    refresh();
    read_layouts();
    // initial window title
    try {
        auto j = nlohmann::json::parse(request("j/activewindow"));
        if (j.is_object()) {
            active_title   = j.value("title", "");
            active_address = j.value("address", "");
            active_class = j.value("class", "");
        }
    } catch (...) {}
    return true;
}

std::string Hypr::request(const std::string& cmd) {
    int fd = open_socket(m_dir + "/.socket.sock", false);
    if (fd < 0) return "";
    timeval tv{1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (write(fd, cmd.data(), cmd.size()) < 0) { close(fd); return ""; }
    std::string out;
    char        buf[8192];
    ssize_t     n;
    while ((n = read(fd, buf, sizeof buf)) > 0) out.append(buf, n);
    close(fd);
    return out;
}

void Hypr::refresh() {
    if (m_dir.empty()) return;
    try {
        auto ws = nlohmann::json::parse(request("j/workspaces"));
        workspaces.clear();
        for (auto& w : ws) {
            Workspace x;
            x.id      = w.value("id", 0);
            x.name    = w.value("name", "");
            x.monitor = w.value("monitor", "");
            x.windows = w.value("windows", 0);
            x.fullscreen = w.value("hasfullscreen", false);
            if (x.id > 0) workspaces.push_back(x); // skip special workspaces (negative ids)
        }
        std::sort(workspaces.begin(), workspaces.end(), [](auto& a, auto& b) { return a.id < b.id; });

        auto mons = nlohmann::json::parse(request("j/monitors"));
        monitors.clear();
        for (auto& m : mons) {
            Monitor x;
            x.id      = m.value("id", -1);
            x.name    = m.value("name", "");
            x.focused = m.value("focused", false);
            const double sc = m.value("scale", 1.0) > 0 ? m.value("scale", 1.0) : 1.0;
            const bool   turned = m.value("transform", 0) % 2 == 1; // 90 or 270 degrees: sides swapped
            x.width  = (int)std::lround((turned ? m.value("height", 0) : m.value("width", 0)) / sc);
            x.height = (int)std::lround((turned ? m.value("width", 0) : m.value("height", 0)) / sc);
            if (m.contains("activeWorkspace")) x.active_ws = m["activeWorkspace"].value("id", 0);
            monitors.push_back(x);
        }

        windows.clear();
        if (want_windows) {
            for (auto& w : nlohmann::json::parse(request("j/clients"))) {
                if (!w.value("mapped", true)) continue;
                Window x;
                x.address       = w.value("address", "");
                x.cls           = w.value("class", "");
                x.initial_class = w.value("initialClass", "");
                x.title         = w.value("title", "");
                x.monitor       = w.value("monitor", -1);
                if (w.contains("workspace")) x.workspace = w["workspace"].value("name", "");
                windows.push_back(std::move(x));
            }
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "eclipse: couldn't read Hyprland state: %s\n", e.what());
    }
}

bool Hypr::read_events() {
    char    buf[4096];
    ssize_t n;
    bool    ws_changed = false, title_changed = false;
    while ((n = read(m_events_fd, buf, sizeof buf)) > 0) m_pending.append(buf, n);
    if (n == 0) { // Hyprland went away
        close(m_events_fd);
        m_events_fd = -1;
        return false;
    }

    size_t pos;
    while ((pos = m_pending.find('\n')) != std::string::npos) {
        std::string line = m_pending.substr(0, pos);
        m_pending.erase(0, pos + 1);
        auto sep = line.find(">>");
        if (sep == std::string::npos) continue;
        std::string ev   = line.substr(0, sep);
        std::string data = line.substr(sep + 2);

        if (ev == "activewindow") {
            auto comma    = data.find(',');
            active_class  = comma == std::string::npos ? "" : data.substr(0, comma);
            active_title  = comma == std::string::npos ? "" : data.substr(comma + 1);
            title_changed = true;
        } else if (ev == "activelayout") { // keyboard,layout name
            read_layouts();
            title_changed = true;
        } else if (ev == "activewindowv2") {
            active_address = data.empty() || data == "," ? "" : "0x" + data;
            title_changed  = true;
        } else if (ev == "workspacev2" || ev == "createworkspacev2" || ev == "destroyworkspacev2" ||
                   ev == "focusedmonv2" || ev == "moveworkspacev2" || ev == "openwindow" ||
                   ev == "closewindow" || ev == "movewindowv2" || ev == "movewindow" ||
                   ev == "renameworkspace" || ev == "monitoraddedv2" || ev == "monitorremovedv2" ||
                   ev == "activespecialv2" || ev == "changefloatingmode") {
            ws_changed = true;
        } else if (ev == "configreloaded") {
            ws_changed = true;
        }
    }
    if (ws_changed) refresh();
    return ws_changed || title_changed;
}

void Hypr::read_layouts() {
    try {
        for (auto& k : nlohmann::json::parse(request("j/devices")).value("keyboards", nlohmann::json::array())) {
            if (!k.value("main", false)) continue;
            layouts.clear();
            const std::string all = k.value("layout", "");
            for (size_t a = 0; a <= all.size();) {
                size_t b = all.find(',', a);
                if (b == std::string::npos) b = all.size();
                if (b > a) layouts.push_back(all.substr(a, b - a));
                a = b + 1;
            }
            layout_index = k.value("active_layout_index", 0);
            layout_name  = k.value("active_keymap", "");
        }
    } catch (...) {
    }
}

void Hypr::next_layout() {
    if (!m_dir.empty() && layouts.size() > 1) request("switchxkblayout main next"); // the event updates us
}

void Hypr::focus_workspace(int id) {
    if (m_dir.empty()) return;
    request("dispatch hl.dsp.focus({ workspace = " + std::to_string(id) + " })");
}
