#pragma once
#include <systemd/sd-bus.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Readings that live on D-Bus: what's playing (MPRIS), Bluetooth (BlueZ), power profiles
// and the name of the active network (NetworkManager; Wi-Fi itself is in wifi.hpp). Short synchronous calls with a small
// timeout, so a stuck player can't freeze the bar for long.
//
// Nothing here is polled. After watch(), the services tell us when something changed
// (a track, a headset connecting, a different network) and process() reports which
// reading is worth fetching again.
class Status {
  public:
    Status();
    ~Status();

    struct Media {
        bool        ok = false;      // a player exists
        bool        playing = false;
        std::string title, artist;
        std::string player;          // bus name, e.g. org.mpris.MediaPlayer2.spotify
        std::string name;            // what the player calls itself: "Spotify", "Mozilla Firefox"
        std::string art;             // album art: a file:// or https:// address, or ""
        std::string track;           // mpris:trackid (seeking needs it)
        int64_t     length = 0;      // µs; 0: not given
        bool        can_seek = false;
        bool operator==(const Media&) const = default;
    };
    Media              media();   // the one to show on the bar: a playing one if any
    std::vector<Media> players(); // every player, playing ones first
    void  media_command(const std::string& player, const char* method); // PlayPause, Next, Previous
    // Where in the track a player is, µs (players don't announce it: ask while it's on show), -1 if it won't say
    int64_t media_position(const std::string& player);
    void    media_seek(const std::string& player, const std::string& track, int64_t us); // SetPosition

    struct Bluetooth {
        bool ok = false;             // an adapter exists
        bool powered = false;
        int  connected = 0;
        bool operator==(const Bluetooth&) const = default;
    };
    Bluetooth bluetooth();
    void      bluetooth_toggle();
    void      bluetooth_set_power(bool on);

    struct BluetoothDevice {
        std::string path;            // BlueZ object, e.g. /org/bluez/hci0/dev_AA_BB_...
        std::string name, address;
        std::string icon;            // BlueZ's idea of what it is: audio-headset, input-mouse, phone...
        bool        paired = false, connected = false;
        bool        named  = false;  // it broadcast a name (most nameless ones are other people's phones and TVs)
        int         rssi   = -999;   // signal strength while searching, dBm; -999: not heard
        int         battery = -1;    // percent, while connected and the device reports one (org.bluez.Battery1)
    };
    // Every device BlueZ remembers; `summary` gets the same answer bluetooth() would give.
    std::vector<BluetoothDevice> bluetooth_devices(Bluetooth* summary = nullptr);
    // Never waits. With `done`: called from process() when the device has answered.
    void bluetooth_connect(const std::string& device, bool connect, std::function<void(bool ok)> done = nullptr);
    // Look for devices that aren't paired yet. BlueZ stops by itself when this process exits.
    void bluetooth_search(bool on);
    // Pair, trust (so it reconnects by itself later) and connect. Never waits; `done` gets
    // "" on success or what went wrong. Only devices that pair without a code work this way.
    void bluetooth_pair(const std::string& device, std::function<void(const std::string& error)> done);

    struct PowerProfiles {
        bool                     ok = false; // power-profiles-daemon is running
        std::string              active;     // power-saver, balanced, performance
        std::vector<std::string> available;
    };
    PowerProfiles power_profiles();
    void          set_power_profile(const std::string& profile);

    // From UPower, which already watches the battery for the whole system and announces
    // changes. Reading the kernel's battery files ourselves stalls for ~17 ms whenever
    // their one-second cache has expired (the embedded controller is slow to answer).
    struct Battery {
        bool ok       = false; // UPower is running and there is a battery
        int  percent  = 0;
        bool charging = false;
        bool plugged  = false; // on mains: charging, full, or held at a charge limit
        long seconds  = 0;     // until empty, or until full when charging; 0: unknown
        double watts  = 0;
    };
    Battery battery();

    // Every battery UPower knows: this computer's (with its health) and those of mice,
    // keyboards, headsets and other devices (Bluetooth ones while connected). Asked for by
    // the battery panel only; nothing on the bar waits on it.
    struct PowerDevice {
        std::string name;             // model ("5B10W51855"), or what UPower calls the kind of device
        int         type    = 0;      // UPower's Device.Type: 2 battery, 5 mouse, 6 keyboard, 8 phone, 12 gaming input, 17 headset, 19 headphones...
        bool        laptop  = false;  // powers this computer
        int         percent = -1;     // -1: it gives only a rough level, or nothing
        double      health  = 0;      // % of its design capacity it still holds (0: not reported)
        double      full_wh = 0, design_wh = 0;
        int         cycles  = -1;     // charge cycles; -1: not reported
    };
    std::vector<PowerDevice> power_devices(); // this computer's batteries first

    std::string network_name();      // "" when not connected

    enum Changed : unsigned { MediaChanged = 1, BluetoothChanged = 2, NetworkChanged = 4, BatteryChanged = 8 };
    void     watch();                // subscribe to change signals (the bar; panels are too short-lived to need it)
    int      user_fd() const;        // put both in poll() ...
    int      system_fd() const;
    short    user_events() const;
    short    system_events() const;
    unsigned process();              // ... and call this when either is ready: a set of Changed bits
    void     mark(unsigned what) { m_changed |= what; }
    sd_bus*  system_bus() const { return m_system; } // for others with business on it (eclipsed/session)
    sd_bus*  user_bus() const { return m_user; }     // likewise (the tray, app menus)

  private:
    sd_bus*     m_user   = nullptr;
    sd_bus*     m_system = nullptr;
    void        scan_bluez(Bluetooth& b, std::vector<BluetoothDevice>* devices);

    std::string m_adapter;           // e.g. /org/bluez/hci0
    long        m_profiles = -1;     // which power-profiles service answered
    unsigned    m_changed = 0;
};
