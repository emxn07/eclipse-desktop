#pragma once
#include <systemd/sd-bus.h>

#include <string>

// Readings that live on D-Bus: what's playing (MPRIS), Bluetooth (BlueZ) and the
// name of the active network (NetworkManager). Short synchronous calls with a small
// timeout, so a stuck player can't freeze the bar for long.
class Status {
  public:
    Status();
    ~Status();

    struct Media {
        bool        ok = false;      // a player exists
        bool        playing = false;
        std::string title, artist;
        std::string player;          // bus name, e.g. org.mpris.MediaPlayer2.spotify
        bool operator==(const Media&) const = default;
    };
    Media media();
    void  media_command(const std::string& player, const char* method); // PlayPause, Next, Previous

    struct Bluetooth {
        bool ok = false;             // an adapter exists
        bool powered = false;
        int  connected = 0;
        bool operator==(const Bluetooth&) const = default;
    };
    Bluetooth bluetooth();
    void      bluetooth_toggle();

    std::string network_name();      // "" when not connected

  private:
    sd_bus*     m_user   = nullptr;
    sd_bus*     m_system = nullptr;
    std::string m_adapter;           // e.g. /org/bluez/hci0
};
