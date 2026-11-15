#include "util.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace util {

void spawn(const std::string& cmd) {
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        setsid();
        // reset signal handling the app shouldn't inherit
        sigset_t all;
        sigemptyset(&all);
        sigprocmask(SIG_SETMASK, &all, nullptr);
        signal(SIGCHLD, SIG_DFL);
        if (fork() == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) close(devnull);
            }
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(pid, nullptr, 0);
}

std::optional<std::string> capture(const std::string& cmd) {
    FILE* p = popen((cmd + " 2>/dev/null").c_str(), "r");
    if (!p) return std::nullopt;
    std::string out;
    char        buf[512];
    size_t      n;
    while ((n = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    int rc = pclose(p);
    if (rc != 0 && out.empty()) return std::nullopt;
    return trim(out);
}

std::optional<std::string> read_file(const std::string& path) {
    std::ifstream f(path);
    if (!f) return std::nullopt;
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string trim(std::string s) {
    const char* ws = " \t\r\n";
    s.erase(0, s.find_first_not_of(ws));
    auto e = s.find_last_not_of(ws);
    if (e == std::string::npos) return "";
    s.erase(e + 1);
    return s;
}

std::string home() { return env_or("HOME", "/tmp"); }

std::string env_or(const char* name, const std::string& fallback) {
    const char* v = getenv(name);
    return v && *v ? v : fallback;
}

void ensure_path() {
    std::string path = env_or("PATH", "/usr/local/bin:/usr/bin");
    auto add = [&](const std::string& dir) {
        if (dir.empty() || (":" + path + ":").find(":" + dir + ":") != std::string::npos) return;
        path = dir + ":" + path;
    };
    add(home() + "/.local/bin");
    char    self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) {
        std::string exe(self, n);
        add(exe.substr(0, exe.rfind('/')));
    }
    setenv("PATH", path.c_str(), 1);
}

} // namespace util
