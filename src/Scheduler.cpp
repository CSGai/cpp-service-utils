#include "Scheduler.hpp"

#include "log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <ctime>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace utils
{

static std::chrono::system_clock::time_point next_mark(std::chrono::steady_clock::duration interval, std::chrono::seconds offset);
static std::chrono::system_clock::time_point next_occurrence(int hour, int minute);

Scheduler::Scheduler(std::chrono::seconds minute_mark_offset)
    : minute_mark_offset_(minute_mark_offset)
{
}

Scheduler::~Scheduler()
{
    stop();
}

void Scheduler::add_task(std::function<void()> callback, int interval)
{
    chron_tasks.push_back({callback, std::chrono::minutes(interval)});
    utils::log::info("scheduler", "task added", {{"task", describe(chron_tasks.back())}});
}

void Scheduler::add_task(std::function<void(std::stop_token)> callback)
{
    static_tasks.push_back(callback);
    utils::log::info("scheduler", "task added", {{"task", "static task " + std::to_string(static_tasks.size() - 1)}});
}

void Scheduler::add_task(std::function<void()> callback, int hour, int minute)
{
    daily_tasks.push_back({callback, hour, minute});
    utils::log::info("scheduler", "task added", {{"task", describe(daily_tasks.back())}});
}

void Scheduler::start()
{
    sort_tasks();

    for (const auto& task : chron_tasks)
    {
        threads_.emplace_back([task, name = describe(task), offset = minute_mark_offset_](std::stop_token st) {
            utils::log::info("scheduler", "task started", {{"task", name}});

            std::mutex m;
            std::condition_variable_any cv;

            // the first run is now, every later one lands on the minute mark
            while (!st.stop_requested())
            {
                task.func();

                std::unique_lock<std::mutex> lk(m);
                cv.wait_until(lk, st, next_mark(task.interval, offset), [] { return false; });
            }

            utils::log::info("scheduler", "task stopped", {{"task", name}});
        });
    }

    for (const auto& task : daily_tasks)
    {
        threads_.emplace_back([task, name = describe(task)](std::stop_token st) {
            utils::log::info("scheduler", "task started", {{"task", name}});

            std::mutex m;
            std::condition_variable_any cv;

            while (!st.stop_requested())
            {
                task.func();

                std::unique_lock<std::mutex> lk(m);
                cv.wait_until(lk, st, next_occurrence(task.hour, task.minute), [] { return false; });
            }

            utils::log::info("scheduler", "task stopped", {{"task", name}});
        });
    }

    for (size_t i = 0; i < static_tasks.size(); ++i)
    {
        threads_.emplace_back([task = static_tasks[i], i](std::stop_token st) {
            utils::log::info("scheduler", "task started", {{"task", "static task " + std::to_string(i)}});
            task(st);
            utils::log::info("scheduler", "task stopped", {{"task", "static task " + std::to_string(i)}});
        });
    }
}

void Scheduler::stop()
{
    if (threads_.empty() || threads_.front().get_stop_token().stop_requested())
        return;

    utils::log::info("scheduler", "stopping tasks", {{"count", threads_.size()}});

    for (auto& t : threads_)
        t.request_stop();
}

void Scheduler::print_tasks() const
{
    for (const auto& task : chron_tasks)
        utils::log::info("scheduler", "task scheduled", {{"task", describe(task)}});

    for (const auto& task : daily_tasks)
        utils::log::info("scheduler", "task scheduled", {{"task", describe(task)}});

    utils::log::info("scheduler", "static tasks scheduled", {{"count", static_tasks.size()}});
}

std::string Scheduler::describe(const Task& task)
{
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(task.interval).count();
    return "chron task every " + std::to_string(minutes) + "m";
}

std::string Scheduler::describe(const DailyTask& task)
{
    return "daily task at " + std::to_string(task.hour) + ":" + (task.minute < 10 ? "0" : "") + std::to_string(task.minute);
}

void Scheduler::sort_tasks()
{
    std::sort(chron_tasks.begin(), chron_tasks.end(), [](const Task& a, const Task& b) { return a.interval < b.interval; });
}

/// @brief the last minute mark within one interval of now, read off the wall clock
/// @param interval the task's interval, whole minutes
/// @param offset how far past the minute the mark is
/// @return a time after now and no later than now plus the interval
static std::chrono::system_clock::time_point next_mark(std::chrono::steady_clock::duration interval, std::chrono::seconds offset)
{
    const auto now = std::chrono::system_clock::now();

    return std::chrono::floor<std::chrono::minutes>(now + interval - offset) + offset;
}

static std::chrono::system_clock::time_point next_occurrence(int hour, int minute)
{
    std::time_t now = std::time(nullptr);

    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif

    local.tm_hour = hour;
    local.tm_min = minute;
    local.tm_sec = 0;
    local.tm_isdst = -1;
    std::time_t target = std::mktime(&local);

    if (target <= now)
    {
        local.tm_mday += 1;
        local.tm_isdst = -1;
        target = std::mktime(&local);
    }

    return std::chrono::system_clock::from_time_t(target);
}

} // namespace utils
