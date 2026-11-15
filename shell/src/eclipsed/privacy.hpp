#pragma once
#include <string>
#include <vector>

// Cameras an app opens itself (most browsers and video-call apps), which PipeWire doesn't see.
//
// No polling: inotify reports each open and close of a /dev/video* node, and only then do we
// look through /proc for which programs hold one (a few milliseconds, only when a camera is
// opened or closed). PipeWire's own processes are left out: cameras they run are reported
// by Audio::privacy().
class CameraWatch {
  public:
    CameraWatch();
    ~CameraWatch();
    int  fd() const { return m_fd; }
    bool on_event();                                      // true if the list below changed
    const std::vector<std::string>& apps() const { return m_apps; } // programs using a camera ("firefox")

  private:
    void watch_devices();
    bool rescan();
    int                      m_fd = -1;
    std::vector<int>         m_watches;
    std::vector<std::string> m_apps;
};
