#include "icontheme.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "config.hpp"
#include "image.hpp"
#include "util.hpp"

namespace {

constexpr uint32_t MAGIC        = 0x32494345; // "ECI2": the source is "path\nwhere it really is" (see read_cache)
constexpr long     RETRY_MISSING = 24 * 3600; // look again for an icon we couldn't find, once a day

bool readable(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

// Where a path really leads (symlinks followed), or "" if it can't be resolved
std::string real_of(const std::string& p) {
    char* r = realpath(p.c_str(), nullptr);
    if (!r) return "";
    std::string out = r;
    free(r);
    return out;
}

long mtime_of(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 ? (long)st.st_mtime : -1;
}

// `key=value` from one section of an ini-style file ("" if absent)
std::string ini_value(const std::string& file, const std::string& section, const std::string& key) {
    std::ifstream f(file);
    std::string   line;
    bool          in = false;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') { in = line == "[" + section + "]"; continue; }
        if (!in) continue;
        auto eq = line.find('=');
        if (eq != std::string::npos && util::trim(line.substr(0, eq)) == key) return util::trim(line.substr(eq + 1));
    }
    return "";
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream        ss(s);
    for (std::string part; std::getline(ss, part, sep);)
        if (!(part = util::trim(part)).empty()) out.push_back(part);
    return out;
}

} // namespace

std::string Icons::theme_name() {
    if (!config().icon_theme.empty()) return config().icon_theme;
    const std::string cfg = util::env_or("XDG_CONFIG_HOME", util::home() + "/.config");
    for (const char* gtk : {"/gtk-4.0/settings.ini", "/gtk-3.0/settings.ini"}) {
        std::string t = ini_value(cfg + gtk, "Settings", "gtk-icon-theme-name");
        if (!t.empty()) return t;
    }
    std::string kde = ini_value(cfg + "/kdeglobals", "Icons", "Theme");
    return kde.empty() ? "Adwaita" : kde;
}

Icons::Icons(int px) : m_px(std::max(8, px)), m_theme(theme_name()) {
    const std::string home = util::home();
    m_bases.push_back(util::env_or("XDG_DATA_HOME", home + "/.local/share") + "/icons");
    m_bases.push_back(home + "/.icons");
    for (auto& d : split(util::env_or("XDG_DATA_DIRS", "/usr/local/share:/usr/share"), ':')) m_bases.push_back(d + "/icons");
    m_cache_dir = util::env_or("XDG_CACHE_HOME", home + "/.cache") + "/eclipse/icons/" + m_theme + "-" + std::to_string(m_px);
    std::error_code ec;
    std::filesystem::create_directories(m_cache_dir, ec);
}

Icons::~Icons() {
    for (auto& [name, s] : m_loaded)
        if (s) cairo_surface_destroy(s);
}

// ------------------------------------------------------------------ the on-disk cache
// One file per icon: a small header (where it came from and when that file last changed),
// then the pixels exactly as cairo wants them. A header with no pixels means "no icon".
struct CacheHeader {
    uint32_t magic, w, h, path_len;
    int64_t  mtime;
};

std::string Icons::cache_file(const std::string& name) const {
    std::string safe;
    for (char c : name) safe += (isalnum((unsigned char)c) || c == '-' || c == '.' || c == '_') ? c : '_';
    if (safe.size() > 96 || name[0] == '/') { // long names and paths: keep the end, add a hash of the lot
        uint64_t h = 1469598103934665603ull;
        for (unsigned char c : name) h = (h ^ c) * 1099511628211ull;
        char hex[20];
        snprintf(hex, sizeof hex, "%016llx", (unsigned long long)h);
        safe = safe.substr(safe.size() > 40 ? safe.size() - 40 : 0) + "-" + hex;
    }
    return m_cache_dir + "/" + safe;
}

