#pragma once

#include <chrono>
#include <functional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace utils
{

/// runs tasks on their own threads: on an interval, once a day, or for as long as the scheduler lives
class Scheduler
{
public:
    /// @brief a scheduler without tasks
    /// @param minute_mark_offset how far past the minute interval tasks run, under a minute
    explicit Scheduler(std::chrono::seconds minute_mark_offset = std::chrono::seconds{10});

    ~Scheduler();

    /// add interval task -> callback function, interval in minutes
    void add_task(std::function<void()> callback, int interval);

    /// add static task -> callback function, runs once and returns when its token stops
    void add_task(std::function<void(std::stop_token)> callback);

    /// add daily task -> callback function, local time of day (hour, minute)
    void add_task(std::function<void()> callback, int hour, int minute);

    /// spawns threads for each task which sleep based on interval between activations
    void start();

    /// raises stop flag for every thread in scheduler scope in order, once
    void stop();

    /// lists registered chron tasks by interval, daily tasks by time, plus the static task count
    void print_tasks() const;

private:
    struct Task
    {
        std::function<void()> func;
        std::chrono::steady_clock::duration interval;
    };

    struct DailyTask
    {
        std::function<void()> func;
        int hour;
        int minute;
    };

    static std::string describe(const Task& task);
    static std::string describe(const DailyTask& task);
    void sort_tasks();

    std::vector<Task> chron_tasks;
    std::vector<DailyTask> daily_tasks;
    std::vector<std::function<void(std::stop_token)>> static_tasks;
    std::chrono::seconds minute_mark_offset_;
    std::vector<std::jthread> threads_;
};

} // namespace utils
