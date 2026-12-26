#pragma once

#include "log.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <iterator>
#include <limits>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace utils::aggregate
{

/// the bounds of a Queue
struct QueueSettings
{
    /// how long a round waits on a collector that never reports; nullopt waits until it does
    std::optional<std::chrono::minutes> round_deadline = std::chrono::minutes{10};

    /// drop the oldest item once the queue outgrows this, bounding memory while the sender sits in a post's retries
    size_t max_items = 2000;
};

/// thread-safe MPSC queue with a tick barrier: collectors push payloads and report done each run;
/// the sender drains one round per tick once every collector due has reported or the round deadline passed
class Queue
{
public:
    /// @brief an empty queue that no collector is registered with yet
    /// @param settings its bounds
    explicit Queue(QueueSettings settings = {})
        : settings_(settings)
    {
    }

    /// register a collector and its run interval in minutes; interval 0 gates the first round only
    void expect(const std::string& id, int interval)
    {
        std::lock_guard<std::mutex> lk(mutex_);
        sources_.emplace(id, Source{interval});
    }

    /// @brief queue one item for the next round, dropping the oldest when the queue is full
    /// @param payload the item
    void push(nlohmann::json payload)
    {
        std::lock_guard<std::mutex> lk(mutex_);

        if (items_.size() >= settings_.max_items)
        {
            items_.pop_front();
            log::warn("queue", "queue full, oldest item dropped", {{"max_items", settings_.max_items}});
        }

        items_.push_back(std::move(payload));
    }

    /// mark the collector's current run finished, with or without data
    void done(const std::string& id)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);

            auto it = sources_.find(id);
            if (it == sources_.end())
            {
                log::warn("queue", "done for unregistered source", {{"source", id}});
                return;
            }

            it->second.reported = true;
        }

        cv_.notify_one();
    }

    /// drop a collector so no barrier waits on it; an unknown id is ignored
    void unregister(const std::string& id)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            sources_.erase(id);
        }

        cv_.notify_one();
    }

    /// wait until every collector due at the current tick reports (or stop, or the round deadline), then drain;
    /// a late one-shot collector stops gating and a late recurring one moves to its next tick
    std::vector<nlohmann::json> wait_round(std::stop_token st)
    {
        std::unique_lock<std::mutex> lk(mutex_);

        int tick = std::numeric_limits<int>::max();
        for (const Source& src : std::views::values(sources_))
            tick = std::min(tick, src.next_due);

        const auto due_sources_reported = [&] {
            if (sources_.empty())
                return false;

            for (const Source& src : std::views::values(sources_))
                if (src.next_due == tick && !src.reported)
                    return false;

            return true;
        };

        const bool all_reported = settings_.round_deadline
                                      ? cv_.wait_until(lk, st, std::chrono::steady_clock::now() + *settings_.round_deadline, due_sources_reported)
                                      : cv_.wait(lk, st, due_sources_reported);

        if (!all_reported && !st.stop_requested())
        {
            nlohmann::json late = nlohmann::json::array();
            for (const auto& [id, src] : sources_)
                if (src.next_due == tick && !src.reported)
                    late.push_back(id);

            log::warn("queue", "round deadline passed", {{"late", late}});
        }

        for (auto it = sources_.begin(); it != sources_.end();)
        {
            Source& src = it->second;

            if (src.next_due == tick)
            {
                if (src.interval == 0)
                {
                    it = sources_.erase(it);
                    continue;
                }

                src.reported = false;
                src.next_due += src.interval;
            }

            ++it;
        }

        std::vector<nlohmann::json> round(std::make_move_iterator(items_.begin()), std::make_move_iterator(items_.end()));
        items_.clear();

        return round;
    }

private:
    struct Source
    {
        int interval;
        int next_due = 0;
        bool reported = false;
    };

    QueueSettings settings_;
    std::mutex mutex_;
    std::condition_variable_any cv_;
    std::deque<nlohmann::json> items_;
    std::unordered_map<std::string, Source> sources_;
};

/// payload type -> the url its items are posted to
using Routes = std::unordered_map<std::string, std::string>;

/// how rounds are posted and kept
struct SenderSettings
{
    /// the most tries a round gets per post
    int tries;

    /// the wait between those tries
    std::chrono::seconds retry_wait;

    /// the most serialized bytes kept for another post, for each route on its own; past it the oldest rounds are dropped
    size_t max_kept_bytes = 64 * 1024 * 1024;
};

/// posts a queue's rounds, keeping a round that got no answer to post again ahead of newer ones
class Sender
{
public:
    /// @brief a sender that posts every round whole
    /// @param endpoint the url to post to
    /// @param settings the tries and what is kept between them
    Sender(std::string endpoint, SenderSettings settings);

    /// @brief a sender that splits a round by its items' "type"; an item of a type without a route is dropped
    /// @param routes the url for each type
    /// @param settings the tries and what is kept between them, per route
    Sender(Routes routes, SenderSettings settings);

    /// @brief post each round until the token stops, then one last round; the process stop alone does not end it
    /// @param token ends the loop
    /// @param queue the rounds to post
    void run(std::stop_token token, Queue& queue);

private:
    // a round nothing has answered yet, serialized once
    struct KeptRound
    {
        std::string body;
        size_t items;
    };

    struct Outbox
    {
        std::string endpoint;
        std::deque<KeptRound> kept_rounds;
    };

    void post_next_round(std::stop_token token, Queue& queue);
    void file_round(std::vector<nlohmann::json> round);
    void file_by_type(std::vector<nlohmann::json> round);
    void keep_round(Outbox& outbox, std::vector<nlohmann::json> round);
    void post_kept_rounds(std::stop_token token, Outbox& outbox);
    static size_t kept_bytes(const Outbox& outbox);

    SenderSettings settings_;
    bool routed_by_type_;

    // one per payload type, or a single one under ""
    std::unordered_map<std::string, Outbox> outboxes_;
};

/// how a post ended: a 2xx, a 4xx the receiver refused, or no answer
enum class PostOutcome
{
    Posted,
    Refused,
    Failed
};

/// the outcome of a post, with the status and cpr error of the failing try
struct PostResult
{
    PostOutcome outcome;
    long status = 0;
    std::string error;
};

/// @brief POST one round as a JSON array, retrying a 5xx or no answer; a 4xx is logged and never retried
/// @param token cuts the retries short, as the process stop does
/// @param round the payloads to post
/// @param endpoint the url to post to
/// @param settings the tries and the wait between them
/// @return false when the round is still owed: no 2xx or 4xx within the tries, or a stop
bool post_round(std::stop_token token, std::vector<nlohmann::json> round, const std::string& endpoint, const SenderSettings& settings);

/// @brief POST one round once and write no lines, so the caller reports a failure streak itself
/// @param token the caller's stop
/// @param round the payloads to post
/// @param endpoint the url to post to
/// @return the outcome, with the status and error of a refused or failed post
PostResult post_round_once(std::stop_token token, std::vector<nlohmann::json> round, const std::string& endpoint);

} // namespace utils::aggregate
