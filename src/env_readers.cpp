#include "env_readers.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace utils::env
{

static int parse_count(const char* name, const std::string& value, int smallest);
static std::runtime_error invalid_value(const char* name);

std::optional<std::string> read(const char* name)
{
    const char* value = std::getenv(name);
    if (!value || !*value)
        return std::nullopt;

    return value;
}

std::string read_or_default(const char* name, const std::string& fallback)
{
    return read(name).value_or(fallback);
}

std::string read_or_refuse(const char* name)
{
    const std::optional<std::string> value = read(name);
    if (!value)
        throw std::runtime_error(std::string("missing ") + name + " in environment");

    return *value;
}

int count_or_default(const char* name, int fallback, int smallest)
{
    const std::optional<std::string> value = read(name);

    return value ? parse_count(name, *value, smallest) : fallback;
}

int count_or_refuse(const char* name, int smallest)
{
    return parse_count(name, read_or_refuse(name), smallest);
}

bool flag_or_default(const char* name, bool fallback)
{
    std::optional<std::string> value = read(name);
    if (!value)
        return fallback;

    std::transform(value->begin(), value->end(), value->begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (*value != "true" && *value != "false")
        throw invalid_value(name);

    return *value == "true";
}

/// @brief read the whole text as a number; throws when it is not one or is below smallest
/// @param name the variable, for the refusal
/// @param value its text
/// @param smallest the lowest number taken
/// @return the number
static int parse_count(const char* name, const std::string& value, int smallest)
{
    int count = 0;
    const char* end = value.data() + value.size();
    const auto [parsed_end, error] = std::from_chars(value.data(), end, count);

    if (error != std::errc{} || parsed_end != end || count < smallest)
        throw invalid_value(name);

    return count;
}

/// @brief the refusal of a value that cannot be read
/// @param name the variable
/// @return the exception to throw
static std::runtime_error invalid_value(const char* name)
{
    return std::runtime_error(std::string("invalid ") + name + " in environment");
}

} // namespace utils::env
