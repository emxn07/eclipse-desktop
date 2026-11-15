#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Volume, mute and output devices, straight from PipeWire.
//
// One connection, no helper programs and no polling: PipeWire tells us when anything
// changes (a key press, another mixer, headphones plugged in) and `on_change` fires.
// Changes we make ourselves are applied to our own copy first, so the bar and the
// popup can redraw in the same loop iteration instead of waiting for the round trip.
//
// Everything runs on the caller's thread: put fd() in your poll() set and call
// dispatch() when it is readable.
class Audio {
  public:
    struct State {
        bool ok      = false; // a default device exists
        int  percent = 0;     // 0-100, on the same (cubic) scale as wpctl and pavucontrol
        bool muted   = false;
        bool operator==(const State&) const = default;
    };
    struct Device {
        std::string name;        // PipeWire node name, e.g. alsa_output.pci-0000_00_1f.3.analog-stereo
        std::string description; // what a person would call it
        bool        is_default = false;
    };
    enum class Kind { Output, Input };

    Audio();
    ~Audio();
    Audio(const Audio&)            = delete;
    Audio& operator=(const Audio&) = delete;

    bool connect();                 // false when PipeWire isn't running; call again later to retry
    bool connected() const;
    int  fd() const;                // -1 before the first connect()
    void dispatch();                // call when fd() is readable
    bool wait_ready(int timeout_ms); // block until the first full picture has arrived (panels)

    State output() const { return state(Kind::Output); }
    State input() const { return state(Kind::Input); }
    State state(Kind k) const;

    void set_volume(Kind k, int percent);
    void change_volume(Kind k, int delta_percent);
    void set_mute(Kind k, bool muted);
    void toggle_mute(Kind k);

    std::vector<Device> devices(Kind k) const;
    void                set_default(Kind k, const std::string& node_name);

    // What each app is playing (PipeWire's playback streams), each with its own volume
    struct Stream {
        uint32_t    id = 0;
        std::string app;   // "Firefox", "Spotify"
        std::string title; // what it says it is playing, if anything ("YouTube - ...")
        std::string icon;  // an icon name, if the app gives one
        int         percent = 0;
        bool        muted   = false;
    };
    std::vector<Stream> streams() const;
    void                set_stream_volume(uint32_t id, int percent);
    void                set_stream_mute(uint32_t id, bool muted);

    // Who is recording right now, as PipeWire sees it: apps capturing a microphone (not the
    // speakers, as cava does), running cameras, screens being shared (xdg-desktop-portal), and the
    // apps receiving video. A camera an app opens directly, without PipeWire, isn't seen here.
    struct Privacy {
        std::vector<std::string> mic;         // apps using a microphone
        std::vector<std::string> camera;      // cameras running ("Integrated Camera")
        bool                     screen = false; // a screen is being shared
        std::vector<std::string> video_apps;  // apps receiving camera or screen video
        bool any() const { return !mic.empty() || !camera.empty() || screen; }
        bool operator==(const Privacy&) const = default;
    };
    Privacy privacy() const;

    std::function<void()> on_change; // anything above changed

    struct Impl;

  private:
    std::unique_ptr<Impl> m;
};
