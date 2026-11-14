#pragma once
#include <systemd/sd-bus.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "surface.hpp"

// A small org.freedesktop.Notifications server. Popups stack in the top-right corner.
// Left click runs the notification's default action (if any) and dismisses it;
// right click dismisses without acting.
class Notifier {
  public:
    explicit Notifier(Client& c);
    ~Notifier();

    bool start();                  // false if another notification daemon is running
    int  fd() const;
    short events() const;
    void process();                // call when the bus fd is ready
    void tick();                   // expire old popups
    void collect() { m_dead.reset(); } // free a closed popup surface; call once per loop

    // sd-bus method handlers
    int on_notify(sd_bus_message* m);
    int on_close(sd_bus_message* m);

  private:
    struct Note {
        uint32_t    id = 0;
        std::string app, summary, body;
        bool        critical = false;
        bool        has_default_action = false;
        std::chrono::steady_clock::time_point expires{}; // zero: never
        int         height = 0;  // laid out height
    };

    void layout();
    void draw(cairo_t* cr, int w, int h);
    void click(uint32_t button, double y);
    void remove(uint32_t id, uint32_t reason);

    static constexpr int WIDTH = 380, GAP = 8, MAX_SHOWN = 4;

    Client&                       m_client;
    sd_bus*                       m_bus  = nullptr;
    sd_bus_slot*                  m_slot = nullptr;
    std::vector<Note>             m_notes;
    uint32_t                      m_next_id = 1;
    std::unique_ptr<LayerSurface> m_surface;
    std::unique_ptr<LayerSurface> m_dead;
};
