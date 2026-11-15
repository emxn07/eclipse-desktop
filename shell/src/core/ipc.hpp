#pragma once
#include <functional>
#include <optional>
#include <string>

// eclipsed's control socket ($XDG_RUNTIME_DIR/eclipse.sock): one line in, one line out.
//
// Keybinds and panels used to reach eclipsed with `pkill -SIGNAL`, which has to read all of
// /proc to find it (tens of milliseconds) and can't carry an argument or an answer. A
// socket costs microseconds, and `eclipse-msg volume up 5` says what it means.
namespace ipc {

std::string socket_path();

class Server {
  public:
    ~Server();
    // false if the socket can't be created. `already_running` is set when another eclipsed answers on it.
    bool listen(bool* already_running = nullptr);
    int  fd() const { return m_fd; }
    // Serve every client waiting right now. `handle` gets the command and returns the reply.
    void serve(const std::function<std::string(const std::string&)>& handle);

  private:
    int         m_fd = -1;
    std::string m_path;
};

// Send one command to the running eclipsed. nullopt when it isn't running.
std::optional<std::string> send(const std::string& command, int timeout_ms = 400);

} // namespace ipc
