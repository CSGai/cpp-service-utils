#include "Aggregate.hpp"

#include "http.hpp"
#include "json.hpp"
#include "log.hpp"
#include "stop.hpp"

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <ranges>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace utils::aggregate
{

static std::string serialize_round(std::vector<nlohmann::json> round);
static PostResult post_body(std::stop_token token, const std::string& body, size_t items, const std::string& endpoint, bool quiet, const SenderSettings& settings);

Queue::Queue(QueueSettings settings)
    : settings_(settings)
{
}

void Queue::expect(const std::string& id, int interval)
{
    std::lock_guard<std::mutex> lk(mutex_);
    sources_.emplace(id, Source{interval});
}

void Queue::push(nlohmann::json payload)
{
    std::lock_guard<std::mutex> lk(mutex_);

    if (items_.size() >= settings_.max_items)
    {
        items_.pop_front();
        log::warn("queue", "queue full, oldest item dropped", {{"max_items", settings_.max_items}});
    }

    items_.push_back(std::move(payload));
}

void Queue::done(const std::string& id)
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

void Queue::unregister(const std::string& id)
{
    {
        std::lock_guard<std::mutex> lk(mutex_);
        sources_.erase(id);
    }

    cv_.notify_one();
}

std::vector<nlohmann::json> Queue::wait_round(std::stop_token st)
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

Sender::Sender(std::string endpoint, SenderSettings settings)
    : settings_(settings), routed_by_type_(false)
{
    outboxes_[""].endpoint = std::move(endpoint);
}

Sender::Sender(Routes routes, SenderSettings settings)
    : settings_(settings), routed_by_type_(true)
{
    for (auto& [type, endpoint] : routes)
        outboxes_[type].endpoint = std::move(endpoint);
}

void Sender::run(std::stop_token token, Queue& queue)
{
    while (!token.stop_requested())
        post_next_round(token, queue);

    post_next_round(token, queue);
}

bool post_round(std::stop_token token, std::vector<nlohmann::json> round, const std::string& endpoint, const SenderSettings& settings)
{
    if (round.empty())
        return true;

    const size_t items = round.size();
    return post_body(token, serialize_round(std::move(round)), items, endpoint, false, settings).outcome != PostOutcome::Failed;
}

PostResult post_round_once(std::stop_token token, std::vector<nlohmann::json> round, const std::string& endpoint)
{
    if (round.empty())
        return {PostOutcome::Posted};

    const size_t items = round.size();
    return post_body(token, serialize_round(std::move(round)), items, endpoint, true, SenderSettings{1, std::chrono::seconds{0}});
}

/// @brief wait for a round, then post it and every older one still kept
/// @param token ends the wait and cuts the retries short
/// @param queue where the round comes from
void Sender::post_next_round(std::stop_token token, Queue& queue)
{
    file_round(queue.wait_round(token));

    for (auto& [type, outbox] : outboxes_)
        post_kept_rounds(token, outbox);
}

/// @brief put a round in the outbox, or the outboxes, it is posted from
/// @param round the payloads
void Sender::file_round(std::vector<nlohmann::json> round)
{
    if (routed_by_type_)
        file_by_type(std::move(round));
    else
        keep_round(outboxes_.at(""), std::move(round));
}

/// @brief split a round by its items' "type", each group into its own outbox
/// @param round the payloads; one of a type without a route is dropped
void Sender::file_by_type(std::vector<nlohmann::json> round)
{
    std::unordered_map<std::string, std::vector<nlohmann::json>> groups;

    for (nlohmann::json& item : round)
    {
        const std::string type = json::stringOr(item, "type", "");

        if (!outboxes_.contains(type))
        {
            log::warn("sender", "unknown payload type dropped", {{"type", type}});
            continue;
        }

        groups[type].push_back(std::move(item));
    }

    for (auto& [type, items] : groups)
        keep_round(outboxes_.at(type), std::move(items));
}

/// @brief add a round to the back of an outbox, dropping its oldest while it is over the cap
/// @param outbox where the round goes
/// @param round the payloads; an empty round is ignored
void Sender::keep_round(Outbox& outbox, std::vector<nlohmann::json> round)
{
    if (round.empty())
        return;

    const size_t items = round.size();
    outbox.kept_rounds.push_back({serialize_round(std::move(round)), items});

    while (!outbox.kept_rounds.empty() && kept_bytes(outbox) > settings_.max_kept_bytes)
    {
        const size_t dropped_items = outbox.kept_rounds.front().items;
        outbox.kept_rounds.pop_front();

        log::error("sender", "kept round dropped", {{"items", dropped_items}, {"kept", outbox.kept_rounds.size()}, {"url", outbox.endpoint}});
    }
}

/// @brief post an outbox's rounds, oldest first, stopping at the first that gets no answer
/// @param token cuts the retries short
/// @param outbox the rounds waiting to post; a posted or refused one is removed
void Sender::post_kept_rounds(std::stop_token token, Outbox& outbox)
{
    std::deque<KeptRound>& kept_rounds = outbox.kept_rounds;

    // the receiver keeps the last write, so the newest round goes last
    while (!kept_rounds.empty() &&
           post_body(token, kept_rounds.front().body, kept_rounds.front().items, outbox.endpoint, false, settings_).outcome != PostOutcome::Failed)
        kept_rounds.pop_front();

    if (kept_rounds.empty())
        return;

    size_t kept_items = 0;
    for (const KeptRound& round : kept_rounds)
        kept_items += round.items;

    log::warn("sender", "rounds kept for another post", {{"kept", kept_rounds.size()}, {"items", kept_items}, {"url", outbox.endpoint}});
}

/// @brief total serialized size of an outbox's rounds
/// @param outbox the rounds waiting to post
/// @return the summed body sizes in bytes
size_t Sender::kept_bytes(const Outbox& outbox)
{
    size_t bytes = 0;
    for (const KeptRound& round : outbox.kept_rounds)
        bytes += round.body.size();

    return bytes;
}

/// @brief serialize one round as a JSON array body
/// @param round the payloads, moved into the array
/// @return the dumped array
static std::string serialize_round(std::vector<nlohmann::json> round)
{
    nlohmann::json body = nlohmann::json::array();
    for (nlohmann::json& payload : round)
        body.push_back(std::move(payload));

    return body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

/// @brief POST a serialized round, retrying a 5xx or no answer
/// @param token cuts the retries short, as the process stop does
/// @param body the serialized round
/// @param items how many payloads the body holds, for the logs
/// @param endpoint the url to post to
/// @param quiet whether the post writes no lines at all, leaving the outcome to the caller
/// @param settings the most tries and the wait between them
/// @return Posted on a 2xx, Refused on a 4xx, Failed when the round is still owed: no answer within the tries, or a stop
static PostResult post_body(std::stop_token token, const std::string& body, size_t items, const std::string& endpoint, bool quiet, const SenderSettings& settings)
{
    for (int attempt = 1; attempt <= settings.tries; ++attempt)
    {
        const cpr::Response res = http::post(cpr::Url{endpoint}, cpr::Header{{"Content-Type", "application/json"}}, cpr::Body{body}, cpr::Timeout{30000});

        if (res.status_code >= 200 && res.status_code < 300)
        {
            if (!quiet)
                log::info("sender", "round posted", {{"items", items}, {"url", endpoint}, {"attempt", attempt}});

            return {PostOutcome::Posted};
        }

        if (!quiet && res.error.code != cpr::ErrorCode::REQUEST_CANCELLED)
            log::failure(
                "sender",
                "post failed",
                res,
                {{"url", endpoint}, {"attempt", attempt}, {"max_attempts", settings.tries}, {"items", items}}
            );

        // a bad body stays bad, so another post would only be refused again
        if (res.status_code >= 400 && res.status_code < 500)
        {
            if (!quiet)
                log::error("sender", "round refused", {{"items", items}, {"url", endpoint}, {"status", res.status_code}});

            return {PostOutcome::Refused, res.status_code, res.error.message};
        }

        if (attempt == settings.tries || !stop::waitFor(token, settings.retry_wait))
            return {PostOutcome::Failed, res.status_code, res.error.message};
    }

    return {PostOutcome::Failed};
}

} // namespace utils::aggregate
