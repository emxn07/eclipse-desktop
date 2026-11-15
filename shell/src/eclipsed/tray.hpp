#pragma once
#include <cairo.h>
#include <systemd/sd-bus.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "icontheme.hpp"

// The system tray: background apps' icons on the bar (Discord, Steam, a VPN, a sync tool...).
//
// Apps announce their icons to a "StatusNotifierWatcher" on the session bus. Nothing else
// on a Hyprland desktop provides one, so we are both the watcher they register with and
// the host that shows them. It is all signals: an app tells us when its icon, title or
// state changes, and the bus tells us when an app goes away.
class Tray {
  public:
    struct Item {
        std::string service; // the app's bus name
        std::string path;    // its item object
        std::string id;      // how it registered: what the watcher lists
        std::string title, icon_name, icon_dir, status, menu;
        bool        menu_only = false;    // the app wants its menu on left click too
        cairo_surface_t* icon = nullptr;  // owned by the tray; nullptr: draw a glyph
        bool        custom_pixels = false; // `icon` came from the app's own pixel data (ours to free)
        sd_bus_slot* signals = nullptr;
        bool visible() const { return status != "Passive"; }
    };

    Tray(sd_bus* user_bus, int icon_px);
    ~Tray();
    Tray(const Tray&)            = delete;
    Tray& operator=(const Tray&) = delete;

    bool running() const { return m_watcher; } // false: something else already is the watcher
    const std::vector<std::unique_ptr<Item>>& items() const { return m_items; }
    int  icon_px() const { return m_icons.px(); }

    // Clicks, at screen position (x, y) for apps that place their own window near it
    void activate(const Item& it, int x, int y);
    void secondary(const Item& it, int x, int y);
    void context_menu(const Item& it, int x, int y); // for apps without a D-Bus menu
    void scroll(const Item& it, int delta);

    std::function<void()> on_change; // an icon appeared, changed or went away

    // internal (bus callbacks)
    int  register_item(sd_bus_message* m);
    void name_lost(const std::string& name);
    void refresh(Item& it);
    void loaded(const std::string& id, sd_bus_message* reply);
    std::vector<std::string> ids() const;

  private:
    Item* find(const std::string& id);
    void  set_icon(Item& it, sd_bus_message* props);
    void  drop_icon(Item& it);
    void  changed() { if (on_change) on_change(); }

    sd_bus*      m_bus;
    sd_bus_slot* m_object = nullptr;
    sd_bus_slot* m_names  = nullptr;
    bool         m_watcher = false;
    Icons        m_icons;
    std::vector<std::unique_ptr<Item>> m_items;
};
