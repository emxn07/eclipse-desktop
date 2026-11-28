#pragma once
#include <functional>
#include <string>

// The timer, stopwatch and pomodoro, kept by eclipsed so they run whatever is open. The desk
// timer card shows it and is played with directly; `eclipse-msg timer ...` drives it from
// keybinds and the side drawer. While nothing runs it has no timer of its own armed.
class Timer {
  public:
    enum class Mode { Timer, Stopwatch, Pomodoro };
    Timer();
    ~Timer();
    int  fd() const { return m_fd; } // poll it; then on_tick()
    void on_tick();

    Mode mode() const { return m_mode; }
    bool running() const { return m_running; }
    bool active() const { return m_running || m_before > 0; } // running, or paused part-way
    void set_mode(Mode m);       // stops and resets
    void start();
    void pause();
    void toggle() { m_running ? pause() : start(); }
    void reset();
    void add_minutes(int n);     // the timer's length (not while it runs)
    void start_timer(int minutes); // set the length and go

    int  shown_seconds() const;  // what the card shows: left (timer, pomodoro) or gone by (stopwatch)
    int  minutes() const { return m_minutes; }
    bool on_break() const { return m_break; } // pomodoro
    int  rounds() const { return m_rounds; }  // pomodoro: focus periods finished
    std::string status() const;  // for `eclipse-msg timer`

    std::function<void()> on_change;                                 // redraw what shows it
    std::function<void(const std::string&, const std::string&)> on_alarm; // summary, body: tell the person

  private:
    double elapsed() const;
    int    length() const; // seconds the current period lasts
    void   arm();
    Mode   m_mode    = Mode::Timer;
    bool   m_running = false;
    double m_started = 0, m_before = 0; // monotonic seconds; time run before the last start
    int    m_minutes = 5;               // the timer's length
    bool   m_break   = false;
    int    m_rounds  = 0;
    int    m_fd      = -1;
};
