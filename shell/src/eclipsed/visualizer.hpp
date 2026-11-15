#pragma once
#include <sys/types.h>

#include <cstdint>
#include <functional>
#include <vector>

// Bars that move with the music (eclipse.conf: visualizer), from cava.
//
// cava does the listening and the maths; we start it only while something is playing and
// stop it the moment nothing is, so it costs nothing the rest of the time. It writes one
// byte per bar per frame (30 a second) to a pipe, which eclipsed's loop reads.
class Visualizer {
  public:
    static constexpr int BARS = 24;
    ~Visualizer() { stop(); }

    void want(bool on); // start or stop cava
    bool running() const { return m_fd >= 0; }
    int  fd() const { return m_fd; }
    void read_frames(); // call when fd() is readable; fires on_frame with the newest one
    const std::vector<uint8_t>& levels() const { return m_levels; } // 0..255 per bar

    std::function<void()> on_frame;

  private:
    void stop();
    int                  m_fd  = -1;
    pid_t                m_pid = -1;
    std::vector<uint8_t> m_levels = std::vector<uint8_t>(BARS, 0);
    std::vector<uint8_t> m_partial;
};
