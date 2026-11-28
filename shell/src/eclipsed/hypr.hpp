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
        bool        fullscreen = false; // a window fills the screen there (a game, a video)
    };
    struct Window {
        std::string address;        // "0x55..."
        std::string cls, initial_class, title;
        std::string workspace;      // its name: "3", or "special:minimized" while minimised
        int         monitor = -1;   // Monitor::id
    };
    struct Monitor {
        int         id = -1;
        std::string name;
        int         active_ws = 0;
        bool        focused   = false;
        int         width = 0, height = 0; // logical px (the mode divided by the scale)
    };

    bool        connect();          // false when not running under Hyprland
    bool        available() const { return m_events_fd >= 0; }
    int         events_fd() const { return m_events_fd; }

    // Read pending events. Returns true if bar state changed.
    bool        read_events();
    void        refresh();          // re-query workspaces and monitors (and windows, if wanted)
    bool        want_windows = false; // keep `windows` up to date (the taskbar)

    void        focus_workspace(int id);
    std::string request(const std::string& cmd);

    std::vector<Workspace> workspaces;
    std::vector<Monitor>   monitors;
    std::vector<Window>    windows; // in the order they were opened
    std::string            active_address;
    std::string            active_title;
    std::string            active_class;
    // The main keyboard's layouts ("gb", "us"...) and which is in use
    std::vector<std::string> layouts;
    int                      layout_index = 0;
    std::string              layout_name; // "English (UK)"
    void                     read_layouts();
    void                     next_layout();

  private:
    std::string m_dir;
    int         m_events_fd = -1;
    std::string m_pending;
};
