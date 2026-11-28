#pragma once
#include <systemd/sd-bus.h>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "icontheme.hpp"
#include "surface.hpp"

// A small org.freedesktop.Notifications server. Popups stack in the top-right corner.
// Left click runs the notification's default action (if any) and dismisses it;
// right click dismisses without acting. Other actions an app offers ("Reply", "Mark as
// read") are buttons along the bottom. The app's icon, or the picture it sends (a contact's
// photo, an album cover), is shown on the left.
class Notifier {
  public:
    explicit Notifier(Client& c);
    ~Notifier();

    bool start();                  // false if another notification daemon is running
    int  fd() const;
    short events() const;
    void process();                // call when the bus fd is ready
    void tick();                   // expire old popups
    int  next_expiry_ms() const;   // how long until tick() has work to do; -1: nothing pending
    void dismiss_all();            // close every popup (SIGRTMIN+1)
    // Run an action on the newest popup: its default action, or the one with this key.
    // False if there is no popup or it has no such action.
    bool invoke_latest(const std::string& key = "default");

    // Bell on the bar
    bool dnd() const { return m_dnd; }
    void set_dnd(bool on);         // Do Not Disturb: only critical notifications pop up
    int  unread() const { return m_unread; }
    void mark_read();              // the history was opened
    void clear_history();
    void forget(long when, const std::string& summary); // one from the history (the panel's ×)
    // Show a notification from eclipsed itself (timeout_ms 0: stays until clicked)
    void post(const std::string& app, const std::string& summary, const std::string& body, int timeout_ms);
    // Into the history too (the shell's own popups otherwise aren't): calendar reminders
    void record(const std::string& app, const std::string& summary, const std::string& body);
    // The same, with a picture and buttons whose clicks come back to `on_action` (key "default"
    // for a click on the popup itself). For eclipsed's own popups: the screenshot that was just taken.
    void post(const std::string& app, const std::string& summary, const std::string& body, int timeout_ms,
              const std::string& picture_path, const std::vector<std::pair<std::string, std::string>>& actions,
              std::function<void(const std::string& key)> on_action);
    std::function<void()> on_change; // bell state changed

    // The history, kept across restarts (notify_history = off: only until logout).
    // `eclipse-launch --notifications` reads it from here.
    static std::string history_path();
    void collect() { m_dead.reset(); } // free a closed popup surface; call once per loop

    // sd-bus method handlers
    int on_notify(sd_bus_message* m);
    int on_close(sd_bus_message* m);

  private:
    std::string m_position; // where the popup surface was put (notify_position)
    struct Note {
        uint32_t    id = 0;
        std::string app, summary, body;
        bool        critical = false;
        bool        has_default_action = false;
        std::vector<std::pair<std::string, std::string>> actions; // key, label; "default" isn't among them
        std::shared_ptr<cairo_surface_t> icon;                     // nullptr: no picture
        std::chrono::steady_clock::time_point expires{}; // zero: never
        int duration_ms = 0; // how long it shows for (its countdown line)
        int         height = 0;  // laid out height
    };

    struct Past {
        long        when = 0;
        std::string app, summary, body;
    };

    void layout();
    void draw(cairo_t* cr, int w, int h);
    void click(uint32_t button, double x, double y);
    void invoke(uint32_t id, const std::string& key);
    void load_history();
    std::shared_ptr<cairo_surface_t> picture(const std::string& path_or_name);
    std::shared_ptr<cairo_surface_t> picture(sd_bus_message* image_data);
    void remove(uint32_t id, uint32_t reason);
    void save_history() const;
    void save_state() const; // $XDG_RUNTIME_DIR/eclipse-state, read by the panels
    void changed() { if (on_change) on_change(); }

    // popups after Serpantinum's (notifications/Notification.qml): 350 wide, 12 apart, the icon (30) in a 40 box
    static constexpr int WIDTH = 350, GAP = 12, MAX_SHOWN = 4, HISTORY = 50, ICON = 30, BOX = 40, BUTTON_H = 28;

    std::vector<Past> m_history;   // newest first
    bool              m_dnd    = false;
    int               m_unread = 0;

    Client&                       m_client;
    sd_bus*                       m_bus  = nullptr;
    sd_bus_slot*                  m_slot = nullptr;
    std::vector<Note>             m_notes;
    uint32_t                      m_next_id = 1;
    std::unique_ptr<LayerSurface> m_surface;
    std::unique_ptr<LayerSurface> m_dead;
    std::unique_ptr<Icons>        m_icons; // made when the first notification with an icon arrives
    std::map<uint32_t, std::function<void(const std::string&)>> m_own; // eclipsed's own popups with buttons
};
