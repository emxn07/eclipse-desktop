#include "apps.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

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
    bool        in_entry = false, in_action = false, hidden = false;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            in_entry  = line == "[Desktop Entry]";
            in_action = line.rfind("[Desktop Action ", 0) == 0;
            if (in_action) app.actions.push_back({});
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = util::trim(line.substr(0, eq)), v = util::trim(line.substr(eq + 1));
        if (in_action) {
            if (k == "Name") app.actions.back().name = v;
            else if (k == "Exec") app.actions.back().exec = strip_field_codes(v);
            continue;
        }
        if (!in_entry) continue;
        if (k == "Type") type = v;
        else if (k == "Name") app.name = v;
        else if (k == "GenericName") app.generic = v;
        else if (k == "Comment") app.comment = v;
        else if (k == "Keywords") app.keywords = v;
        else if (k == "Exec") app.exec = strip_field_codes(v), app.exec_codes = v;
        else if (k == "Terminal") app.terminal = v == "true";
        else if (k == "Icon") app.icon = v;
        else if (k == "StartupWMClass") app.wm_class = v;
        else if (k == "Categories") {
            for (char c : v) app.categories += c == ';' ? ' ' : (char)std::tolower((unsigned char)c);
            app.categories = util::trim(app.categories);
        }
        else if (k == "Hidden" && v == "true") hidden = true;
        else if (k == "NoDisplay" && v == "true") app.no_display = true;
    }
    std::erase_if(app.actions, [](const App::Action& a) { return a.name.empty() || a.exec.empty(); });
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
            std::string id = it->path().string().substr(base.string().size() + 1); // path below applications/
            std::replace(id.begin(), id.end(), '/', '-');
            if (!seen.insert(id).second) continue;
            App a;
            a.id = id;
            if (parse(it->path(), a) && !a.no_display) apps.push_back(std::move(a));
        }
    }
    return apps;
}

std::string apps_stamp() {
    std::string stamp;
    for (auto& dir : data_dirs()) {
        fs::path        base = fs::path(dir) / "applications";
        std::error_code ec;
        if (!fs::is_directory(base, ec)) continue;
        auto add = [&](const fs::path& p) {
            auto t = fs::last_write_time(p, ec);
            if (!ec) stamp += p.string() + ":" + std::to_string(t.time_since_epoch().count()) + ";";
        };
        add(base);
        for (auto it = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec))
            if (!ec && it->is_directory(ec)) add(it->path());
    }
    return stamp;
}

const App* find_app(const std::vector<App>& apps, const std::string& key) {
    std::string k = lower(key);
    for (auto& a : apps)
        if (lower(a.id) == k || lower(a.id) == k + ".desktop") return &a;
    for (auto& a : apps)
        if (lower(a.name) == k) return &a;
    for (auto& a : apps) { // the command it runs: "code" for Visual Studio Code (com.microsoft.VSCode)
        std::string cmd = a.exec.substr(0, a.exec.find(' '));
        cmd             = cmd.substr(cmd.rfind('/') + 1);
        if (lower(cmd) == k) return &a;
    }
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
    std::string extra = lower(a.generic + " " + a.keywords + " " + a.exec) + " " + a.categories;
    if (extra.find(q) != std::string::npos) return 400;
    // a category, singular or plural, whole or begun: "games" finds Game, "dev" finds Development
    if (q.size() >= 3) {
        std::istringstream cats(a.categories);
        for (std::string c; cats >> c;)
            if (c.size() >= 4 && (q.rfind(c, 0) == 0 || c.rfind(q, 0) == 0)) return 350;
    }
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

// ------------------------------------------------------------------ opening files by type
std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

namespace {

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream        ss(s);
    for (std::string x; std::getline(ss, x, sep);)
        if (!x.empty()) out.push_back(x);
    return out;
}

// globs2 lines are "weight:type:pattern[:flags]", heaviest first. Only "*.ext" and whole
// names are used (they cover nearly everything); the first, heaviest, entry for each wins.
struct Globs {
    std::map<std::string, std::string> ext, ext_cs, name, name_cs;
    std::map<std::string, std::vector<std::string>> parents; // subclasses: text/x-c++src -> text/plain...
};
const Globs& globs() {
    static Globs g = [] {
        Globs out;
        auto dirs = data_dirs();
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) { // so earlier (user) folders override
            std::ifstream f(*it + "/mime/globs2");
            for (std::string line; std::getline(f, line);) {
                if (line.empty() || line[0] == '#') continue;
                auto parts = split(line, ':');
                if (parts.size() < 3) continue;
                const std::string& type = parts[1];
                const std::string& pat  = parts[2];
                const bool         cs   = parts.size() > 3 && parts[3].find("cs") != std::string::npos;
                if (pat.rfind("*.", 0) == 0 && pat.find_first_of("*?[", 2) == std::string::npos) {
                    auto& m = cs ? out.ext_cs : out.ext;
                    m.try_emplace(cs ? pat.substr(2) : lower(pat.substr(2)), type);
                } else if (pat.find_first_of("*?[") == std::string::npos) {
                    (cs ? out.name_cs : out.name).try_emplace(cs ? pat : lower(pat), type);
                }
            }
            std::ifstream sub(*it + "/mime/subclasses");
            for (std::string child, parent; sub >> child >> parent;) out.parents[child].push_back(parent);
        }
        return out;
    }();
    return g;
}

