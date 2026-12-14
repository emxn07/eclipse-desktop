#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio.hpp"
#include "custom.hpp"
#include "backlight.hpp"
#include "hypr.hpp"
#include "notify.hpp"
#include "status.hpp"
#include "surface.hpp"
#include "sysinfo.hpp"
#include "theme.hpp"
#include "taskbar.hpp"
#include "timer.hpp"
#include "tray.hpp"
#include "visualizer.hpp"
#include "weather.hpp"

// Values every bar shows; updated by the main loop, read by each Bar when drawing.
struct BarState {
    Hypr*     hypr   = nullptr;
    Notifier* notes  = nullptr;
    Status*   status = nullptr;
    SysInfo*  sys    = nullptr;
    Audio*    audio  = nullptr;
    Tray*     tray   = nullptr; // only while the tray widget is on the bar
    Taskbar*  taskbar = nullptr; // only while the taskbar widget is on the bar
    const Visualizer* viz = nullptr; // bars for the `visualizer` widget, while music plays
    // Show (non-empty text) or hide the tooltip for a widget centred at bar-relative x
    std::function<void(Output*, int x, const std::string& text)> tooltip;
    bool                  awake = false;     // "stay awake" is on
    bool                  agent_busy = false; // the agent (eclipse-agent) is working on an ask
    cairo_surface_t*      agent_icon = nullptr; // the claude widget's logo (the eclipse-agent app's icon), if found
    std::string           agent_question;     // ... this one
    std::function<void()> toggle_awake;
    // Open the launcher or a panel with these arguments (eclipsed hands them to the standby launcher)
    std::function<void(const std::vector<std::string>&)> launch;
    // bar_autohide: the pointer left a bar; eclipsed calls tuck() on the bars a moment later
    std::function<void()> autohide_soon;

    std::string         clock;
    int                 cpu = 0;
    double              mem_used = 0, mem_total = 0;
    SysInfo::Net        net;
    Audio::State        vol;
    backlight::State    bright;
    SysInfo::Battery    bat;
    Status::Media       media;
    Status::Bluetooth   bt;
    Audio::Privacy           privacy;     // microphone, cameras and screens in use, through PipeWire
    std::vector<std::string> camera_apps; // programs holding a camera themselves (CameraWatch)
    bool                     caps_lock = false;
    Custom*                  custom = nullptr; // your own widgets (custom.NAME)
    Timer*                   timer  = nullptr; // the `focus` widget
    std::string              next_event; // from the calendars: "CS118 at 14:00 (in 25 min)"
    weather::Report          weather;
    std::string              weather_problem; // why there's no weather (no place set...)
};

// The bar. Which widgets it shows, and where, comes from bar_left / bar_center /
// bar_right in eclipse.conf; see dots/eclipse/eclipse.conf for the list.
class Bar {
  public:
    Bar(Client& c, Output* o, BarState& st);
    ~Bar();
    Output* output() const { return m_output; }
    // bar_autohide: shrink to the strip along the edge, unless the pointer is on the bar
    void    tuck();
    void    redraw() { m_full = true; m_surface->request_redraw(); }
    void    redraw_visualizer(); // a new frame: repaint just that widget, if it is on this bar
    void    replay_intro() { m_born = mono_now(); redraw(); } // the widgets rise in again (after unlocking)
    static double mono_now();

