#pragma once
#include <map>
#include <string>

// Your own bar widgets (eclipse.conf):
//   custom.vpn.exec     = ip link show wg0 >/dev/null 2>&1 && echo VPN
//   custom.vpn.interval = 30            seconds; 0 (default): only at start and on `eclipse-msg custom vpn`
//   custom.vpn.icon     = 󰖂             a glyph before the text (optional)
//   custom.vpn.click    = ...           left click runs this, then the widget is updated
//   custom.vpn.right_click = ...
// and `custom.vpn` in bar_left / bar_center / bar_right. The command's first line is the
// text (none: the widget hides), the second the tooltip. It runs in the background through
// sh; its output comes back by `eclipse-msg custom-done NAME`, so nothing here waits. One
// timer, armed only for the next widget due.
class Custom {
  public:
    struct Shown {
        std::string text, tip;
        bool operator==(const Shown&) const = default;
    };
    Custom();
    ~Custom();
    void  configure();                          // after eclipse.conf is read: run them all now
    int   fd() const { return m_timer; }
    void  on_timer();                           // run the ones due
    bool  on_done(const std::string& name);     // read its output; true if what the bar shows changed
    void  run(const std::string& name);         // now (eclipse-msg custom NAME, or after a click)
    void  click(const std::string& name, bool right);
    const Shown* shown(const std::string& name) const;

  private:
    struct State {
        Shown shown;
        long  due = 0;     // ms, monotonic; 0: not scheduled
        long  started = 0; // ms; a run in progress (one at a time; given up on after a minute)
    };
    void        arm();
    std::string out_path(const std::string& name) const;
    std::map<std::string, State> m_state;
    int                          m_timer = -1;
};
