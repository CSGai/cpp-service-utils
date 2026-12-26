#pragma once

#include <cpr/response.h>
#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

/// one JSON object per stdout line: ts, level, service, src, msg, then the caller's fields.
/// each line is written whole under one mutex and flushed, so threads never interleave
namespace utils::log
{

enum class Level
{
    Debug,
    Info,
    Warn,
    Error
};

/// the service name on every line; set once at startup, before any thread logs
void set_service(std::string_view service);

/// drop anything below `level`; defaults to Info
void set_level(Level level);

/// "debug", "info", "warn" or "error"; anything else gives `fallback`
Level parse_level(std::string_view name, Level fallback = Level::Info);

/// LOG_LEVEL from the environment in any case, Info when missing; throws std::runtime_error on an unknown name
Level env_level();

/// whether `level` currently passes the threshold, so hot loops can skip building fields
bool enabled(Level level);

/// write one line; `fields` is a json object merged flat after the required keys, which it cannot replace
void write(Level level, std::string_view src, std::string_view msg, const nlohmann::json& fields = {});

/// e.g. warn("client", "endpoint failed", {{"url", url}, {"status", 503}})
inline void debug(std::string_view src, std::string_view msg, const nlohmann::json& fields = {})
{
    if (enabled(Level::Debug))
        write(Level::Debug, src, msg, fields);
}

inline void info(std::string_view src, std::string_view msg, const nlohmann::json& fields = {})
{
    if (enabled(Level::Info))
        write(Level::Info, src, msg, fields);
}

inline void warn(std::string_view src, std::string_view msg, const nlohmann::json& fields = {})
{
    if (enabled(Level::Warn))
        write(Level::Warn, src, msg, fields);
}

inline void error(std::string_view src, std::string_view msg, const nlohmann::json& fields = {})
{
    if (enabled(Level::Error))
        write(Level::Error, src, msg, fields);
}

/// @brief cut upstream text to what one log line carries
/// @param text the text
/// @return its first 500 characters
std::string clip(const std::string& text);

/// warn with the response's status, cpr's error when the request failed and the body cut to 500 chars when one came back
void failure(std::string_view src, std::string_view msg, const cpr::Response& res, nlohmann::json fields = {});

/// uncaught exceptions and fatal signals leave one src "crash" line before the process dies;
/// call after set_service, since the signal lines bake the name in
void install_crash_handlers();

} // namespace utils::log
