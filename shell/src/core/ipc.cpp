#include "ipc.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "util.hpp"

namespace ipc {

namespace {

bool address(const std::string& path, sockaddr_un& addr) {
    addr            = {};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) return false;
    memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    return true;
}

// Read up to the first newline (or end of stream), giving up after timeout_ms.
std::string read_line(int fd, int timeout_ms) {
    std::string out;
    char        buf[512];
    while (out.size() < 4096) {
        pollfd p{fd, POLLIN, 0};
        if (poll(&p, 1, timeout_ms) <= 0) break;
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
        out.append(buf, (size_t)n);
        if (auto nl = out.find('\n'); nl != std::string::npos) {
            out.resize(nl);
            break;
        }
    }
    return util::trim(out);
}

} // namespace

std::string socket_path() { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse.sock"; }

std::optional<std::string> send(const std::string& command, int timeout_ms) {
    sockaddr_un addr;
    if (!address(socket_path(), addr)) return std::nullopt;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return std::nullopt;
    if (connect(fd, (sockaddr*)&addr, sizeof addr) < 0) {
        close(fd);
        return std::nullopt;
    }
    std::string line = command + "\n";
    if (write(fd, line.data(), line.size()) != (ssize_t)line.size()) {
        close(fd);
        return std::nullopt;
    }
    std::string reply = read_line(fd, timeout_ms);
    close(fd);
    return reply;
}

Server::~Server() {
    if (m_fd >= 0) {
        close(m_fd);
        unlink(m_path.c_str());
    }
}

bool Server::listen(bool* already_running) {
    if (already_running) *already_running = false;
    m_path = socket_path();
    sockaddr_un addr;
    if (!address(m_path, addr)) return false;
    // A socket file left by a crash is stale; one that answers belongs to a live eclipsed.
    if (send("ping", 200)) {
        if (already_running) *already_running = true;
        return false;
    }
    unlink(m_path.c_str());
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    if (bind(fd, (sockaddr*)&addr, sizeof addr) < 0 || ::listen(fd, 16) < 0) {
        close(fd);
        return false;
    }
    m_fd = fd;
    return true;
}

void Server::serve(const std::function<std::string(const std::string&)>& handle) {
    for (;;) {
        int c = accept4(m_fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (c < 0) return;
        // A client that connects and then says nothing must not stall the bar: 50 ms, then drop it.
        std::string cmd   = read_line(c, 50);
        std::string reply = cmd.empty() ? "error empty command" : handle(cmd);
        reply += "\n";
        if (::send(c, reply.data(), reply.size(), MSG_NOSIGNAL) < 0) {}
        close(c);
    }
}

} // namespace ipc
