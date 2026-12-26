#include "datetime.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <optional>
#include <sstream>
#include <string>

namespace utils::datetime
{

static std::optional<std::chrono::sys_seconds> read_stamp(const std::string& text, const char* format);
static std::chrono::minutes zone_offset(std::string zone);
static long new_york_offset_seconds(time_t epoch);

std::string fmt_utc(time_t epoch, const char* fmt)
{
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &epoch);
#else
    gmtime_r(&epoch, &tm);
#endif

    char buf[64];
    std::strftime(buf, sizeof(buf), fmt, &tm);

    return buf;
}

std::optional<std::chrono::sys_seconds> parseStamp(const std::string& stamp)
{
    // rfc3339 has a dash after its year
    if (stamp.size() > 4 && stamp[4] == '-')
        return read_stamp(stamp, "%FT%T");

    // rfc822 may open with a day name and leave out the seconds
    const std::string date = stamp.substr(stamp.find(',') + 1);
    const std::optional<std::chrono::sys_seconds> with_seconds = read_stamp(date, " %d %b %Y %T");

    return with_seconds ? with_seconds : read_stamp(date, " %d %b %Y %H:%M");
}

time_t to_utc(std::tm& t)
{
#if defined(_WIN32)
    return _mkgmtime(&t);
#else
    return timegm(&t);
#endif
}

int days_until(int year, int month, int day, time_t today)
{
    std::tm t{};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;

    return (int)((to_utc(t) - today) / 86400);
}

// system_clock is unix time in C++20, so flooring to days lands on UTC midnight
time_t today_utc()
{
    using namespace std::chrono;
    return system_clock::to_time_t(floor<days>(system_clock::now()));
}

int current_year()
{
    using namespace std::chrono;
    return (int)year_month_day{floor<days>(system_clock::now())}.year();
}

NewYorkTime::NewYorkTime(time_t epoch)
{
    const time_t local = epoch - new_york_offset_seconds(epoch);
    const std::chrono::sys_seconds local_time{std::chrono::seconds{local}};
    const std::chrono::sys_days local_day = std::chrono::floor<std::chrono::days>(local_time);

    date = fmt_utc(local, "%Y-%m-%d");
    minute_of_day = (int)std::chrono::duration_cast<std::chrono::minutes>(local_time - local_day).count();
    weekday = (int)std::chrono::weekday{local_day}.c_encoding();
}

time_t next_new_york_time(time_t after, int hour, int minute)
{
    const time_t local_after = after - new_york_offset_seconds(after);
    const time_t local_day_start = local_after - local_after % 86400;

    for (int day = 0; day < 2; ++day)
    {
        const time_t local_target = local_day_start + (time_t)day * 86400 + hour * 3600 + minute * 60;

        // the offset is read at the target's own instant, which the offset at `after` only approximates
        const time_t target = local_target + new_york_offset_seconds(local_target + new_york_offset_seconds(after));

        if (target > after)
            return target;
    }

    return after + 86400;
}

std::chrono::sys_seconds now()
{
    return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
}

std::chrono::sys_seconds nextMinuteMark(std::chrono::seconds offset)
{
    using namespace std::chrono;

    sys_seconds current = now();
    sys_seconds mark = floor<minutes>(current) + offset;

    return mark > current ? mark : mark + minutes(1);
}

std::chrono::sys_days startOfToday(std::chrono::sys_seconds now)
{
    using namespace std::chrono;
    return floor<days>(now);
}

std::chrono::sys_days startOfTomorrow(std::chrono::sys_seconds now)
{
    using namespace std::chrono;
    return floor<days>(now) + days(1);
}

std::chrono::sys_days firstOfThisMonth(std::chrono::sys_seconds now)
{
    using namespace std::chrono;

    year_month_day today{floor<days>(now)};
    return sys_days{today.year() / today.month() / 1};
}

std::chrono::sys_days firstOfNextMonth(std::chrono::sys_seconds now)
{
    using namespace std::chrono;

    year_month_day today{floor<days>(now)};
    return sys_days{(today.year() / today.month() + months(1)) / 1};
}

std::chrono::seconds secondsOutside(std::chrono::sys_seconds stamp, std::chrono::sys_seconds from, std::chrono::sys_seconds to)
{
    if (stamp < from)
        return from - stamp;
    if (stamp > to)
        return stamp - to;

    return std::chrono::seconds(0);
}

/// @brief read a wall time and the zone after it
/// @param text the stamp
/// @param format the wall time's format, down to its last whole unit
/// @return the instant, nullopt when the text does not match the format
static std::optional<std::chrono::sys_seconds> read_stamp(const std::string& text, const char* format)
{
    std::istringstream in{text};
    std::chrono::sys_seconds wall_time{};
    in >> std::chrono::parse(format, wall_time);

    if (in.fail())
        return std::nullopt;

    // what is left is a fraction of a second, then the zone
    std::string zone;
    in >> zone;
    zone.erase(0, zone.find_first_not_of(".0123456789"));

    return wall_time - zone_offset(zone);
}

/// @brief how far a numeric zone is ahead of UTC
/// @param zone the zone, e.g. "+05:30" or "-0400"
/// @return the signed offset, 0 for a named, missing or malformed zone
static std::chrono::minutes zone_offset(std::string zone)
{
    std::erase(zone, ':');

    if (zone.size() != 5 || (zone[0] != '+' && zone[0] != '-') ||
        !std::all_of(zone.begin() + 1, zone.end(), [](unsigned char c) { return std::isdigit(c); }))
        return std::chrono::minutes{0};

    const int hours_and_minutes = std::stoi(zone.substr(1));
    const std::chrono::minutes offset = std::chrono::hours{hours_and_minutes / 100} + std::chrono::minutes{hours_and_minutes % 100};

    return zone[0] == '-' ? -offset : offset;
}

/// @brief how far New York's clock is behind UTC at an instant
/// @param epoch the instant
/// @return 18000 in standard time, 14400 in daylight time (second Sunday of March 02:00 to first Sunday of November 02:00)
static long new_york_offset_seconds(time_t epoch)
{
    using namespace std::chrono;

    const sys_seconds instant{seconds{epoch}};
    const year current_year = year_month_day{floor<days>(instant)}.year();

    const sys_seconds daylight_start = sys_days{current_year / March / Sunday[2]} + hours{7};
    const sys_seconds daylight_end = sys_days{current_year / November / Sunday[1]} + hours{6};

    return instant >= daylight_start && instant < daylight_end ? 14400 : 18000;
}

} // namespace utils::datetime