cairo_surface_t* Icons::read_cache(const std::string& name, bool& known) {
    known = false;
    FILE* f = fopen(cache_file(name).c_str(), "rb");
    if (!f) return nullptr;
    CacheHeader      h{};
    cairo_surface_t* out = nullptr;
    std::string      src;
    if (fread(&h, sizeof h, 1, f) == 1 && h.magic == MAGIC && h.path_len < 4096) {
        src.resize(h.path_len);
        if (h.path_len == 0 || fread(src.data(), 1, h.path_len, f) == h.path_len) {
            if (h.w == 0) { // recorded as missing; believe it for a day
                known = time(nullptr) - h.mtime < RETRY_MISSING;
            } else if (h.w == (uint32_t)m_px && h.h == (uint32_t)m_px) {
                // Still the same file? Its time, and where it really is: on NixOS every icon is a
                // link into the Nix store, whose files all date from 1970, so an updated icon
                // shows only in where the link now leads.
                const size_t      nl   = src.find('\n');
                const std::string path = src.substr(0, nl);
                const std::string real = nl == std::string::npos ? "" : src.substr(nl + 1);
                if (mtime_of(path) == h.mtime && real == real_of(path)) {
                    out                  = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, m_px, m_px);
                    unsigned char* data  = cairo_image_surface_get_data(out);
                    const int      stride = cairo_image_surface_get_stride(out);
                    bool           ok     = cairo_surface_status(out) == CAIRO_STATUS_SUCCESS;
                    for (int y = 0; ok && y < m_px; y++) ok = fread(data + (size_t)y * stride, 4, m_px, f) == (size_t)m_px;
                    if (ok) {
                        cairo_surface_mark_dirty(out);
                        known = true;
                    } else {
                        cairo_surface_destroy(out);
                        out = nullptr;
                    }
                }
            }
        }
    }
    fclose(f);
    return out;
}

void Icons::write_cache(const std::string& name, const std::string& source, cairo_surface_t* s) {
    const std::string path = cache_file(name), tmp = path + ".tmp" + std::to_string(getpid());
    FILE*             f    = fopen(tmp.c_str(), "wb");
    if (!f) return;
    const std::string where = source.empty() ? "" : source + "\n" + real_of(source); // (read_cache)
    CacheHeader h{MAGIC, s ? (uint32_t)m_px : 0, s ? (uint32_t)m_px : 0, (uint32_t)where.size(),
                  s ? (int64_t)mtime_of(source) : (int64_t)time(nullptr)};
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && (where.empty() || fwrite(where.data(), 1, where.size(), f) == where.size());
    if (s && ok) {
        cairo_surface_flush(s);
        const unsigned char* data   = cairo_image_surface_get_data(s);
        const int            stride = cairo_image_surface_get_stride(s);
        for (int y = 0; ok && y < m_px; y++) ok = fwrite(data + (size_t)y * stride, 4, m_px, f) == (size_t)m_px;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) rename(tmp.c_str(), path.c_str()); // atomic: another launcher never sees half a file
    else unlink(tmp.c_str());
}

// ------------------------------------------------------------------ finding the file
const Icons::Theme& Icons::theme(const std::string& name) {
    auto it = m_themes.find(name);
    if (it != m_themes.end()) return it->second;
    Theme t;
    for (auto& base : m_bases) {
        const std::string root = base + "/" + name;
        if (!readable(root + "/index.theme")) {
            struct stat st; // a theme can be spread over several folders; only one holds the index
            if (stat(root.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) t.roots.push_back(root);
            continue;
        }
        t.roots.push_back(root);
        if (!t.dirs.empty()) continue; // the first index wins
        std::ifstream f(root + "/index.theme");
        std::string   line, section;
        Dir*          cur = nullptr;
        std::vector<std::string> listed;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (line[0] == '[') {
                section = line.substr(1, line.find(']') - 1);
                cur     = nullptr;
                if (std::find(listed.begin(), listed.end(), section) != listed.end()) {
                    t.dirs.push_back({});
                    cur       = &t.dirs.back();
                    cur->path = section;
                }
                continue;
            }
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = util::trim(line.substr(0, eq)), v = util::trim(line.substr(eq + 1));
            if (section == "Icon Theme") {
                if (k == "Inherits") t.inherits = split(v, ',');
                else if (k == "Directories" || k == "ScaledDirectories") {
                    auto more = split(v, ',');
                    listed.insert(listed.end(), more.begin(), more.end());
                }
            } else if (cur) {
                if (k == "Size") cur->size = atoi(v.c_str());
                else if (k == "Scale") cur->scale = std::max(1, atoi(v.c_str()));
                else if (k == "MinSize") cur->min = atoi(v.c_str());
                else if (k == "MaxSize") cur->max = atoi(v.c_str());
                else if (k == "Threshold") cur->threshold = atoi(v.c_str());
                else if (k == "Type") cur->type = v == "Fixed" ? 'f' : v == "Scalable" ? 's' : 't';
            }
        }
    }
    return m_themes[name] = std::move(t);
}

