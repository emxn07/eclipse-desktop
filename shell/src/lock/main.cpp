// eclipse-lock: the lock screen.
//
// Locking is done by the compositor, not by us. We ask for ext-session-lock-v1; from the
// moment Hyprland grants it, it shows nothing but our lock surfaces and sends input
// nowhere else, on every monitor, until we say "unlock". If this program crashes or is
// killed, the session STAYS locked: there is no window to close and nothing underneath to
// click through to. We say "unlock" in exactly one place, after PAM has accepted the password.
//
//   eclipse-lock            lock the screen
//   eclipse-lock --grace N  the same, but for N seconds any key or click unlocks without the
//                           password (eclipsed uses this for automatic locking when idle only)
//   eclipse-lock --check    ask for your password in the terminal and say whether the
//                           lock screen would accept it (nothing is locked)

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/timerfd.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>

#include "auth.hpp"
#include "calendar.hpp"
#include "client.hpp"
#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "image.hpp"
#include "status.hpp"
#include "surface.hpp"
#include "util.hpp"
#include "weather.hpp"

namespace {

constexpr size_t MAX_PW  = 256;
constexpr double FIELD_W = 340, FIELD_H = 54;

// What the password is typed into. One page, never swapped, wiped whenever it's done with.
struct Secret {
    char*  data = nullptr;
    size_t len  = 0;
    Secret() {
        data = static_cast<char*>(mmap(nullptr, MAX_PW, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (data == MAP_FAILED) data = nullptr;
        else mlock(data, MAX_PW);
    }
    ~Secret() {
        if (!data) return;
        explicit_bzero(data, MAX_PW);
        munmap(data, MAX_PW);
    }
    void clear() {
        if (data) explicit_bzero(data, MAX_PW);
        len = 0;
    }
    void add(const std::string& utf8) {
        if (!data || len + utf8.size() >= MAX_PW) return;
        memcpy(data + len, utf8.data(), utf8.size());
        len += utf8.size();
    }
    void backspace() { // one character, however many bytes it is
        while (len > 0 && (data[len - 1] & 0xC0) == 0x80) data[--len] = 0;
        if (len > 0) data[--len] = 0;
    }
    int chars() const {
        int n = 0;
        for (size_t i = 0; i < len; i++) n += (data[i] & 0xC0) != 0x80;
        return n;
    }
};

std::string now(const char* format) {
    char   buf[96];
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    return strftime(buf, sizeof buf, format, &lt) ? buf : "";
}

void arm_minute(int fd) {
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    itimerspec ts{};
    ts.it_value.tv_sec = t.tv_sec - t.tv_sec % 60 + 60;
    timerfd_settime(fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &ts, nullptr);
}

// A soft, dark version of the wallpaper: decoded small, blurred while it is small (a few
// thousand pixels instead of millions), and stretched back up when painted.
cairo_surface_t* backdrop(int screen_w, int screen_h, const std::string& output) {
    const auto wp = config().wallpaper_for(output);
    if (wp.empty() || wp == "none") return nullptr;
    const int        sw = std::max(64, screen_w / 10), sh = std::max(40, screen_h / 10);
    cairo_surface_t* img = image::load(expand_home(wp), sw, sh);
    if (!img) return nullptr;
    cairo_surface_t* small = cairo_image_surface_create(CAIRO_FORMAT_RGB24, sw, sh);
    cairo_t*         cr    = cairo_create(small);
    image::paint_cover(cr, img, sw, sh);
    cairo_destroy(cr);
    cairo_surface_destroy(img);
    cairo_surface_flush(small);

    // three box blurs come out very close to a Gaussian
    auto*       px     = reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(small));
    const int   stride = cairo_image_surface_get_stride(small) / 4;
    const int   r      = 3;
    std::vector<uint32_t> line((size_t)std::max(sw, sh));
    auto blur = [&](int count, int step, uint32_t* p) {
        for (int i = 0; i < count; i++) {
            unsigned sr = 0, sg = 0, sb = 0, n = 0;
            for (int k = std::max(0, i - r); k <= std::min(count - 1, i + r); k++) {
                const uint32_t v = p[(size_t)k * step];
                sr += (v >> 16) & 0xff, sg += (v >> 8) & 0xff, sb += v & 0xff, n++;
            }
            line[(size_t)i] = 0xff000000u | (sr / n) << 16 | (sg / n) << 8 | (sb / n);
        }
        for (int i = 0; i < count; i++) p[(size_t)i * step] = line[(size_t)i];
    };
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < sh; y++) blur(sw, 1, px + (size_t)y * stride);
        for (int x = 0; x < sw; x++) blur(sh, stride, px + x);
    }
    cairo_surface_mark_dirty(small);
    return small;
}

int check_in_terminal() {
    const std::string user = Auth::user_name();
    printf("This checks your password exactly the way the lock screen will (PAM service \"%s\").\n"
           "Nothing gets locked. A wrong password counts as a failed login attempt.\n\nPassword for %s: ",
           Auth::service(), user.c_str());
    fflush(stdout);
    termios old{}, quiet{};
    const bool tty = tcgetattr(STDIN_FILENO, &old) == 0;
    if (tty) {
        quiet = old;
        quiet.c_lflag &= ~(tcflag_t)ECHO;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet);
    }
    Secret s;
    if (s.data && fgets(s.data, MAX_PW, stdin)) {
        s.len = strcspn(s.data, "\r\n");
        s.data[s.len] = 0;
    }
    if (tty) tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
    printf("\n");
    std::string  msg;
    Auth::Result r = Auth::check_now(s.data ? s.data : "", s.len, msg);
    s.clear();
    if (r == Auth::Result::Ok) {
        printf("OK: the lock screen will accept this password.\n");
#ifndef ECLIPSE_LOCK_TEST_PAM_DIR
        if (!lock_verified()) printf("Automatic locking (when idle, before sleep) is now switched on.\n");
        mark_lock_verified();
#endif
        return 0;
    }
    printf("%s%s%s\n", r == Auth::Result::Denied ? "Not accepted." : "PAM reported a problem.", msg.empty() ? "" : " ", msg.c_str());
    return 1;
}


// Seconds since boot, counting time asleep: a grace period never survives a suspend
double boot_seconds() {
    timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

} // namespace

