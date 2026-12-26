#include "log.hpp"

#include "env_readers.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <io.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

namespace utils::log
{

// read on every call, so it stays outside the sink mutex
static std::atomic<Level> threshold{Level::Info};

static std::mutex sink_mutex;
static std::string service_name;

// the most of an upstream text one line carries
constexpr std::size_t MAX_CLIPPED_CHARS = 500;

// the ts slot every line fills in place: "YYYY-MM-DDTHH:MM:SS.mmmZ"
constexpr char TS_PLACEHOLDER[] = "0000-00-00T00:00:00.000Z";
constexpr std::size_t TS_LEN = sizeof(TS_PLACEHOLDER) - 1;

// one prebuilt line per fatal signal, since the handler may not allocate
struct FatalLine
{
    int sig = 0;
    char text[512] = {};
    std::size_t len = 0;
    std::size_t ts_at = 0;
};

constexpr std::size_t MAX_FATAL = 4;
static FatalLine fatal_lines[MAX_FATAL];
static std::size_t fatal_count = 0;

// set by the terminate handler, so the SIGABRT from its abort() is not logged twice
static volatile std::sig_atomic_t crash_logged = 0;

static std::optional<Level> known_level(std::string_view name);
static const char* label(Level level);
static nlohmann::ordered_json head(std::string_view ts, const char* level, std::string_view src, std::string_view msg);
static std::string dump(const nlohmann::ordered_json& line);
static void format_ts(char* out, long long epoch_ms) noexcept;
static void put_digits(char* out, long long value, int width) noexcept;
[[noreturn]] static void on_terminate() noexcept;
static void prepare_signal(int sig, const char* name);
static void on_fatal_signal(int sig);
static void write_stderr(const char* data, std::size_t len) noexcept;

void set_service(std::string_view service)
{
    service_name = service;
}

void set_level(Level level)
{
    threshold.store(level, std::memory_order_relaxed);
}

Level parse_level(std::string_view name, Level fallback)
{
    return known_level(name).value_or(fallback);
}

Level env_level()
{
    const std::optional<std::string> name = env::read("LOG_LEVEL");
    if (!name)
        return Level::Info;

    const std::optional<Level> level = known_level(*name);
    if (!level)
        throw std::runtime_error("invalid LOG_LEVEL in environment");

    return *level;
}

bool enabled(Level level)
{
    return level >= threshold.load(std::memory_order_relaxed);
}

void write(Level level, std::string_view src, std::string_view msg, const nlohmann::json& fields)
{
    const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();
    char ts[TS_LEN];
    format_ts(ts, std::chrono::duration_cast<std::chrono::milliseconds>(since_epoch).count());

    nlohmann::ordered_json line = head(std::string_view(ts, TS_LEN), label(level), src, msg);

    // caller fields follow the required keys and never replace them
    if (fields.is_object())
    {
        for (const auto& [key, value] : fields.items())
        {
            if (!line.contains(key))
                line[key] = nlohmann::ordered_json(value);
        }
    }

    const std::string text = dump(line);

    // only the stream write is locked, so nothing that can throw ever holds the mutex
    std::lock_guard<std::mutex> lk(sink_mutex);
    std::cout << text << '\n' << std::flush;
}

std::string clip(const std::string& text)
{
    return text.substr(0, MAX_CLIPPED_CHARS);
}

void failure(std::string_view src, std::string_view msg, const cpr::Response& res, nlohmann::json fields)
{
    if (!enabled(Level::Warn))
        return;

    fields["status"] = res.status_code;

    // status 0 means nothing answered, and only cpr's error names why
    if (res.error)
        fields["err"] = res.error.message;

    if (!res.text.empty())
        fields["body"] = clip(res.text);

    write(Level::Warn, src, msg, fields);
}

void install_crash_handlers()
{
    std::set_terminate(on_terminate);

    // SIGBUS does not exist on windows
    fatal_count = 0;
    prepare_signal(SIGSEGV, "SIGSEGV");
    prepare_signal(SIGABRT, "SIGABRT");
    prepare_signal(SIGFPE, "SIGFPE");
#ifdef SIGBUS
    prepare_signal(SIGBUS, "SIGBUS");
#endif
}

/// @brief the level a name stands for
/// @param name "debug", "info", "warn" or "error", in any case
/// @return the level, nullopt for any other name
static std::optional<Level> known_level(std::string_view name)
{
    std::string lowered(name);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lowered == "debug")
        return Level::Debug;
    if (lowered == "info")
        return Level::Info;
    if (lowered == "warn")
        return Level::Warn;
    if (lowered == "error")
        return Level::Error;

    return std::nullopt;
}

static const char* label(Level level)
{
    switch (level)
    {
    case Level::Debug:
        return "debug";
    case Level::Info:
        return "info";
    case Level::Warn:
        return "warn";
    case Level::Error:
        return "error";
    }

    return "info";
}

