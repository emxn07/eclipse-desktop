#include "util.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace util {

void spawn(const std::string& cmd, const std::string& dir) {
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
            if (!dir.empty() && chdir(dir.c_str()) != 0) {} // a missing folder: start where we are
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

int spawn_with_stdin(const std::string& cmd) {
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        setsid();
        sigset_t all;
        sigemptyset(&all);
        sigprocmask(SIG_SETMASK, &all, nullptr);
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        if (fork() == 0) {
            dup2(p[0], STDIN_FILENO); // dup2 clears close-on-exec on the copy
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
            _exit(127);
        }
        _exit(0);
    }
    close(p[0]);
    waitpid(pid, nullptr, 0);
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK);
    return p[1];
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

bool on_path(const std::string& cmd) {
    const std::string bin = cmd.substr(0, cmd.find(' '));
    std::stringstream ss(env_or("PATH", "/usr/local/bin:/usr/bin"));
    for (std::string dir; std::getline(ss, dir, ':');)
        if (!dir.empty() && access((dir + "/" + bin).c_str(), X_OK) == 0) return true;
    return false;
}

int pid_of(const std::string& name) {
    DIR* proc = opendir("/proc");
    if (!proc) return 0;
    int found = 0;
    while (dirent* e = readdir(proc)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[300], comm[32] = {};
        snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ssize_t n = read(fd, comm, sizeof comm - 1);
        close(fd);
        if (n > 0 && comm[n - 1] == '\n') comm[n - 1] = 0;
        if (name.substr(0, 15) == comm) { // the kernel keeps 15 characters of a name
            found = atoi(e->d_name);
            break;
        }
    }
    closedir(proc);
    return found;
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
