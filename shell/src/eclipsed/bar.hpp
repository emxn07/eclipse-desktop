#pragma once
#include <memory>
#include <string>
#include <vector>

#include "hypr.hpp"
#include "notify.hpp"
#include "status.hpp"
#include "surface.hpp"
#include "sysinfo.hpp"
#include "theme.hpp"

// Values every bar shows; updated by the main loop, read by each Bar when drawing.
struct BarState {
    Hypr*     hypr   = nullptr;
    Notifier* notes  = nullptr;
    Status*   status = nullptr;
    SysInfo*  sys    = nullptr;

    std::string         clock;
    int                 cpu = 0;
    double              mem_used = 0, mem_total = 0;
    SysInfo::Net        net;
    SysInfo::Volume     vol;
    SysInfo::Brightness bright;
    SysInfo::Battery    bat;
    Status::Media       media;
    Status::Bluetooth   bt;
};

// The bar. Which widgets it shows, and where, comes from bar_left / bar_center /
// bar_right in eclipse.conf; see dots/eclipse/eclipse.conf for the list.
class Bar {
  public:
    static constexpr int HEIGHT = 34;

    Bar(Client& c, Output* o, BarState& st);
    Output* output() const { return m_output; }
    void    redraw() { m_surface->request_redraw(); }

  private:
    enum class Hit {
        None, Claude, Logo, Search, Wallpaper, Workspace, Title, Clock, Media, Notifications,
        Clipboard, Net, Bluetooth, Volume, Brightness, Battery, Cpu, Mem, Power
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
        double       x = 0, w = 0;
    };

    std::vector<Piece> build(const std::string& names);
    void               measure(Piece& p);
    void               set_label_width(Piece& p, int lw);
    void               paint(cairo_t* cr, const Piece& p, double cy);
    void               draw(cairo_t* cr, int w, int h);
    void               click(uint32_t button, double x);
    void               open_panel(const char* panel, const Piece& p);
    void               scroll(int dir, double x);
    const Piece*       at(double x) const;

    Client&                       m_client;
    Output*                       m_output;
    BarState&                     m_state;
    std::unique_ptr<LayerSurface> m_surface;
    std::vector<Piece>            m_pieces; // laid out, for hit testing
    double                        m_hover_x = -1;
};