std::string Icons::find_in_theme(const std::string& name_of_theme, const std::string& icon, int depth) {
    const Theme& t = theme(name_of_theme);
    // Best folder first: one made for this size, else the smallest bigger one (shrinking
    // looks better than stretching), else the biggest smaller one.
    std::vector<std::pair<int, const Dir*>> order;
    for (auto& d : t.dirs) {
        const int lo = (d.type == 's' ? (d.min ? d.min : d.size) : d.type == 't' ? d.size - d.threshold : d.size) * d.scale;
        const int hi = (d.type == 's' ? (d.max ? d.max : d.size) : d.type == 't' ? d.size + d.threshold : d.size) * d.scale;
        int cost     = m_px < lo ? lo - m_px : m_px > hi ? (m_px - hi) * 8 + 4096 : 0;
        if (d.type == 's' && cost) cost = cost > 4096 ? 2048 : cost / 2; // vector art scales cleanly either way
        order.push_back({cost, &d});
    }
    std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (auto& [cost, d] : order)
        for (auto& root : t.roots)
            for (const char* ext : {".png", ".svg"}) {
                std::string p = root + "/" + d->path + "/" + icon + ext;
                if (readable(p)) return p;
            }
    if (depth < 6)
        for (auto& parent : t.inherits) {
            if (parent == "hicolor") continue; // always tried last, by find()
            std::string p = find_in_theme(parent, icon, depth + 1);
            if (!p.empty()) return p;
        }
    return "";
}

std::string Icons::find(const std::string& name) {
    if (name.empty()) return "";
    if (name[0] == '/') return readable(name) ? name : "";
    std::string icon = name;
    for (const char* ext : {".png", ".svg", ".xpm"}) // some desktop files wrongly include the extension
        if (icon.size() > 4 && icon.compare(icon.size() - 4, 4, ext) == 0) icon.resize(icon.size() - 4);

    std::vector<std::string> tries{icon};
    std::string              low = icon;
    for (auto& c : low) c = (char)tolower((unsigned char)c);
    if (low != icon) tries.push_back(low);
    if (auto dot = low.rfind('.'); dot != std::string::npos && dot + 1 < low.size()) tries.push_back(low.substr(dot + 1)); // org.gnome.Maps -> maps

    for (auto& t : tries) {
        std::string p = find_in_theme(m_theme, t, 0);
        if (p.empty() && m_theme != "hicolor") p = find_in_theme("hicolor", t, 0);
        if (!p.empty()) return p;
        for (auto& base : m_bases) {
            // .../share/icons -> .../share/pixmaps, and loose files directly in the icons folder
            for (std::string dir : {base.substr(0, base.rfind('/')) + "/pixmaps", base})
                for (const char* ext : {".png", ".svg"}) {
                    std::string f = dir + "/" + t + ext;
                    if (readable(f)) return f;
                }
        }
    }
    return "";
}

// ------------------------------------------------------------------ drawing it once
cairo_surface_t* Icons::render(const std::string& file) {
    cairo_surface_t* src = image::load(file, m_px, m_px);
    if (!src) return nullptr;
    const int w = cairo_image_surface_get_width(src), h = cairo_image_surface_get_height(src);
    if (w <= 0 || h <= 0) { cairo_surface_destroy(src); return nullptr; }
    if (w == m_px && h == m_px && cairo_image_surface_get_format(src) == CAIRO_FORMAT_ARGB32) return src;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, m_px, m_px);
    cairo_t*         cr  = cairo_create(out);
    const double     s   = std::min((double)m_px / w, (double)m_px / h);
    cairo_translate(cr, (m_px - w * s) / 2, (m_px - h * s) / 2);
    cairo_scale(cr, s, s);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(src);
    cairo_surface_flush(out);
    return out;
}

cairo_surface_t* Icons::peek(const std::string& name, bool& known) {
    known = true;
    if (name.empty()) return nullptr;
    if (auto it = m_loaded.find(name); it != m_loaded.end()) return it->second;
    cairo_surface_t* s = read_cache(name, known);
    if (known) m_loaded[name] = s;
    return s;
}

cairo_surface_t* Icons::get(const std::string& name) {
    bool             known = false;
    cairo_surface_t* s     = peek(name, known);
    if (known) return s;
    const std::string file = find(name);
    s                      = file.empty() ? nullptr : render(file);
    write_cache(name, s ? file : "", s);
    return m_loaded[name] = s;
}
