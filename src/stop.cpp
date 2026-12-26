#include "stop.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <stop_token>
#include <thread>

namespace utils::stop
{

// the signal handler writes the flags, so they may never take a lock
static_assert(std::atomic<bool>::is_always_lock_free);

// a handler cannot wake a sleeper, so sleeps look at the level this often
constexpr std::chrono::milliseconds sleep_slice{200};

static void on_stop_signal(int signal_number);

template <typename Clock, typename Duration>
static bool sleep_until(const std::stop_token& token, std::chrono::time_point<Clock, Duration> deadline);

void install_handlers()
{
    std::signal(SIGTERM, on_stop_signal);
    std::signal(SIGINT, on_stop_signal);
}

bool waitUntil(std::chrono::sys_time<std::chrono::nanoseconds> deadline)
{
    return sleep_until(std::stop_token{}, deadline);
}

bool waitFor(std::chrono::nanoseconds duration)
{
    return waitFor(std::stop_token{}, duration);
}

bool waitFor(std::stop_token token, std::chrono::nanoseconds duration)
{
    return sleep_until(token, std::chrono::steady_clock::now() + duration);
}

/// @brief set the flags: SIGTERM one at a time, SIGINT both
/// @param signal_number the signal that arrived
static void on_stop_signal(int signal_number)
{
    // windows drops a handler once it fires
    std::signal(signal_number, on_stop_signal);

    const bool already_requested = requested.exchange(true);
    if (signal_number == SIGINT || already_requested)
        forced = true;
}

/// @brief sleep in slices until the deadline or a stop
/// @param token the caller's own stop, empty when it has none
/// @param deadline when to return, on the clock to follow
/// @return false when either stop arrived
template <typename Clock, typename Duration>
static bool sleep_until(const std::stop_token& token, std::chrono::time_point<Clock, Duration> deadline)
{
    while (!requested && !token.stop_requested() && Clock::now() < deadline)
        std::this_thread::sleep_for(std::min<std::chrono::nanoseconds>(sleep_slice, deadline - Clock::now()));

    return !requested && !token.stop_requested();
}

} // namespace utils::stop
