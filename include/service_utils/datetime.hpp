#pragma once

#include <chrono>
#include <ctime>
#include <optional>
#include <string>

namespace utils::datetime
{

/// @brief format epoch seconds as a UTC string
/// @param epoch the instant
/// @param fmt strftime syntax
/// @return the text
std::string fmt_utc(time_t epoch, const char* fmt = "%Y-%m-%d %H:%M");

/// @brief read an rfc3339 or rfc822 stamp, never throwing; an unknown or missing zone reads as UTC
/// @param stamp the text, e.g. "2026-12-26T09:30:00-05:00" or "Sat, 26 Dec 2026 14:30 GMT"
/// @return the instant without its fraction of a second, nullopt when empty or malformed
std::optional<std::chrono::sys_seconds> parseStamp(const std::string& stamp);

/// @brief convert a std::tm, read as UTC, to epoch seconds
/// @param t the calendar time, normalized in place
/// @return the epoch seconds
time_t to_utc(std::tm& t);

/// @brief whole days from today to a calendar date
/// @param year full year, e.g. 2026
/// @param month 1-12
/// @param day day of the month
/// @param today UTC midnight of the current day
/// @return the day count, negative for a past date
int days_until(int year, int month, int day, time_t today);

/// @brief UTC midnight of the current day
/// @return that instant, in epoch seconds
time_t today_utc();

/// @brief the current year in UTC
/// @return the full year, e.g. 2026
int current_year();

/// New York's clock at one instant
struct NewYorkTime
{
    /// @brief read the New York clock at an instant, daylight saving included, whatever the machine's TZ
    /// @param epoch the instant, in epoch seconds
    explicit NewYorkTime(time_t epoch);

    // "YYYY-MM-DD"
    std::string date;
    int minute_of_day;

    // 0 is Sunday
    int weekday;
};

/// @brief the first instant after `after` at which New York's clock reads hour:minute
/// @param after the instant to search from
/// @param hour New York hour of day
/// @param minute New York minute of the hour
/// @return that instant, in epoch seconds
time_t next_new_york_time(time_t after, int hour, int minute);

/// @brief the current time
/// @return the time, cut to whole seconds
std::chrono::sys_seconds now();

/// @brief the next time the clock reads offset past a whole minute
/// @param offset how far past the minute, under a minute
/// @return a time after now
std::chrono::sys_seconds nextMinuteMark(std::chrono::seconds offset);

/// @brief midnight UTC of the day holding now
/// @param now the instant
/// @return that midnight
std::chrono::sys_days startOfToday(std::chrono::sys_seconds now);

/// @brief midnight UTC of the day after now
/// @param now the instant
/// @return that midnight
std::chrono::sys_days startOfTomorrow(std::chrono::sys_seconds now);

/// @brief midnight UTC on the 1st of now's month
/// @param now the instant
/// @return that midnight
std::chrono::sys_days firstOfThisMonth(std::chrono::sys_seconds now);

/// @brief midnight UTC on the 1st of the month after now's
/// @param now the instant
/// @return that midnight
std::chrono::sys_days firstOfNextMonth(std::chrono::sys_seconds now);

/// @brief how far a stamp lies outside a time range
/// @param stamp the instant
/// @param from the start of the range
/// @param to the end of the range
/// @return 0 within [from, to], otherwise the distance to the nearer end
std::chrono::seconds secondsOutside(std::chrono::sys_seconds stamp, std::chrono::sys_seconds from, std::chrono::sys_seconds to);

} // namespace utils::datetime
