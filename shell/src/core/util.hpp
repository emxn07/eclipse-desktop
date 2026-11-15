#pragma once
#include <optional>
#include <string>

namespace util {

// Run a shell command fully detached from us (double fork + setsid), so closing
// eclipsed never takes the launched app down with it.
// `dir`: the folder it starts in (default: ours).
void spawn(const std::string& cmd, const std::string& dir = "");

// Like spawn(), but the command reads its stdin from a pipe: returns the (non-blocking)
// writing end, or -1. Closing it is how the child learns we are gone.
int spawn_with_stdin(const std::string& cmd);

// Run a command and return its stdout (trimmed). Blocks; use only for quick tools.
std::optional<std::string> capture(const std::string& cmd);

std::optional<std::string> read_file(const std::string& path);
std::string                trim(std::string s);
std::string                home();
std::string                env_or(const char* name, const std::string& fallback);

// Is this program on PATH? (`cmd` may carry arguments; only its first word is looked up)
bool on_path(const std::string& cmd);

// The pid of a running program with exactly this name, or 0. Reads /proc/*/comm only.
int pid_of(const std::string& name);

// Make sure our own folder and ~/.local/bin are on PATH, so commands like `eclipse-launch`
// resolve even if we were started from somewhere with a bare PATH.
void ensure_path();

} // namespace util
