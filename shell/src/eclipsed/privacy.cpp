#include "privacy.hpp"

#include <dirent.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

#include "util.hpp"

namespace fs = std::filesystem;

CameraWatch::CameraWatch() {
    m_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_fd < 0) return;
    inotify_add_watch(m_fd, "/dev", IN_CREATE | IN_ONLYDIR); // a camera plugged in later
    watch_devices();
    rescan();
}

CameraWatch::~CameraWatch() {
    if (m_fd >= 0) close(m_fd);
}

void CameraWatch::watch_devices() {
    std::error_code ec;
    for (auto& e : fs::directory_iterator("/dev", ec))
        if (e.path().filename().string().rfind("video", 0) == 0) {
            const int w = inotify_add_watch(m_fd, e.path().c_str(), IN_OPEN | IN_CLOSE);
            if (w >= 0 && std::find(m_watches.begin(), m_watches.end(), w) == m_watches.end()) m_watches.push_back(w);
        }
}

bool CameraWatch::on_event() {
    alignas(inotify_event) char buf[4096];
    bool device = false, added = false;
    for (ssize_t n; (n = read(m_fd, buf, sizeof buf)) > 0;)
        for (char* p = buf; p < buf + n;) {
            auto* e = reinterpret_cast<inotify_event*>(p);
            if ((e->mask & IN_CREATE) && e->len && !strncmp(e->name, "video", 5)) added = true;
            else if (e->mask & (IN_OPEN | IN_CLOSE)) device = true;
            p += sizeof(inotify_event) + e->len;
        }
    if (added) watch_devices();
    return device ? rescan() : false;
}

bool CameraWatch::rescan() {
    std::vector<std::string> apps;
    DIR* proc = opendir("/proc");
    if (!proc) return false;
    while (dirent* d = readdir(proc)) {
        if (d->d_name[0] < '1' || d->d_name[0] > '9') continue;
        const std::string base = std::string("/proc/") + d->d_name;
        DIR*              fds  = opendir((base + "/fd").c_str()); // only our own processes can be looked into
        if (!fds) continue;
        bool uses = false;
        while (dirent* f = readdir(fds)) {
            char target[64];
            const ssize_t n = readlinkat(dirfd(fds), f->d_name, target, sizeof target - 1);
            if (n > 10 && !strncmp(target, "/dev/video", 10)) { uses = true; break; }
        }
        closedir(fds);
        if (!uses) continue;
        std::string comm = util::trim(util::read_file(base + "/comm").value_or(""));
        if (comm == "pipewire" || comm == "wireplumber" || comm.empty()) continue;
        if (std::find(apps.begin(), apps.end(), comm) == apps.end()) apps.push_back(comm);
    }
    closedir(proc);
    std::sort(apps.begin(), apps.end());
    if (apps == m_apps) return false;
    m_apps = std::move(apps);
    return true;
}
