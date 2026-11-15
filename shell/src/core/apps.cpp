#include "apps.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "util.hpp"

namespace fs = std::filesystem;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

namespace {

std::string strip_field_codes(const std::string& exec) {
    std::string out;
    for (size_t i = 0; i < exec.size(); i++) {
        if (exec[i] == '%' && i + 1 < exec.size()) {
            if (exec[i + 1] == '%') out += '%';
            i++; // drop %f, %U, %c, ...
            continue;
        }
        out += exec[i];
    }
    return util::trim(out);
}

bool parse(const fs::path& p, App& app) {
    std::ifstream f(p);
    if (!f) return false;
    std::string line, type;
    bool        in_entry = false, hidden = false;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            in_entry = line == "[Desktop Entry]";
            continue;
        }
        if (!in_entry) continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = util::trim(line.substr(0, eq)), v = util::trim(line.substr(eq + 1));
        if (k == "Type") type = v;
        else if (k == "Name") app.name = v;
        else if (k == "GenericName") app.generic = v;
        else if (k == "Comment") app.comment = v;
        else if (k == "Keywords") app.keywords = v;
        else if (k == "Exec") app.exec = strip_field_codes(v);
        else if (k == "Terminal") app.terminal = v == "true";
        else if (k == "Icon") app.icon = v;
        else if (k == "StartupWMClass") app.wm_class = v;
        else if ((k == "NoDisplay" || k == "Hidden") && v == "true") hidden = true;
    }
    return type == "Application" && !hidden && !app.name.empty() && !app.exec.empty();
}

std::vector<std::string> data_dirs() {
    std::vector<std::string> dirs{util::env_or("XDG_DATA_HOME", util::home() + "/.local/share")};
    std::stringstream        ss(util::env_or("XDG_DATA_DIRS", "/usr/local/share:/usr/share"));
    std::string              d;
    while (std::getline(ss, d, ':'))
        if (!d.empty()) dirs.push_back(d);
    return dirs;
}

} // namespace

std::vector<App> load_apps() {
    std::vector<App>      apps;
    std::set<std::string> seen; // desktop ids already decided (earlier dirs win, hidden ones too)
    for (auto& dir : data_dirs()) {
        fs::path base = fs::path(dir) / "applications";
        std::error_code ec;
        if (!fs::is_directory(base, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec || it->path().extension() != ".desktop") continue;
            std::string id = fs::relative(it->path(), base, ec).string();
            std::replace(id.begin(), id.end(), '/', '-');
            if (!seen.insert(id).second) continue;
            App a;
            a.id = id;
            if (parse(it->path(), a)) apps.push_back(std::move(a));
        }
    }
    return apps;
}

const App* find_app(const std::vector<App>& apps, const std::string& key) {
    std::string k = lower(key);
    for (auto& a : apps)
        if (lower(a.id) == k || lower(a.id) == k + ".desktop") return &a;
    for (auto& a : apps)
        if (lower(a.name) == k) return &a;
    return nullptr;
}

History::History() {
    std::string dir = util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse";
    std::error_code ec;
    fs::create_directories(dir, ec);
    m_path = dir + "/launch-history";
    std::ifstream f(m_path);
    int           n;
    std::string   id;
    while (f >> n && std::getline(f >> std::ws, id)) m_counts[id] = n;
}

int History::count(const std::string& id) const {
    auto it = m_counts.find(id);
    return it == m_counts.end() ? 0 : it->second;
}

void History::bump(const std::string& id) {
    m_counts[id]++;
    std::ofstream f(m_path, std::ios::trunc);
    for (auto& [k, v] : m_counts) f << v << ' ' << k << '\n';
}

int score(const App& a, const std::string& q) {
    if (q.empty()) return 1;
    std::string name = lower(a.name);
    if (name.rfind(q, 0) == 0) return 1000 - (int)name.size();          // prefix
    // start of a later word: "code" matches "Visual Studio Code"
    for (size_t p = name.find(' '); p != std::string::npos; p = name.find(' ', p + 1))
        if (name.compare(p + 1, q.size(), q) == 0) return 800 - (int)name.size();
    if (auto p = name.find(q); p != std::string::npos) return 600 - (int)p;
    std::string extra = lower(a.generic + " " + a.keywords + " " + a.exec);
    if (extra.find(q) != std::string::npos) return 400;
    // letters in order: "ffx" matches "Firefox"
    size_t i = 0, gaps = 0, last = 0;
    for (size_t j = 0; j < name.size() && i < q.size(); j++) {
        if (name[j] == q[i]) {
            if (i > 0) gaps += j - last - 1;
            last = j;
            i++;
        }
    }
    if (i == q.size()) return std::max(1, 200 - (int)gaps * 10);
    return 0;
}
