#pragma once
#include <systemd/sd-bus.h>

#include <functional>
#include <vector>

#include "client.hpp"

// Leaving the computer alone, and putting it to sleep.
//
//  - Idle: the compositor tells us when nobody has touched the keyboard or pointer for a
//    while (ext-idle-notify-v1). Nothing is timed here and nothing is polled; a video
//    player or anything else that asks the compositor to stay awake is respected for free.
//  - Sleep: logind announces that the machine is about to suspend, and waits for us. We
//    hold a "delay" inhibitor, lock, let go once the compositor confirms the lock is up,
//    and only then does the lid-close or `systemctl suspend` go ahead.
//  - `loginctl lock-session` locks too.
//
// What "lock" and "screens off" mean is the caller's business (see eclipsed/main.cpp).
class Session {
  public:
    Session(Client& client, sd_bus* system_bus);
    ~Session();
    Session(const Session&)            = delete;
    Session& operator=(const Session&) = delete;

    // Minutes of idleness before each step; 0 or less: never.
    void configure(double lock_after, double screens_off_after, double suspend_after, bool lock_before_sleep);

    void set_awake(bool on) { m_awake = on; } // "stay awake": idle steps are skipped while on
    bool awake() const { return m_awake; }

    std::function<bool()>     lock;        // lock now; false if it won't (so there is nothing to wait for)
    std::function<bool()>     idle_lock;   // the same, when idle (a short grace period); falls back to lock
    std::function<bool()>     is_locked;   // has the compositor locked the session?
    std::function<void(bool)> screens;     // true: on, false: off
    std::function<void()>     suspend;

    int  timer_fd() const { return m_timer; } // readable while we wait for the lock before sleeping
    void on_timer();

    // internal (listeners)
    enum Step { Lock, ScreensOff, Suspend };
    struct Watch {
        Session*                  owner = nullptr;
        Step                      step  = Lock;
        ext_idle_notification_v1* obj   = nullptr;
    };
    void idled(Step s);
    void resumed(Step s);
    void sleeping(bool about_to);
    void lock_requested();

  private:
    void clear_watches();
    void hold_sleep();    // take the inhibitor
    void release_sleep(); // let the machine sleep

    Client&            m_client;
    sd_bus*            m_bus;
    std::vector<Watch*> m_watches;
    sd_bus_slot*       m_sleep_slot = nullptr;
    sd_bus_slot*       m_lock_slot  = nullptr;
    int                m_inhibit    = -1; // logind's file descriptor: closing it lets sleep proceed
    int                m_timer      = -1;
    int                m_waited     = 0;
    bool               m_lock_before_sleep = true;
    bool               m_awake      = false;
    bool               m_screens_off = false;
};
