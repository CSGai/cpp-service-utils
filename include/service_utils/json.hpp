#pragma once

#include <nlohmann/json.hpp>

#include <string>

/// typed looks at one key; on an item that is no object, null and arrays included, every key reads as missing
namespace utils::json
{

/// @brief whether the item holds a string under the key
/// @param item the json to look in
/// @param key the key
/// @return false when missing or of another type
bool hasString(const nlohmann::json& item, const char* key);

/// @brief whether the item holds a whole number under the key
/// @param item the json to look in
/// @param key the key
/// @return false when missing or of another type
bool hasInteger(const nlohmann::json& item, const char* key);

/// @brief whether the item holds any number under the key
/// @param item the json to look in
/// @param key the key
/// @return false when missing or of another type
bool hasNumber(const nlohmann::json& item, const char* key);

/// @brief whether the item holds true or false under the key
/// @param item the json to look in
/// @param key the key
/// @return false when missing or of another type
bool hasBool(const nlohmann::json& item, const char* key);

/// @brief the string under the key
/// @param item the json to look in
/// @param key the key
/// @param fallback the answer when the key is missing or of another type
/// @return the string or the fallback
std::string stringOr(const nlohmann::json& item, const char* key, const std::string& fallback);

} // namespace utils::json
