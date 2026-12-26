#pragma once

#include <functional>
#include <string_view>

namespace utils::service
{

/// @brief run a service: log under its name, install the crash and stop handlers, read LOG_LEVEL, then call the body
/// @param name the service name on every log line
/// @param body the service itself, answering the exit code
/// @return the body's exit code, or 1 after logging a fatal error when it throws or LOG_LEVEL is invalid
int run(std::string_view name, const std::function<int()>& body);

} // namespace utils::service
