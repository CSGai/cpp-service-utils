#pragma once

#include <optional>
#include <string>

/// typed reads of environment variables; a blank value counts as missing.
/// a refusal throws std::runtime_error, "missing <name> in environment" or "invalid <name> in environment"
namespace utils::env
{

/// @brief read a variable; never throws a refusal
/// @param name the variable
/// @return its text, nullopt when missing
std::optional<std::string> read(const char* name);

/// @brief read a variable that has a default; never throws a refusal
/// @param name the variable
/// @param fallback the answer when missing
/// @return its text or the fallback
std::string read_or_default(const char* name, const std::string& fallback);

/// @brief read a required variable; throws when missing
/// @param name the variable
/// @return its text
std::string read_or_refuse(const char* name);

/// @brief read a whole number that has a default; throws when it is not one or is below smallest
/// @param name the variable
/// @param fallback the answer when missing, not checked against smallest
/// @param smallest the lowest number taken
/// @return the number or the fallback
int count_or_default(const char* name, int fallback, int smallest = 0);

/// @brief read a required whole number; throws when missing, not a whole number or below smallest
/// @param name the variable
/// @param smallest the lowest number taken
/// @return the number
int count_or_refuse(const char* name, int smallest = 0);

/// @brief read true or false in any case; throws on any other text
/// @param name the variable
/// @param fallback the answer when missing
/// @return the flag or the fallback
bool flag_or_default(const char* name, bool fallback);

} // namespace utils::env
