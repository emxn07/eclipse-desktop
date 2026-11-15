#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

struct App {
    std::string id;       // desktop file id, e.g. "org.mozilla.firefox.desktop"
    std::string name;
    std::string generic;  // GenericName
    std::string comment;
    std::string keywords;
    std::string exec;     // with field codes removed
    bool        terminal = false;
    std::string icon;     // Icon= (a theme name or a path)
    std::string wm_class; // StartupWMClass=, how its windows identify themselves
    std::string categories; // Categories=, lower case, space separated: "network webbrowser"
    struct Action {
        std::string name, exec; // "New Private Window", "firefox --private-window"
    };
    std::vector<Action> actions; // [Desktop Action ...] sections
    std::string exec_codes; // Exec= as written, %f/%u and all (for opening files with it)
    bool        no_display = false; // NoDisplay=true: a file handler, not listed among apps
};

// Reads .desktop files from the XDG data dirs. User entries override system ones.
std::vector<App> load_apps();

// Changes whenever a .desktop file is added, removed or replaced in any applications folder
// (cheap: one stat per folder). Lets a waiting launcher know its list is still current.
std::string apps_stamp();

// One app by desktop id ("firefox" or "firefox.desktop") or by name; nullptr if not found.
const App* find_app(const std::vector<App>& apps, const std::string& key);

// Opening files and web addresses with the app set for their type, as xdg-open does, but
// without its ~80 ms of shell script per question, so the launcher can say which app it is
// while you type. The databases are read once per process, when first needed.
std::string        mime_type(const std::string& path);   // from the file name (shared-mime-info's globs2); inode/directory for folders
std::optional<App> default_app(const std::string& mime); // [Default Applications] in mimeapps.list, then mimeinfo.cache
std::optional<App> app_by_id(const std::string& id);     // one desktop file, NoDisplay ones included
std::string        open_command(const App& a, const std::string& target); // its Exec with the file or address put in
std::string        shell_quote(const std::string& s);

// Launch counts, so apps you use often rise to the top.
class History {
  public:
    History();
    int  count(const std::string& id) const;
    void bump(const std::string& id);

  private:
    std::string                m_path;
    std::map<std::string, int> m_counts;
};

// Higher is better; 0 means no match. `query` must be lower case.
int score(const App& a, const std::string& query);

std::string lower(std::string s);
