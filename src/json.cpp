#include "json.hpp"

#include <nlohmann/json.hpp>

#include <string>

namespace utils::json
{

bool hasString(const nlohmann::json& item, const char* key)
{
    return item.contains(key) && item[key].is_string();
}

bool hasInteger(const nlohmann::json& item, const char* key)
{
    return item.contains(key) && item[key].is_number_integer();
}

bool hasNumber(const nlohmann::json& item, const char* key)
{
    return item.contains(key) && item[key].is_number();
}

bool hasBool(const nlohmann::json& item, const char* key)
{
    return item.contains(key) && item[key].is_boolean();
}

std::string stringOr(const nlohmann::json& item, const char* key, const std::string& fallback)
{
    return hasString(item, key) ? item[key].get<std::string>() : fallback;
}

} // namespace utils::json
