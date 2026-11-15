#pragma once
#include <systemd/sd-bus.h>

#include <functional>
#include <string>
#include <vector>

// Wi-Fi, by talking to NetworkManager directly over D-Bus.
//
// Listing networks is a handful of calls that take well under a millisecond each, where
// `nmcli` had to be started three times. Connecting never puts a password on a command
// line (where any program can read it from /proc): it goes to NetworkManager in the
// message, as it does from NetworkManager's own tools.
class Wifi {
  public:
    explicit Wifi(sd_bus* system_bus);
    ~Wifi();
    Wifi(const Wifi&)            = delete;
    Wifi& operator=(const Wifi&) = delete;

    bool available() const { return !m_device.empty(); } // NetworkManager is running and there is a Wi-Fi card
    bool enabled();
    void set_enabled(bool on);

    struct Net {
        std::string ssid;
        std::string ap;          // the strongest access point broadcasting it (an object path)
        int         signal = 0;  // 0-100
        bool        secured    = false;
        bool        enterprise = false; // 802.1X: needs a username, certificates...
        bool        sae_only   = false; // WPA3 without WPA2 fallback
        bool        saved      = false; // a profile for it exists
        bool        in_use     = false;
    };
    std::vector<Net> networks(); // connected one first, then by signal
    void             rescan();   // results trickle into networks() over the next few seconds

    // Start connecting; `done` is called once it has worked or failed (the caller must keep
    // processing the bus). `password` only matters for a secured network with no profile.
    // One attempt at a time: starting another forgets the first.
    void connect(const Net& net, const std::string& password, std::function<void(bool ok, const std::string& ssid)> done);

    // Start connecting and don't wait to hear how it went. False if it couldn't even start.
    bool connect_blind(const Net& net, const std::string& password);

    // internal (signal handler)
    void state_changed(uint32_t state);

  private:
    bool start(const Net& net, const std::string& password, std::string& active, std::string& created);
    void forget_attempt();

    sd_bus*      m_bus;
    std::string  m_device;  // the Wi-Fi card's object path
    sd_bus_slot* m_slot = nullptr;
    std::string  m_ssid, m_created; // the attempt in progress; m_created: the profile we made for it
    std::function<void(bool, const std::string&)> m_done;
};
