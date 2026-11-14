#pragma once
#include <map>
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
};

// Reads .desktop files from the XDG data dirs. User entries override system ones.
std::vector<App> load_apps();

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
