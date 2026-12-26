#pragma once

#include <atomic>
#include <chrono>
#include <stop_token>

/// the process stop, raised by signals, and the sleeps it ends
namespace utils::stop
{

/// any stop was asked for: start no new work and skip waits
inline std::atomic<bool> requested{false};

/// the stop no longer waits for work in flight
inline std::atomic<bool> forced{false};

/// a first SIGTERM sets requested; a SIGINT or a second SIGTERM sets forced as well
void install_handlers();

/// @brief sleep until a wall clock time, following corrections of the clock
/// @param deadline when to return
/// @return false when a stop ended the sleep, or was there before it
bool waitUntil(std::chrono::sys_time<std::chrono::nanoseconds> deadline);

/// @brief sleep for a while
/// @param duration how long
/// @return false when a stop ended the sleep, or was there before it
bool waitFor(std::chrono::nanoseconds duration);

/// @brief sleep for a while, ending on the token as well as on the process stop
/// @param token the caller's own stop
/// @param duration how long
/// @return false when either stop ended the sleep, or was there before it
bool waitFor(std::stop_token token, std::chrono::nanoseconds duration);

} // namespace utils::stop
