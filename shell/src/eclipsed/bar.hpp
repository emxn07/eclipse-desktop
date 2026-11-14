#pragma once
#include <memory>
#include <string>
#include <vector>

#include "hypr.hpp"
#include "surface.hpp"
#include "sysinfo.hpp"
#include "theme.hpp"

// Values every bar shows; updated by the main loop, read by each Bar when drawing.
struct BarState {
    Hypr*       hypr = nullptr;
    std::string clock;
    int         cpu = 0;
    double      mem_used = 0, mem_total = 0;
    SysInfo::Net    net;
    SysInfo::Volume vol;
};

class Bar {
  public:
    static constexpr int HEIGHT = 34;

    Bar(Client& c, Output* o, BarState& st, SysInfo& sys);
    Output* output() const { return m_output; }
    void    redraw() { m_surface->request_redraw(); }

  private:
    enum class Hit { None, Claude, Workspace, Title, Clock, Cpu, Mem, Net, Volume, Power };
    struct Region {
        Hit    hit;
        double x0, x1;
        int    ws = 0;
    };

    void draw(cairo_t* cr, int w, int h);
    void click(uint32_t button, double x);
    void scroll(int dir, double x);
    const Region* at(double x) const;
    int  module(cairo_t* cr, double right_x, double cy, Hit hit, const std::string& icon,
                const std::string& label, const theme::Color& icon_color);

    Client&                       m_client;
    Output*                       m_output;
    BarState&                     m_state;
    SysInfo&                      m_sys;
    std::unique_ptr<LayerSurface> m_surface;
    std::vector<Region>           m_regions;
    double                        m_hover_x = -1;
};