std::vector<std::string> config_dirs() {
    std::vector<std::string> dirs{util::env_or("XDG_CONFIG_HOME", util::home() + "/.config")};
    for (auto& d : split(util::env_or("XDG_CONFIG_DIRS", "/etc/xdg"), ':')) dirs.push_back(d);
    return dirs;
}

// The ids listed for `mime` in one section of a .list or .cache file
std::vector<std::string> listed(const std::string& file, const std::string& section, const std::string& mime) {
    std::ifstream f(file);
    bool          in = false;
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line[0] == '[') { in = line == section; continue; }
        if (in && line.size() > mime.size() && line.compare(0, mime.size(), mime) == 0 && line[mime.size()] == '=')
            return split(line.substr(mime.size() + 1), ';');
    }
    return {};
}

std::optional<App> lookup(const std::string& mime) {
    // The order xdg-mime uses: every mimeapps.list (the desktop's own first), user before
    // system, then the cache that update-desktop-database writes. [Added Associations] is
    // not consulted for the default, by xdg-open either.
    std::vector<std::string> names;
    for (auto& d : split(lower(util::env_or("XDG_CURRENT_DESKTOP", "")), ':')) names.push_back(d + "-mimeapps.list");
    names.push_back("mimeapps.list");
    std::vector<std::string> dirs = config_dirs();
    for (auto& d : data_dirs()) dirs.push_back(d + "/applications");
    for (auto& dir : dirs)
        for (auto& n : names)
            for (auto& id : listed(dir + "/" + n, "[Default Applications]", mime))
                if (auto a = app_by_id(id)) return a;
    for (auto& d : data_dirs())
        for (auto& id : listed(d + "/applications/mimeinfo.cache", "[MIME Cache]", mime))
            if (auto a = app_by_id(id)) return a;
    return std::nullopt;
}

} // namespace

std::string mime_type(const std::string& path) {
    std::error_code ec;
    if (fs::is_directory(path, ec)) return "inode/directory";
    const std::string name = fs::path(path).filename().string();
    const Globs&      g    = globs();
    if (auto it = g.name_cs.find(name); it != g.name_cs.end()) return it->second;
    if (auto it = g.name.find(lower(name)); it != g.name.end()) return it->second;
    for (size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', dot + 1)) { // longest first: .tar.gz before .gz
        const std::string ext = name.substr(dot + 1);
        if (auto it = g.ext_cs.find(ext); it != g.ext_cs.end()) return it->second;
        if (auto it = g.ext.find(lower(ext)); it != g.ext.end()) return it->second;
    }
    // No telling from the name: text if the start of it has no NUL bytes
    std::ifstream f(path, std::ios::binary);
    char          buf[512];
    f.read(buf, sizeof buf);
    const auto n = f.gcount();
    if (!f.bad() && n >= 0 && std::find(buf, buf + n, '\0') == buf + n && fs::is_regular_file(path, ec)) return "text/plain";
    return "application/octet-stream";
}

std::optional<App> default_app(const std::string& mime) {
    static std::map<std::string, std::optional<App>> cache;
    if (auto it = cache.find(mime); it != cache.end()) return it->second;
    std::optional<App> a = lookup(mime);
    // Nothing for this exact type: try what it is a kind of (C++ source is text)
    if (!a) {
        std::vector<std::string> todo = {mime};
        for (int depth = 0; depth < 3 && !a && !todo.empty(); depth++) {
            std::vector<std::string> next;
            for (auto& t : todo)
                if (auto it = globs().parents.find(t); it != globs().parents.end())
                    for (auto& p : it->second) next.push_back(p);
            for (auto& t : next)
                if ((a = lookup(t))) break;
            todo = next;
        }
        if (!a && mime.rfind("text/", 0) == 0 && mime != "text/plain") a = lookup("text/plain");
    }
    return cache[mime] = a;
}

std::optional<App> app_by_id(const std::string& id) {
    for (auto& dir : data_dirs()) {
        const fs::path  p = fs::path(dir) / "applications" / id;
        std::error_code ec;
        if (!fs::exists(p, ec)) continue;
        App a;
        a.id = id;
        if (parse(p, a)) return a;
        return std::nullopt; // the first one found decides, even when it hides the app
    }
    return std::nullopt;
}

std::string open_command(const App& a, const std::string& target) {
    std::string cmd;
    bool        put = false;
    const std::string& e = a.exec_codes.empty() ? a.exec : a.exec_codes;
    for (size_t i = 0; i < e.size(); i++) {
        if (e[i] != '%' || i + 1 >= e.size()) { cmd += e[i]; continue; }
        const char c = e[++i];
        if (c == '%') cmd += '%';
        else if (c == 'f' || c == 'F' || c == 'u' || c == 'U') {
            if (!put) cmd += shell_quote(target);
            put = true;
        } else if (c == 'c') cmd += shell_quote(a.name);
        // %i, %k and the deprecated ones: dropped
    }
    if (!put) cmd += " " + shell_quote(target);
    return util::trim(cmd);
}