static nlohmann::ordered_json head(std::string_view ts, const char* level, std::string_view src, std::string_view msg)
{
    nlohmann::ordered_json line;
    line["ts"] = std::string(ts);
    line["level"] = level;

    // left out when unset, so a log collector can fill it in
    if (!service_name.empty())
        line["service"] = service_name;

    line["src"] = std::string(src);
    line["msg"] = std::string(msg);

    return line;
}

// replace keeps a cut multibyte character from throwing out of the logger
static std::string dump(const nlohmann::ordered_json& line)
{
    return line.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
}

// civil date from days since 1970 (Howard Hinnant's algorithm); integer math only,
// so the signal handler can use it too
static void format_ts(char* out, long long epoch_ms) noexcept
{
    const long long secs = epoch_ms / 1000;
    const long long sod = secs % 86400;
    const long long z = secs / 86400 + 719468;

    const long long era = z / 146097;
    const long long doe = z - era * 146097;
    const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long long mp = (5 * doy + 2) / 153;
    const long long day = doy - (153 * mp + 2) / 5 + 1;
    const long long month = mp < 10 ? mp + 3 : mp - 9;
    const long long year = yoe + era * 400 + (month <= 2 ? 1 : 0);

    put_digits(out, year, 4);
    out[4] = '-';
    put_digits(out + 5, month, 2);
    out[7] = '-';
    put_digits(out + 8, day, 2);
    out[10] = 'T';
    put_digits(out + 11, sod / 3600, 2);
    out[13] = ':';
    put_digits(out + 14, sod % 3600 / 60, 2);
    out[16] = ':';
    put_digits(out + 17, sod % 60, 2);
    out[19] = '.';
    put_digits(out + 20, epoch_ms % 1000, 3);
    out[23] = 'Z';
}

// exactly `width` zero padded digits
static void put_digits(char* out, long long value, int width) noexcept
{
    for (int i = width - 1; i >= 0; --i)
    {
        out[i] = static_cast<char>('0' + value % 10);
        value /= 10;
    }
}

[[noreturn]] static void on_terminate() noexcept
{
    try
    {
        // terminate can also fire with nothing in flight (noexcept breach, joinable thread destroyed)
        std::string err = "terminate called without an active exception";

        if (std::exception_ptr current = std::current_exception())
        {
            try
            {
                std::rethrow_exception(current);
            }
            catch (const std::exception& e)
            {
                err = e.what();
            }
            catch (...)
            {
                err = "non-standard exception";
            }
        }

        write(Level::Error, "crash", "uncaught exception", {{"err", err}});
    }
    catch (...)
    {
    }

    crash_logged = 1;
    std::abort();
}

static void prepare_signal(int sig, const char* name)
{
    nlohmann::ordered_json line = head(TS_PLACEHOLDER, "error", "crash", "fatal signal");
    line["signal"] = name;

    const std::string text = dump(line) + "\n";
    if (fatal_count >= MAX_FATAL || text.size() > sizeof(FatalLine::text))
        return;

    FatalLine& slot = fatal_lines[fatal_count];
    text.copy(slot.text, text.size());
    slot.sig = sig;
    slot.len = text.size();
    slot.ts_at = text.find(TS_PLACEHOLDER);
    ++fatal_count;

    std::signal(sig, on_fatal_signal);
}

static void on_fatal_signal(int sig)
{
    const FatalLine* slot = nullptr;
    for (std::size_t i = 0; i < fatal_count; ++i)
    {
        if (fatal_lines[i].sig == sig)
            slot = &fatal_lines[i];
    }

    // the terminate handler already logged the abort it is causing
    if (slot && !crash_logged)
    {
        // stamp the time into a stack copy; timespec_get and plain loops take no locks
        char line[sizeof(FatalLine::text)];
        for (std::size_t i = 0; i < slot->len; ++i)
            line[i] = slot->text[i];

        std::timespec now{};
        std::timespec_get(&now, TIME_UTC);
        format_ts(line + slot->ts_at, static_cast<long long>(now.tv_sec) * 1000 + now.tv_nsec / 1000000);

        write_stderr(line, slot->len);
    }

    // default action again, so the exit code still names the signal
    std::signal(sig, SIG_DFL);

#ifndef _WIN32
    // the handler runs with sig blocked; unblock it so raise acts right away
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
#endif

    std::raise(sig);

    // pid 1 in a container ignores default action signals, so exit with the code the signal would give
    std::_Exit(128 + sig);
}

// fd 2 directly, since iostreams and stdio are not safe inside a signal handler
static void write_stderr(const char* data, std::size_t len) noexcept
{
#ifdef _WIN32
    _write(2, data, static_cast<unsigned int>(len));
#else
    [[maybe_unused]] const ssize_t written = ::write(2, data, len);
#endif
}

} // namespace utils::log
