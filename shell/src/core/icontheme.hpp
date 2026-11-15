#pragma once
#include <cairo.h>

#include <map>
#include <string>
#include <vector>

// Application icons, found the way the freedesktop icon-theme spec describes: your icon
// theme first, then the themes it inherits from, then hicolor and /usr/share/pixmaps.
//
// Looking an icon up and drawing it (most themes ship SVGs) costs a few milliseconds, so
// each one is done once and the finished pixels are kept in ~/.cache/eclipse/icons. After
// that an icon is a single small file read: no theme lookup, no image decoder. A cached
// icon is thrown away automatically when the file it came from changes.
class Icons {
  public:
    explicit Icons(int px); // the size they will be drawn at, in device pixels
    ~Icons();
    Icons(const Icons&)            = delete;
    Icons& operator=(const Icons&) = delete;

    // The icon for an `Icon=` value (a theme name or an absolute path). The surface belongs
    // to this object. nullptr when nothing suitable exists anywhere; draw a fallback glyph.
    cairo_surface_t* get(const std::string& name);

    // Like get(), but only answers from memory or the disk cache: never searches or draws.
    // `known` says whether the answer is final (false: get() would have to go and look).
    cairo_surface_t* peek(const std::string& name, bool& known);

    int px() const { return m_px; }

    // The icon theme in use (gtk settings, then KDE's, then Adwaita). eclipse.conf: icon_theme
    static std::string theme_name();

  private:
    struct Dir {
        std::string path; // relative to the theme folder, e.g. "apps/48"
        int         size = 48, scale = 1, min = 0, max = 0, threshold = 2;
        char        type = 't'; // f(ixed), s(calable), t(hreshold)
    };
    struct Theme {
        std::vector<std::string> roots; // every folder holding this theme (user's, then system)
        std::vector<Dir>         dirs;
        std::vector<std::string> inherits;
    };

    std::string      find(const std::string& name);
    std::string      find_in_theme(const std::string& theme, const std::string& name, int depth);
    const Theme&     theme(const std::string& name);
    cairo_surface_t* render(const std::string& file);
    std::string      cache_file(const std::string& name) const;
    cairo_surface_t* read_cache(const std::string& name, bool& known);
    void             write_cache(const std::string& name, const std::string& source, cairo_surface_t* s);

    int                                     m_px;
    std::string                             m_theme, m_cache_dir;
    std::vector<std::string>                m_bases; // icon folders, in priority order
    std::map<std::string, Theme>            m_themes;
    std::map<std::string, cairo_surface_t*> m_loaded; // nullptr: known to have no icon
};