  private:
    enum class Hit {
        None, Claude, Logo, Search, Wallpaper, Workspace, Title, Clock, Media, Notifications,
        Clipboard, Net, Bluetooth, Volume, Brightness, Battery, Cpu, Mem, Power, Tray, Task, Awake, Layout, Viz,
        Privacy, Weather, LockKeys, Custom, Control, MediaButton, Focus
    };
    struct Piece {
        Hit          hit = Hit::None;
        std::string  icon;
        theme::Color icon_color = theme::subtext;
        std::string  label;
        theme::Color label_color = theme::text;
        bool         bold      = false;
        bool         flexible  = false; // label may shrink to fit (media, title)
        int          label_w   = 0;     // measured, after shrinking
        int          icon_w    = 0;
        int          ws        = 0;     // workspace pieces
        bool         ws_active = false, ws_occupied = false;
        int              tray  = -1;      // tray pieces: which item
        std::string      window;          // taskbar pieces: which window (address)
        bool             active = false, dim = false; // taskbar: focused; minimised
        std::string      tip;             // shown when the pointer rests on it
        cairo_surface_t* image = nullptr; // its icon, if it has one (the tray owns it)
        int          face = 0;            // drawn another way: 1 = the material clock, the media card, a filled pill
        int          sub  = 0;            // media buttons: 0 previous, 1 play / pause, 2 next
        double       level = -1;          // a pill filling up (the battery): 0..1
        theme::Color fill  = theme::surface1;
        std::vector<std::string> parts;   // the material clock: hour, minutes, am/pm, day, weekday, month
        std::string  widget;              // which widget it belongs to (its name in bar_left / bar_center / bar_right)
        double       x = 0, w = 0;
    };

    std::vector<Piece> build(const std::string& names);
    std::string        tip_for(const Piece& p) const; // what the pointer resting on it shows
    void               measure(Piece& p);
    void               set_label_width(Piece& p, int lw);
    void               paint(cairo_t* cr, const Piece& p, double cy);
    void               draw(cairo_t* cr, int w, int h);
    // bar_position = left / right: the side bar. Pieces' x and w are then down the bar.
    bool               m_vertical = false;
    bool               m_paint_hover = false; // (the side bar paints a piece as if across: whether it is under the pointer)
    void               measure_v(Piece& p, double W);
    void               paint_v(cairo_t* cr, const Piece& p, double W);
    void               draw_vertical(cairo_t* cr, int w, int h);
    std::string        short_value(const Piece& p) const; // the value written under its icon on the side bar, if short enough
    void               click(uint32_t button, double x);
    void               open_panel(const char* panel, const Piece& p, const std::vector<std::string>& more = {});
    void               scroll(int dir, double x);
    const Piece*       at(double x) const;

    Client&                       m_client;
    Output*                       m_output;
    BarState&                     m_state;
    std::unique_ptr<LayerSurface> m_surface;
    std::vector<Piece>            m_pieces; // laid out, for hit testing
    double                        m_hover_x = -1;
    // bar_autohide: while tucked the surface is a one-pixel strip along the screen edge; the
    // pointer touching it brings the bar out (over windows; it reserves no space)
    bool                          m_autohide = false, m_tucked = false, m_inside = false;
    void                          peek();
    bool                          m_full = true;      // something besides the visualizer changed
    bool                          m_viz_only = false; // this frame repaints only the visualizer
    const Piece*                  viz_piece() const;
    // bar_workspaces = pills: the highlight under the current workspace slides to the next one,
    // its leading edge a little ahead of the trailing one. Edges in bar px, now and where to.
    double                        m_hl_l = -1, m_hl_r = -1, m_hl_from_l = 0, m_hl_from_r = 0, m_hl_to_l = -1, m_hl_to_r = -1;
    double                        m_hl_start = 0;
    void                          pill_highlight(cairo_t* cr, double cy, const Piece* active, int style); // 1 pills, 0 numbers, 2 pacman
    bool                          m_pac_left = false; // Pac-Man faces the way he last went
    // bar_media = card: the album art, scaled for this screen
    std::string                   m_art_path;
    cairo_surface_t*              m_art = nullptr;
    bool                          m_art_waiting = false;
    void                          load_art();
    // Rearranging with the pointer: press on a widget and drag it along the bar; a line shows where
    // it will go (any of the three sides), letting go puts it there (bar_left / _center / _right)
    bool                          m_press = false, m_drag = false;
    double                        m_press_x = 0, m_drag_x = 0;
    std::string                   m_drag_widget;
    std::string                   m_drop_side;  // where the last frame said it would go
    int                           m_drop_index = -1;
    std::string                   m_drop_before, m_drop_after; // the shown widgets it lands between (some may be hidden just now)
    void                          drop();
    double                        m_born = 0; // when this bar was made: its widgets rise in one after another (Serpantinum's start)
};
