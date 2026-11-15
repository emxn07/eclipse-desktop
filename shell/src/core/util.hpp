#pragma once
#include <optional>
#include <string>

namespace util {

// Run a shell command fully detached from us (double fork + setsid), so closing
// eclipsed never takes the launched app down with it.
void spawn(const std::string& cmd);

// Run a command and return its stdout (trimmed). Blocks; use only for quick tools.
std::optional<std::string> capture(const std::string& cmd);

std::optional<std::string> read_file(const std::string& path);
std::string                trim(std::string s);
std::string                home();
std::string                env_or(const char* name, const std::string& fallback);

// Make sure our own folder and ~/.local/bin are on PATH, so commands like `eclipse-launch`
// resolve even if we were started from somewhere with a bare PATH.
void ensure_path();

} // namespace util
