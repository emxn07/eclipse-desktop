#pragma once
#include <functional>
#include <string>
#include <vector>

// Talks to Hyprland over its two UNIX sockets:
//   .socket.sock   request/response (like hyprctl)
//   .socket2.sock  a stream of "event>>data" lines
class Hypr {
  public:
    struct Workspace {
        int         id = 0;
        std::string name;
        std::string monitor;
        int         windows = 0;
    };
    struct Window {
        std::string address;       // "0x55..."
        std::string cls, initial_class, initial_title;
        int         workspace = 0; // negative: a special workspace
    };
    struct Monitor {
        std::string name;
        int         active_ws = 0;
        bool        focused   = false;
    };

    bool        connect();          // false when not running under Hyprland
    bool        available() const { return m_events_fd >= 0; }
    int         events_fd() const { return m_events_fd; }

    // Read pending events. Returns true if bar state changed.
    bool        read_events();
    void        refresh();          // re-query workspaces and monitors

    void        focus_workspace(int id);
    std::string request(const std::string& cmd);

    std::vector<Workspace> workspaces;
    std::vector<Monitor>   monitors;
    std::vector<Window>    windows;
    std::string            active_address;
    std::string            active_title;
    std::string            active_class;

  private:
    std::string m_dir;
    int         m_events_fd = -1;
    std::string m_pending;
};
