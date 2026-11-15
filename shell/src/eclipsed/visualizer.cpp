#include "visualizer.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "util.hpp"

void Visualizer::want(bool on) {
    if (on == running()) return;
    if (!on) {
        stop();
        return;
    }
    if (!util::on_path("cava")) return;
    // cava reads its settings from a file; ours lives with our other runtime files
    const std::string conf = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-cava.conf";
    std::ofstream(conf) << "[general]\nbars = " << BARS << "\nframerate = 30\nautosens = 1\n"
                           "[input]\nmethod = pipewire\nsource = auto\n"
                           "[output]\nmethod = raw\nraw_target = /dev/stdout\ndata_format = binary\nbit_format = 8bit\n"
                           "channels = mono\nmono_option = average\n"
                           "[smoothing]\nnoise_reduction = 77\n";
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return;
    }
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        signal(SIGPIPE, SIG_DFL);
        dup2(p[1], STDOUT_FILENO);
        int null = open("/dev/null", O_RDWR);
        if (null >= 0) dup2(null, STDIN_FILENO), dup2(null, STDERR_FILENO);
        execlp("cava", "cava", "-p", conf.c_str(), (char*)nullptr);
        _exit(127);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    m_fd  = p[0];
    m_pid = pid;
}

void Visualizer::stop() {
    if (m_pid > 0) {
        kill(m_pid, SIGTERM);
        waitpid(m_pid, nullptr, 0); // cava exits at once on SIGTERM
    }
    if (m_fd >= 0) close(m_fd);
    m_fd = -1, m_pid = -1;
    m_partial.clear();
    std::fill(m_levels.begin(), m_levels.end(), 0);
}

void Visualizer::read_frames() {
    uint8_t buf[4096];
    ssize_t n;
    bool    got = false;
    while ((n = read(m_fd, buf, sizeof buf)) > 0) {
        m_partial.insert(m_partial.end(), buf, buf + n);
        while (m_partial.size() >= (size_t)BARS) { // keep only the newest whole frame
            m_levels.assign(m_partial.begin(), m_partial.begin() + BARS);
            m_partial.erase(m_partial.begin(), m_partial.begin() + BARS);
            got = true;
        }
    }
    if (n == 0) { // cava went away
        stop();
        got = true;
    }
    if (got && on_frame) on_frame();
}