int main(int argc, char** argv) {
    double grace = 0; // seconds after locking in which any key or click unlocks
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--check")) return check_in_terminal();
        if (!strcmp(argv[i], "--grace") && i + 1 < argc) { grace = std::clamp(atof(argv[++i]), 0.0, 60.0); continue; }
        if (!strcmp(argv[i], "--version")) { printf("eclipse-lock %s\n", ECLIPSE_VERSION); return 0; }
        printf("eclipse-lock: lock the screen until your password is entered\n\n"
               "  eclipse-lock            lock now\n"
               "  eclipse-lock --grace N  lock now; for N seconds a key or click unlocks without the password\n"
               "  eclipse-lock --check    test your password in the terminal, without locking\n\n"
               "The compositor holds the lock (ext-session-lock-v1) and PAM checks the password\n"
               "(service \"%s\"). If this program ever dies, the session stays locked.\n",
               Auth::service());
        return strcmp(argv[i], "--help") && strcmp(argv[i], "-h") ? 1 : 0;
    }

    prctl(PR_SET_DUMPABLE, 0); // no core dumps and no debugger attaching: the password passes through here
    // Nothing typed at a terminal should be able to stop the lock screen.
    for (int s : {SIGINT, SIGHUP, SIGQUIT, SIGTSTP, SIGUSR1, SIGUSR2, SIGPIPE}) signal(s, SIG_IGN);

    util::ensure_path();
    config().load();

    Client client;
    if (!client.connect(false)) return 1;
    if (!client.lock_manager) {
        fprintf(stderr, "eclipse-lock: this compositor doesn't offer ext-session-lock-v1, so the session can't be\n"
                        "locked securely. Not drawing a pretend lock screen over it.\n");
        return 1;
    }

    // One lock screen per session. The compositor would refuse a second one anyway, but with
    // Hyprland's misc:allow_session_lock_restore on (which lets a new lock screen replace a
    // crashed one) it does not refuse cleanly, so we never ask: whoever holds this file's lock
    // is the lock screen. The kernel drops it the instant that process dies, however it dies.
    const std::string guard = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-lock-" + util::env_or("WAYLAND_DISPLAY", "wayland-0") + ".lock";
    const int guard_fd = open(guard.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (guard_fd >= 0 && flock(guard_fd, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr, "eclipse-lock: the session is already locked\n");
        return 2;
    }

    // ---------------------------------------------------------------- the lock itself
    struct Lock {
        ext_session_lock_v1* obj      = nullptr;
        bool                 locked   = false;
        bool                 finished = false;
    } lock;
    static const ext_session_lock_v1_listener lock_listener = {
        [](void* d, ext_session_lock_v1*) { static_cast<Lock*>(d)->locked = true; },
        [](void* d, ext_session_lock_v1*) { static_cast<Lock*>(d)->finished = true; },
    };
    lock.obj = ext_session_lock_manager_v1_lock(client.lock_manager);
    ext_session_lock_v1_add_listener(lock.obj, &lock_listener, &lock);

    // ---------------------------------------------------------------- state
    Secret      secret;
    Auth        auth;
    std::string message;        // under the password box
    bool        failed = false; // colour the box red until the next key
    // the time: one line, or (desk_clock_style = stacked, as on the desktop) the hours over the minutes
    auto lock_time = [] {
        const bool twelve = config().clock_format.find("%I") != std::string::npos;
        if (config().desk_clock_style == "stacked") return now(twelve ? "%I" : "%H") + "\n" + now("%M");
        return now(twelve ? "%I:%M" : "%H:%M");
    };
    std::string time_text = lock_time();
    // your picture (~/.face, as display managers use), round above your name; your initial if there is none
    cairo_surface_t* face = nullptr;
    if (const std::string f = util::home() + "/.face"; access(f.c_str(), R_OK) == 0) face = image::load(f, 192, 192);
    std::string date_text = now("%A, %d %B");
    const std::string user = Auth::user_name();
    const std::string font = config().desk_clock_font;
    bool              reveal = false;      // show the password as typed (Tab or the eye); hidden again after each try
    std::string       armed;               // a session button clicked once: "poweroff" or "reboot"
    double            armed_at  = 0;
    double            locked_at = 0;       // when the compositor granted the lock (boot clock)
    const bool        extras = config().lock_info != "off";
    // What's playing (MPRIS, by signal) and the weather eclipsed last fetched, under the clock
    Status            status;
    if (extras) status.watch();
    std::string info_text;
    auto        read_info = [&] {
        std::string t;
        if (!extras) { info_text.clear(); return; }
        if (auto m = status.media(); m.ok && !m.title.empty())
            t = std::string(m.playing ? "\U000F075A  " : "\U000F03E4  ") + m.title + (m.artist.empty() ? "" : "  ·  " + m.artist);
        if (auto w = weather::read(); w.ok && time(nullptr) - w.fetched < 3 * 3600)
            t += (t.empty() ? "" : "        ") + std::string(weather::icon(w.code, w.day)) + "  " + std::to_string(w.temp) + "°  " + weather::describe(w.code);
        info_text = t;
    };
    read_info();

    // ---- lock_dashboard = on: Serpantinum's lock dashboard (lock/Lock.qml, AGPL-3.0-or-later,
    // Copyright (C) 2026 Illia Miroshnichenko). Typing opens it: a 440 wide middle (you, the time,
    // the password box) grows out, then two 390 wide wings: the weather and the system on the
    // left, what's playing and what's coming up on the right. Escape, or 30 s without a key,
    // closes it. (Serpantinum's right wing has the notifications; those are eclipsed's, and the
    // lock screen asks nothing of other programs.)
    const bool dash_on   = config().lock_dashboard == "on";
    bool       dash_open = false;
    double     dash_at = -10, last_key = 0; // when it opened or closed; the last key (boot clock)
    struct Facts {
        int memory = -1, disk = -1, battery = -1; // %
        bool charging = false;
        std::string uptime;
        Status::Media media;
        cairo_surface_t* art = nullptr;
        std::string art_file;
        std::vector<calendar::Event> coming;
        weather::Report weather;
    } facts;
    auto read_facts = [&] { // each minute, and when the music changes
        if (!dash_on) return;
        if (auto mi = util::read_file("/proc/meminfo")) {
            long total = 0, avail = 0;
            if (const char* a = strstr(mi->c_str(), "MemTotal:")) total = atol(a + 9);
            if (const char* a = strstr(mi->c_str(), "MemAvailable:")) avail = atol(a + 13);
            if (total > 0) facts.memory = (int)std::lround(100.0 * (total - avail) / total);
        }
        if (struct statvfs v{}; statvfs(util::home().c_str(), &v) == 0 && v.f_blocks > 0)
            facts.disk = (int)std::lround(100.0 * (v.f_blocks - v.f_bavail) / v.f_blocks);
        facts.battery = -1;
        for (const char* b : {"/sys/class/power_supply/BAT0", "/sys/class/power_supply/BAT1"})
            if (auto c = util::read_file(std::string(b) + "/capacity")) {
                facts.battery  = atoi(c->c_str());
                facts.charging = util::read_file(std::string(b) + "/status").value_or("").rfind("Charging", 0) == 0;
                break;
            }
        if (auto u = util::read_file("/proc/uptime")) {
            const long m = (long)atof(u->c_str()) / 60;
            facts.uptime = m >= 1440 ? std::to_string(m / 1440) + " d " + std::to_string(m / 60 % 24) + " h"
                         : m >= 60   ? std::to_string(m / 60) + " h " + std::to_string(m % 60) + " min"
                                     : std::to_string(m) + " min";
        }
        facts.media = extras ? status.media() : Status::Media{};
        const std::string art = facts.media.ok ? image::art_path(facts.media.art) : "";
        if (art != facts.art_file) { // only art already on disk: the lock screen fetches nothing
            if (facts.art) cairo_surface_destroy(facts.art);
            facts.art      = !art.empty() && access(art.c_str(), R_OK) == 0 ? image::load(art, 176, 176) : nullptr;
            facts.art_file = art;
        }
        const time_t t0 = time(nullptr);
        facts.coming    = calendar::between(t0, t0 + 2 * 86400);
        if (facts.coming.size() > 4) facts.coming.resize(4);
        facts.weather = weather::read();
    };
    read_facts();
    auto layout_name = [&]() -> std::string {
        if (!client.xkb_state_) return "";
        xkb_keymap* map = xkb_state_get_keymap(client.xkb_state_);
        const char* n   = xkb_keymap_layout_get_name(map, xkb_state_serialize_layout(client.xkb_state_, XKB_STATE_LAYOUT_EFFECTIVE));
        return n ? n : "";
    };

    struct Screen {
        std::unique_ptr<LayerSurface> surface;
        cairo_surface_t*              back = nullptr; // blurred wallpaper, small
        cairo_surface_t*              sharp = nullptr; // leaving: the wallpaper as the desktop shows it
        theme::Color                  ink  = theme::text;
        int                           w = 0, h = 0;   // last drawn size, for clicks
        bool                          full = true;    // next frame repaints everything
        double                        fx = 0, fy = 0; // where the password box was drawn
        double                        mbx[3] = {}, mby[3] = {}; // the dashboard's music buttons (0 previous, 1 play, 2 next)
        bool                          moving = false; // the dashboard is opening or closing
    };
    std::map<Output*, Screen> screens;

    auto redraw = [&](bool everything) {
        for (auto& [o, s] : screens) {
            s.full |= everything;
            s.surface->request_redraw();
        }
    };

    auto field_rect = [](int w, int h, double& x, double& y) {
        x = std::round((w - FIELD_W) / 2);
        y = std::round(h * 0.60);
    };

    // Where the clickable things are: the eye in the password box (wherever this frame put it),
    // and the session buttons
    auto eye_at = [](const Screen& s, double& x, double& y) { x = s.fx + FIELD_W - 34, y = s.fy + FIELD_H / 2; };
    auto button_at = [](int w, int h, int i, double& x, double& y) { // 0: shut down, 1: restart
        x = w - 48 - i * 60.0, y = h - 48;
    };

    std::function<void(cairo_t*, int, double, double)>              draw_field;     // the password box and the lines under it
    std::function<void(cairo_t*, int, int)>                          draw_buttons;   // shut down, restart
    std::function<void(Screen&, cairo_t*, int, int, double, double)> draw_dashboard; // lock_dashboard
    // Leaving (the password was right): over LEAVE seconds the lock screen dissolves into the
    // desktop's own wallpaper, opening out a little, and then the session unlocks. The unlock
    // happens at that time whether frames came or not (the main loop keeps the deadline).
    constexpr double LEAVE      = 0.55;
    double           leaving_at = -1;
    auto             leave_t    = [&] { return leaving_at < 0 ? 0.0 : std::clamp((boot_seconds() - leaving_at) / LEAVE, 0.0, 1.0); };
    auto draw_lock = [&](Screen& s, cairo_t* cr, int w, int h) {
        s.w = w, s.h = h;
        if (!s.back && w > 0 && h > 0) {
            s.back = backdrop(w, h, s.surface->output() ? s.surface->output()->name : "");
            if (s.back) s.ink = image::readable(image::accent(image::thumb(s.back)), {0.2, 0.1});
        }
        if (s.back) {
            image::paint_cover(cr, s.back, w, h);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
            draw::color(cr, theme::hex(0x11111b, 0.55));
        } else {
            draw::color(cr, theme::crust);
        }
        cairo_paint(cr);

        // the dashboard's reveal: the middle (0.18 s), then the wings (0.22 s), Serpantinum's out-back
        // curves; closing, the other way round and quicker
        const double since = boot_seconds() - dash_at;
        auto out_back = [](double x, double k) { x = std::clamp(x, 0.0, 1.0) - 1; return 1 + (k + 1) * x * x * x + k * x * x; };
        double mid = 0, wings = 0;
        if (dash_on) {
            if (dash_open) mid = out_back(since / 0.18, 1.2), wings = out_back((since - 0.18) / 0.22, 1.12);
            else if (since < 0.22) mid = 1 - std::clamp(since / 0.22, 0.0, 1.0), wings = 1 - std::clamp(since / 0.12, 0.0, 1.0);
        }
        s.moving = dash_on && since < 0.45;
        if (s.moving) s.surface->another_frame();

        // the plain lock screen, fading as the dashboard comes
        const double plain = std::clamp(1 - mid * 1.6, 0.0, 1.0);
        if (plain > 0.001) {
        if (plain < 0.999) cairo_push_group(cr);
        // time and date
        draw::TextOpts tf{font.c_str(), s.ink};
        const auto     nl      = time_text.find('\n');
        const bool     stacked = nl != std::string::npos;
        tf.px      = stacked ? std::clamp(h * 0.115, 64.0, 190.0) : std::clamp(h * 0.14, 72.0, 220.0);
        tf.spacing = -tf.px * 0.02;
        int          tw, th;
        const double ty = std::round(h * (stacked ? 0.11 : 0.26));
        if (stacked) { // the hours over the minutes, tight (digits have no descenders)
            int w0, h0, w1, h1;
            draw::measure(time_text.substr(0, nl), tf, w0, h0);
            draw::measure(time_text.substr(nl + 1), tf, w1, h1);
            const int line = (int)std::round(std::max(h0, h1) * 0.82);
            draw::text(cr, std::round((w - w0) / 2.0), ty, time_text.substr(0, nl), tf);
            draw::text(cr, std::round((w - w1) / 2.0), ty + line, time_text.substr(nl + 1), tf);
            tw = std::max(w0, w1), th = line + std::max(h0, h1);
        } else {
            draw::measure(time_text, tf, tw, th);
            draw::text(cr, std::round((w - tw) / 2.0), ty, time_text, tf);
        }
        draw::TextOpts df{font.c_str(), s.ink};
        df.px      = std::max(16.0, tf.px * 0.16);
        df.spacing = df.px * 0.06;
        df.color.a = 0.85;
        int dw, dh;
        draw::measure(date_text, df, dw, dh);
        draw::text(cr, std::round((w - dw) / 2.0), ty + th, date_text, df);
        const double date_bottom = ty + th + dh;

        // who, and the password box
        double fx, fy;
        field_rect(w, h, fx, fy);
        if (mid < 0.5) s.fx = fx, s.fy = fy;
        int uw, uh;
        draw::measure(user, {theme::font_bold, theme::subtext}, uw, uh);
        draw::text(cr, std::round((w - uw) / 2.0), fy - uh - 12, user, {theme::font_bold, theme::subtext});
        if (const double r = 40, cx = w / 2.0, cy = fy - uh - 12 - 12 - r; cy - r > date_bottom + 12) {
            // your picture in a circle above your name, ringed in the accent (left out on a screen too short for it)
            cairo_save(cr);
            cairo_new_path(cr); // nothing joined on from the text drawn before
            cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
            if (face) {
                cairo_clip(cr);
                cairo_translate(cr, cx - r, cy - r);
                image::paint_cover(cr, face, 2 * r, 2 * r);
            } else { // no ~/.face: the first letter of your name
                draw::color(cr, theme::fade(theme::lavender, 0.25));
                cairo_fill(cr);
                const std::string initial(1, (char)std::toupper((unsigned char)(user.empty() ? '?' : user[0])));
                draw::TextOpts io{theme::font_bold, theme::lavender};
                io.px = r;
                int iw, ih;
                draw::measure(initial, io, iw, ih);
                draw::text(cr, std::round(cx - iw / 2.0), std::round(cy - ih / 2.0), initial, io);
            }
            cairo_restore(cr);
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, r + 1.5, 0, 2 * M_PI);
            draw::color(cr, theme::fade(theme::lavender, 0.8));
            cairo_set_line_width(cr, 2);
            cairo_stroke(cr);
        }

        draw_field(cr, w, fx, fy);
        // what's playing and the weather, low down
        if (!info_text.empty()) {
            draw::TextOpts io{theme::font, s.ink, (int)std::min(w - 80.0, 900.0), 1};
            io.color.a = 0.8;
            int iw, ih;
            draw::measure(info_text, io, iw, ih);
            draw::text(cr, std::round((w - iw) / 2.0), h - 64 - ih, info_text, io);
        }
        if (plain < 0.999) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, plain);
        }
        } // (the plain lock screen)
        if (mid > 0.001) draw_dashboard(s, cr, w, h, mid, wings);
        draw_buttons(cr, w, h);
    };

    // the password box and what goes under it (a note; the keyboard layout), at fx, fy
    draw_field = [&](cairo_t* cr, int w, double fx, double fy) {
        const theme::Color edge = failed ? theme::red : auth.busy() ? theme::teal : theme::lavender;
        draw::fill_rounded(cr, fx, fy, FIELD_W, FIELD_H, FIELD_H / 2, theme::fade(theme::base, 0.9)); // a pill
        draw::rounded_rect(cr, fx + 1, fy + 1, FIELD_W - 2, FIELD_H - 2, FIELD_H / 2 - 1);
        draw::color(cr, edge);
        cairo_set_line_width(cr, 2);
        cairo_stroke(cr);
        const double cy = fy + FIELD_H / 2;
        draw::text_vcenter(cr, fx + 18, cy, icon::lock, {theme::font_big, edge});
        const int n = secret.chars();
        if (auth.busy()) {
            draw::text_vcenter(cr, fx + 50, cy, "Checking…", {theme::font, theme::subtext});
        } else if (n == 0) {
            draw::text_vcenter(cr, fx + 50, cy, "Password", {theme::font, theme::overlay0});
        } else if (reveal) { // asked for: the characters themselves, wiped from our copy straight after
            std::string shown(secret.data, secret.len);
            draw::text_vcenter(cr, fx + 50, cy, shown, {theme::font, theme::text, (int)FIELD_W - 100, 1});
            explicit_bzero(shown.data(), shown.size());
        } else { // dots only, and no more than fit
            const int shown = std::min(n, 20);
            for (int i = 0; i < shown; i++) {
                cairo_arc(cr, fx + 56 + i * 12.0, cy, 3.5, 0, 2 * M_PI);
                draw::color(cr, theme::text);
                cairo_fill(cr);
            }
        }

        const double ex = fx + FIELD_W - 34, ey = fy + FIELD_H / 2;
        draw::text_vcenter(cr, ex - 9, ey, reveal ? "\U000F0209" : "\U000F0208", {theme::font_big, reveal ? theme::lavender : theme::overlay0});

        // one line underneath: what went wrong, or a warning that Caps Lock is on
        std::string  note  = message;
        theme::Color color = failed ? theme::red : theme::subtext;
        if (note.empty() && client.xkb_state_ &&
            xkb_state_mod_name_is_active(client.xkb_state_, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED) > 0) {
            note  = "Caps Lock is on";
            color = theme::yellow;
        }
        if (!note.empty()) {
            int nw, nh;
            draw::TextOpts no{theme::font, color, (int)std::min(w - 80.0, 720.0), 2};
            draw::measure(note, no, nw, nh);
            draw::text(cr, std::round((w - nw) / 2.0), fy + FIELD_H + 14, note, no);
        }
        // and the keyboard layout the password is being typed in
        if (const std::string lay = layout_name(); !lay.empty()) {
            const std::string t = std::string(icon::keyboard) + "  " + lay;
            int lw, lh;
            draw::measure(t, {theme::font, theme::overlay0}, lw, lh);
            draw::text(cr, std::round((w - lw) / 2.0), fy + FIELD_H + 44, t, {theme::font, theme::overlay0});
        }
    };

    // shut down and restart, bottom right; a first click arms one, a second does it
    draw_buttons = [&](cairo_t* cr, int w, int h) {
        const char*  glyphs[2] = {icon::power, icon::restart};
        const char*  names[2]  = {"poweroff", "reboot"};
        for (int i = 0; i < 2; i++) {
            double bx, by;
            button_at(w, h, i, bx, by);
            const bool on = armed == names[i];
            cairo_new_path(cr);
            cairo_arc(cr, bx, by, 22, 0, 2 * M_PI);
            draw::color(cr, on ? theme::fade(theme::red, 0.9) : theme::fade(theme::base, 0.7));
            cairo_fill(cr);
            int gw, gh;
            draw::measure(glyphs[i], {theme::font_big, on ? theme::crust : theme::subtext}, gw, gh);
            draw::text_vcenter(cr, std::round(bx - gw / 2.0), by, glyphs[i], {theme::font_big, on ? theme::crust : theme::subtext});
        }
        if (!armed.empty()) {
            const std::string t = armed == "poweroff" ? "Click again to shut down" : "Click again to restart";
            int aw, ah;
            draw::measure(t, {theme::font, theme::red}, aw, ah);
            draw::text(cr, w - 26 - aw, h - 48 - 22 - 12 - ah, t, {theme::font, theme::red});
        }
    };

    // the dashboard: mid (0..1) how far the middle has come, wings (0..1) the sides
    draw_dashboard = [&](Screen& s, cairo_t* cr, int w, int h, double mid, double wings) {
        const double CW = 440, WING = 390 * std::clamp(wings, 0.0, 1.2);
        const double W = std::min(w - 48.0, CW + 2 * WING), H = std::min(580.0, h - 140.0);
        const double x = std::round((w - W) / 2), y = std::round((h - H) / 2), r = 21;
        const double side = (W - CW) / 2; // each wing, as far as it has opened
        cairo_save(cr);
        const double k = 0.92 + 0.08 * std::min(mid, 1.0); // it grows in a little
        cairo_translate(cr, w / 2.0, h / 2.0);
        cairo_scale(cr, k, k);
        cairo_translate(cr, -w / 2.0, -h / 2.0);
        cairo_push_group(cr);
        draw::fill_rounded(cr, x, y + 1.5, W, H, r, theme::Color{0, 0, 0, 0.14});
        draw::fill_rounded(cr, x, y, W, H, r, theme::surface0);
        draw::rounded_rect(cr, x + 0.75, y + 0.75, W - 1.5, H - 1.5, r);
        draw::color(cr, theme::surface1);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
        auto px = [](double size, theme::Color c, bool bold = false, int maxw = -1) {
            draw::TextOpts o{bold ? theme::font_bold : theme::font, c, maxw};
            o.px = size;
            return o;
        };
        auto centred = [&](double cx, double ty, const std::string& t, const draw::TextOpts& o) {
            int tw, th;
            draw::measure(t.empty() ? " " : t, o, tw, th);
            draw::text(cr, std::round(cx - tw / 2.0), ty, t, o);
            return th;
        };
        // ---- the middle: you, the time, the password box
        {
            const double cx = w / 2.0;
            double       ty = y + 34;
            const double ar = 46;
            cairo_new_path(cr);
            cairo_arc(cr, cx, ty + ar, ar, 0, 2 * M_PI);
            cairo_save(cr);
            if (face) {
                cairo_clip(cr);
                cairo_translate(cr, cx - ar, ty);
                image::paint_cover(cr, face, 2 * ar, 2 * ar);
            } else {
                draw::color(cr, theme::fade(theme::lavender, 0.25));
                cairo_fill(cr);
                const std::string initial(1, (char)std::toupper((unsigned char)(user.empty() ? '?' : user[0])));
                centred(cx, ty + ar - 24, initial, px(40, theme::lavender, true));
            }
            cairo_restore(cr);
            cairo_new_path(cr);
            cairo_arc(cr, cx, ty + ar, ar + 1.5, 0, 2 * M_PI);
            draw::color(cr, theme::fade(theme::lavender, 0.8));
            cairo_set_line_width(cr, 2);
            cairo_stroke(cr);
            ty += 2 * ar + 14;
            ty += centred(cx, ty, user, px(16, theme::text, true)) + 18;
            std::string t = time_text;
            if (auto nl = t.find('\n'); nl != std::string::npos) t = t.substr(0, nl) + ":" + t.substr(nl + 1);
            ty += centred(cx, ty, t, px(64, theme::text, true)) - 6;
            ty += centred(cx, ty, date_text, px(15, theme::subtext)) + 26;
            s.fx = std::round(cx - FIELD_W / 2), s.fy = std::round(ty);
            draw_field(cr, w, s.fx, s.fy);
        }
        // ---- the wings, once they have room
        if (side > 60) {
            const double a = std::clamp((wings - 0.35) / 0.65, 0.0, 1.0);
            cairo_push_group(cr);
            auto box = [&](double bx, double by, double bw, double bh) {
                draw::fill_rounded(cr, bx, by + 1.5, bw, bh, 16, theme::Color{0, 0, 0, 0.14});
                draw::fill_rounded(cr, bx, by, bw, bh, 16, theme::fade(theme::surface1, 0.55));
                draw::rounded_rect(cr, bx + 0.5, by + 0.5, bw - 1, bh - 1, 16);
                draw::color(cr, theme::fade(theme::text, 0.06));
                cairo_set_line_width(cr, 1);
                cairo_stroke(cr);
            };
            const double m = 14, gap = 8, bw = 390 - 2 * m;
            // left: the weather over the system
            const double lx = x + side - 390 + m, ty = y + m, th = H - 2 * m;
            const double wh = std::round(th * 0.42);
            box(lx, ty, bw, wh);
            const auto& wr = facts.weather;
            if (wr.ok) {
                draw::TextOpts io{theme::font_big, theme::lavender};
                io.px = 58;
                int iw, ih;
                const char* glyph = weather::icon(wr.code, wr.day);
                draw::measure(glyph, io, iw, ih);
                const double mid_y = ty + (wh - 52) / 2; // the icon and the temperature side by side, above the place
                draw::text_vcenter(cr, lx + 22, mid_y, glyph, io);
                const double tx = lx + 22 + iw + 22;
                draw::text_vcenter(cr, tx, mid_y - 10, std::to_string(wr.temp) + "°", px(40, theme::text, true));
                draw::text_vcenter(cr, tx, mid_y + 26, "Feels like " + std::to_string(wr.feels) + "°", px(12, theme::subtext));
                draw::text(cr, lx + 22, ty + wh - 46, wr.place, px(14, theme::text, true, (int)bw - 40));
                draw::text(cr, lx + 22, ty + wh - 26, weather::describe(wr.code), px(12, theme::lavender, false, (int)bw - 40));
            } else {
                centred(lx + bw / 2, ty + wh / 2 - 8, "No weather yet", px(13, theme::overlay0));
            }
            const double sy = ty + wh + gap, sh = th - wh - gap;
            const double cw = (bw - gap) / 2, ch = (sh - gap) / 2;
            struct Cell { const char* glyph; std::string value, name; int pct; };
            const Cell cells[4] = {
                {icon::memory, facts.memory >= 0 ? std::to_string(facts.memory) + "%" : "--", "Memory", facts.memory},
                {"\U000F02CA", facts.disk >= 0 ? std::to_string(facts.disk) + "%" : "--", "Disk", facts.disk},
                {facts.charging ? icon::bat_chg : icon::bat_full, facts.battery >= 0 ? std::to_string(facts.battery) + "%" : "--",
                 facts.charging ? "Battery, charging" : "Battery", facts.battery},
                {icon::clock, facts.uptime.empty() ? "--" : facts.uptime, "Up for", -1},
            };
            for (int i = 0; i < 4; i++) {
                const double cx0 = lx + (i % 2) * (cw + gap), cy0 = sy + (i / 2) * (ch + gap);
                box(cx0, cy0, cw, ch);
                draw::text_vcenter(cr, cx0 + 16, cy0 + 26, cells[i].glyph, {theme::font_big, theme::lavender});
                draw::text(cr, cx0 + 16, cy0 + ch - 58, cells[i].value, px(20, theme::text, true, (int)cw - 24));
                draw::text(cr, cx0 + 16, cy0 + ch - 32, cells[i].name, px(11, theme::subtext, false, (int)cw - 24));
                if (cells[i].pct >= 0) {
                    draw::fill_rounded(cr, cx0 + 16, cy0 + ch - 14, cw - 32, 4, 2, theme::fade(theme::overlay0, 0.35));
                    draw::fill_rounded(cr, cx0 + 16, cy0 + ch - 14, std::max(4.0, (cw - 32) * std::clamp(cells[i].pct, 0, 100) / 100.0), 4, 2,
                                       cells[i].pct >= 90 ? theme::red : theme::lavender);
                }
            }
            // right: what's playing over what's coming up
            const double rx = x + W - side + m;
            const double mh = std::round(th * 0.5);
            box(rx, ty, bw, mh);
            for (int i = 0; i < 3; i++) s.mbx[i] = s.mby[i] = -1000;
            if (facts.media.ok) {
                const double ax = rx + 18, ay = ty + 18, as = 88;
                cairo_save(cr);
                draw::rounded_rect(cr, ax, ay, as, as, 14);
                cairo_clip(cr);
                if (facts.art) {
                    cairo_translate(cr, ax, ay);
                    image::paint_cover(cr, facts.art, as, as);
                } else {
                    draw::color(cr, theme::surface1);
                    cairo_paint(cr);
                }
                cairo_restore(cr);
                if (!facts.art) centred(ax + as / 2, ay + as / 2 - 12, icon::music, {theme::font_big, theme::subtext});
                const int tw = (int)(bw - as - 54);
                draw::text(cr, ax + as + 16, ay + 14, facts.media.title.empty() ? "Unknown" : facts.media.title, px(16, theme::text, true, tw));
                draw::text(cr, ax + as + 16, ay + 40, facts.media.artist, px(12, theme::subtext, false, tw));
                draw::text(cr, ax + as + 16, ay + 62, facts.media.name, px(11, theme::lavender, false, tw));
                const double by = ty + mh - 40, bcx = rx + bw / 2;
                const char*  glyphs[3] = {icon::prev, facts.media.playing ? icon::pause : icon::play, icon::next};
                for (int i = 0; i < 3; i++) {
                    const double bx = bcx + (i - 1) * 64, br = i == 1 ? 24 : 18;
                    cairo_new_path(cr);
                    cairo_arc(cr, bx, by, br, 0, 2 * M_PI);
                    draw::color(cr, i == 1 ? theme::lavender : theme::fade(theme::surface1, 0.8));
                    cairo_fill(cr);
                    int gw, gh;
                    draw::measure(glyphs[i], {theme::font_big}, gw, gh);
                    draw::text_vcenter(cr, std::round(bx - gw / 2.0), by, glyphs[i], {theme::font_big, i == 1 ? theme::crust : theme::text});
                    s.mbx[i] = bx, s.mby[i] = by;
                }
            } else {
                centred(rx + bw / 2, ty + mh / 2 - 10, "Nothing playing", px(13, theme::overlay0));
            }
            const double ey = ty + mh + gap, eh = th - mh - gap;
            box(rx, ey, bw, eh);
            draw::text(cr, rx + 18, ey + 16, "Coming up", px(13, theme::text, true));
            if (facts.coming.empty()) {
                draw::text(cr, rx + 18, ey + 44, "Nothing in the next two days", px(12, theme::overlay0));
            } else {
                double ly = ey + 46;
                for (auto& e : facts.coming) {
                    tm lt;
                    localtime_r(&e.start, &lt);
                    char when[32];
                    strftime(when, sizeof when, e.all_day ? "%a" : "%a %H:%M", &lt);
                    draw::text(cr, rx + 18, ly, when, px(12, theme::lavender, true));
                    draw::text(cr, rx + 108, ly, e.title, px(12, theme::text, false, (int)bw - 126));
                    ly += 24;
                    if (ly > ey + eh - 24) break;
                }
            }
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, a);
        }
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, std::clamp(mid, 0.0, 1.0));
        cairo_restore(cr);
    };
    auto draw = [&](Screen& s, cairo_t* cr, int w, int h) {
        if (leaving_at < 0 || !s.sharp) return draw_lock(s, cr, w, h);
        const double t = leave_t(), e = 1 - std::pow(1 - t, 3); // eased out
        cairo_set_source_surface(cr, s.sharp, 0, 0); // the desktop's picture underneath
        cairo_paint(cr);
        cairo_push_group(cr);
        draw_lock(s, cr, w, h);
        cairo_pattern_t* lockp = cairo_pop_group(cr);
        cairo_save(cr);
        const double k = 1 + 0.05 * e; // opening out, from the middle
        cairo_translate(cr, w / 2.0, h / 2.0);
        cairo_scale(cr, k, k);
        cairo_translate(cr, -w / 2.0, -h / 2.0);
        cairo_set_source(cr, lockp);
        cairo_paint_with_alpha(cr, 1 - e);
        cairo_restore(cr);
        cairo_pattern_destroy(lockp);
        if (t < 1) s.surface->another_frame();
    };
    // the wallpaper at the screen's size, filled as eclipsed fills it, for the dissolve
    auto sharp_wallpaper = [&](Screen& s) {
        const auto wp = config().wallpaper_for(s.surface->output() ? s.surface->output()->name : "");
        if (s.w <= 0 || s.h <= 0 || wp.empty() || wp == "none") return;
        const image::Fill fill = image::fill_mode(config().wallpaper_fill);
        const bool        own  = fill == image::Fill::center || fill == image::Fill::tile;
        cairo_surface_t*  img  = image::load(expand_home(wp), own ? 0 : s.w, own ? 0 : s.h);
        if (!img) return;
        s.sharp     = cairo_image_surface_create(CAIRO_FORMAT_RGB24, s.w, s.h);
        cairo_t* cr = cairo_create(s.sharp);
        image::paint_fill(cr, img, s.w, s.h, fill, 1.0, theme::crust);
        cairo_destroy(cr);
        cairo_surface_destroy(img);
    };

    // The only two ways out: PAM accepted the password, or the grace period after an
    // automatic lock. Tell the compositor, and wait until it has heard.
    bool unlocked = false;
    auto unlock = [&] {
        if (!lock.obj) return;
        ext_session_lock_v1_unlock_and_destroy(lock.obj);
        lock.obj = nullptr;
        wl_display_roundtrip(client.display);
        unlocked = true;
    };
    auto in_grace = [&] { return grace > 0 && lock.locked && locked_at > 0 && boot_seconds() - locked_at < grace; };

    auto add_screen = [&](Output* o) {
        if (screens.count(o)) return;
        LayerSurface::Config cfg;
        cfg.lock   = lock.obj;
        cfg.output = o;
        Screen& s  = screens[o];
        s.surface  = std::make_unique<LayerSurface>(client, cfg);
        s.surface->on_draw = [&, o](cairo_t* cr, int w, int h) {
            Screen& sc = screens[o];
            draw(sc, cr, w, h);
            sc.full = false;
        };
        // Typing only changes the password box and the line under it: repaint just that.
        s.surface->damage_hint = [&, o](int w, int h, double& x, double& y, double& dw, double& dh) {
            if (screens[o].full || screens[o].moving || leaving_at >= 0) return false; // (the dissolve: everything)
            const double fy = screens[o].fy; // (where this frame put it: the dashboard moves it)
            (void)h;
            x  = std::max(0.0, (w - 760.0) / 2);
            dw = std::min((double)w, 760.0);
            y  = fy - 4;
            dh = FIELD_H + 70;
            return true;
        };
        s.surface->on_click = [&, o](uint32_t, double x, double y) {
            if (leaving_at >= 0) return; // on the way out
            if (in_grace()) { unlock(); return; }
            Screen& sc = screens[o];
            double  ex, ey;
            eye_at(sc, ex, ey);
            if (std::hypot(x - ex, y - ey) < 20) { reveal = !reveal; redraw(false); return; }
            if (dash_open && facts.media.ok) // the dashboard's music buttons
                for (int i = 0; i < 3; i++)
                    if (std::hypot(x - sc.mbx[i], y - sc.mby[i]) < 24) {
                        status.media_command(facts.media.player, i == 0 ? "Previous" : i == 2 ? "Next" : "PlayPause");
                        last_key = boot_seconds();
                        return; // (the player announces its change; the dashboard follows that)
                    }
            for (int i = 0; i < 2; i++) {
                double bx, by;
                button_at(sc.w, sc.h, i, bx, by);
                if (std::hypot(x - bx, y - by) > 24) continue;
                const std::string what = i == 0 ? "poweroff" : "reboot";
                if (armed == what && boot_seconds() - armed_at < 4) {
#ifdef ECLIPSE_LOCK_TEST_PAM_DIR
                    fprintf(stderr, "eclipse-lock: would run systemctl %s\n", what.c_str()); // test builds never do it
#else
                    util::spawn("systemctl " + what);
#endif
                    armed.clear();
                } else {
                    armed = what, armed_at = boot_seconds();
                }
                redraw(true);
                return;
            }
            if (!armed.empty()) { armed.clear(); redraw(true); } // a click anywhere else disarms
        };
        s.surface->on_motion = [&](double, double) {
            if (in_grace()) unlock();
        };
        s.surface->on_key = [&](xkb_keysym_t sym, const std::string& utf8, bool ctrl) {
            if (leaving_at >= 0) return; // on the way out
            if (in_grace()) { unlock(); return; } // just locked when idle: you're still here
            if (auth.busy()) return; // one attempt at a time
            const bool had_note = failed || !message.empty();
            failed = false;
            message.clear();
            if (dash_on) {
                last_key = boot_seconds();
                if (sym == XKB_KEY_Escape) {
                    if (dash_open) dash_open = false, dash_at = last_key;
                } else if (!dash_open && (!utf8.empty() || sym == XKB_KEY_Return || sym == XKB_KEY_BackSpace)) {
                    dash_open = true, dash_at = last_key;
                }
                redraw(true);
            }
            switch (sym) {
                case XKB_KEY_Return:
                case XKB_KEY_KP_Enter:
                    if (secret.len == 0) break;
                    auth.check(secret.data, secret.len);
                    secret.clear();
                    reveal = false;
                    break;
                case XKB_KEY_Tab:
                case XKB_KEY_ISO_Left_Tab: reveal = !reveal; break;
                case XKB_KEY_BackSpace:
                    if (ctrl) secret.clear();
                    else secret.backspace();
                    break;
                case XKB_KEY_Escape: secret.clear(); reveal = false; break;
                default:
                    if (ctrl && (sym == XKB_KEY_u || sym == XKB_KEY_U)) secret.clear();
                    else if (!ctrl && !utf8.empty() && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f) secret.add(utf8);
                    else if (!had_note) return; // a modifier on its own: nothing to redraw
                    break;
            }
            redraw(false);
        };
    };

    client.on_output_ready   = add_screen;
    client.on_output_removed = [&](Output* o) {
        if (auto it = screens.find(o); it != screens.end()) {
            if (it->second.back) cairo_surface_destroy(it->second.back);
            screens.erase(it);
        }
    };

    int clock_fd = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK);
    arm_minute(clock_fd);

    // ---------------------------------------------------------------- run
    int exit_status = 0;
    for (;;) {
        // the dissolve is over (or no frames came): in you go. Before before_poll(), which
        // readies the connection for reading: unlock()'s roundtrip would wait on that forever
        if (leaving_at >= 0 && boot_seconds() - leaving_at >= LEAVE) {
            unlock();
#ifndef ECLIPSE_LOCK_TEST_PAM_DIR
            util::spawn("eclipse-msg unlocked"); // the bar's widgets rise in, as at login (not from the tests' builds)
#endif
            break;
        }
        client.before_poll(); // announces outputs (creating their lock surfaces) and draws
        if (lock.finished) {
            // The compositor ended the lock without our asking: it was refused (something
            // else is already locking the session) or taken away. Either way, we never unlocked.
            fprintf(stderr, lock.locked ? "eclipse-lock: the compositor ended the lock\n"
                                        : "eclipse-lock: the session is already locked by something else\n");
            exit_status = 2;
            break;
        }
        if (unlocked) break; // the grace period let you back in
        if (lock.locked && locked_at == 0) {
            locked_at = boot_seconds();
#ifndef ECLIPSE_LOCK_TEST_PAM_DIR
            util::spawn("eclipse-msg locked"); // eclipsed notes when (agent_digest: what came in while you were away)
#endif
        }
        if (status.process() & Status::MediaChanged) { read_info(); read_facts(); redraw(true); }
        // the dashboard closes after 30 s without a key (and nothing typed)
        if (dash_open && secret.len == 0 && !auth.busy() && boot_seconds() - last_key > 30) {
            dash_open = false, dash_at = boot_seconds();
            redraw(true);
        }
        pollfd fds[6] = {{client.fd(), POLLIN, 0}, {client.repeat_fd(), POLLIN, 0}, {clock_fd, POLLIN, 0}, {leaving_at < 0 ? auth.fd() : -1, POLLIN, 0},
                         {status.user_fd(), status.user_events(), 0}, {status.system_fd(), status.system_events(), 0}};
        // An armed session button disarms itself after 4 s
        int wait_ms = armed.empty() ? -1 : std::max(0, (int)((armed_at + 4 - boot_seconds()) * 1000));
        if (dash_open) { // wake up to close it
            const int close_ms = std::max(0, (int)((last_key + 30.5 - boot_seconds()) * 1000));
            wait_ms = wait_ms < 0 ? close_ms : std::min(wait_ms, close_ms);
        }
        if (leaving_at >= 0) { // keep the unlock's time
            const int left = std::max(0, (int)std::ceil((leaving_at + LEAVE - boot_seconds()) * 1000));
            wait_ms        = wait_ms < 0 ? left : std::min(wait_ms, left);
        }
        if (poll(fds, 6, wait_ms) < 0 && errno != EINTR) { exit_status = 1; break; }
        if (!armed.empty() && boot_seconds() - armed_at >= 4) { armed.clear(); redraw(true); }
        client.after_poll(fds[0].revents & POLLIN);
        if (fds[0].revents & (POLLERR | POLLHUP)) { exit_status = 1; break; } // compositor gone; it keeps the lock
        if (fds[1].revents & POLLIN) client.on_repeat_timer();

        if (fds[2].revents & POLLIN) {
            uint64_t n;
            if (read(clock_fd, &n, sizeof n) < 0) {}
            time_text = lock_time();
            date_text = now("%A, %d %B");
            read_info(); // the weather file may have been renewed
            read_facts();
            arm_minute(clock_fd);
            redraw(true);
        }

        if ((fds[3].revents & POLLIN) && leaving_at < 0) { // (once the password was right, nothing more to hear)
            std::string  said;
            Auth::Result r = auth.take(said);
            if (r == Auth::Result::Ok) {
#ifndef ECLIPSE_LOCK_TEST_PAM_DIR
                mark_lock_verified(); // a real password got us back in: automatic locking is safe from now on
#endif
                for (auto& [o, s] : screens) sharp_wallpaper(s); // (a decode each: well inside the dissolve's time)
                leaving_at = boot_seconds();
                redraw(true);
                continue;
            }
            if (r != Auth::Result::Pending) {
                failed  = true;
                message = !said.empty() ? said : r == Auth::Result::Denied ? "That password isn't right" : "Couldn't check the password";
                redraw(false);
            }
        }
    }

    for (auto& [o, s] : screens) {
        if (s.back) cairo_surface_destroy(s.back);
        if (s.sharp) cairo_surface_destroy(s.sharp);
    }
    screens.clear();
    if (face) cairo_surface_destroy(face);
    if (facts.art) cairo_surface_destroy(facts.art);
    close(clock_fd);
    return exit_status;
}
