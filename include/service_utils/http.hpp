#pragma once

#include "log.hpp"
#include "stop.hpp"

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <concepts>
#include <cstddef>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

/// cpr requests that abort within about a second of a stop, since curl polls the progress callback that often
namespace utils::http
{

/// the process stop that aborts a request in flight: any stop, only a forced one, or none
enum class AbortAt
{
    Graceful,
    Forced,
    Never
};

/// @brief a progress callback that tells curl to abort its transfer once the process stop gets that far
/// @param abort_at the stop that aborts
/// @return the callback, for a request's options or a session
cpr::ProgressCallback abort_on_stop(AbortAt abort_at = AbortAt::Forced);

/// @brief give a session the abort callback; set it again whenever the session is replaced
/// @param session the session to watch
/// @param abort_at the stop that aborts
void abort_on_stop(cpr::Session& session, AbortAt abort_at = AbortAt::Forced);

/// where a request's failure is logged: the log source, message and extra fields
/// only a request a stop aborted goes unlogged
struct Failure
{
    std::string_view src;
    std::string_view msg;
    nlohmann::json fields = {};
};

/// whether the last of the request's arguments is a Failure
template <typename... Ts>
concept EndsWithFailure = sizeof...(Ts) > 0 && std::same_as<std::remove_cvref_t<std::tuple_element_t<sizeof...(Ts) - 1, std::tuple<Ts...>>>, Failure>;

template <typename Send, typename... Ts>
std::optional<cpr::Response> answer_200(Send send, Ts&&... ts);

/// @brief cpr::Get that a stop aborts
/// @param abort_at the stop that aborts
/// @param ts the request's options, as cpr::Get takes them, then optionally the Failure a non-200 answer is logged under
/// @return the cpr::Response, a cpr error when aborted; with a Failure a std::optional<cpr::Response> that holds only a 200
template <typename... Ts>
auto get(AbortAt abort_at, Ts&&... ts)
{
    auto send = [abort_at](auto&&... options) { return cpr::Get(std::forward<decltype(options)>(options)..., abort_on_stop(abort_at)); };

    if constexpr (EndsWithFailure<Ts...>)
        return answer_200(send, std::forward<Ts>(ts)...);
    else
        return send(std::forward<Ts>(ts)...);
}

/// @brief cpr::Get that a forced stop aborts
/// @param ts the request's options, as cpr::Get takes them, then optionally the Failure a non-200 answer is logged under
/// @return the cpr::Response, a cpr error when aborted; with a Failure a std::optional<cpr::Response> that holds only a 200
template <typename... Ts>
auto get(Ts&&... ts)
{
    return get(AbortAt::Forced, std::forward<Ts>(ts)...);
}

/// @brief cpr::Post that a stop aborts
/// @param abort_at the stop that aborts
/// @param ts the request's options, as cpr::Post takes them, then optionally the Failure a non-200 answer is logged under
/// @return the cpr::Response, a cpr error when aborted; with a Failure a std::optional<cpr::Response> that holds only a 200
template <typename... Ts>
auto post(AbortAt abort_at, Ts&&... ts)
{
    auto send = [abort_at](auto&&... options) { return cpr::Post(std::forward<decltype(options)>(options)..., abort_on_stop(abort_at)); };

    if constexpr (EndsWithFailure<Ts...>)
        return answer_200(send, std::forward<Ts>(ts)...);
    else
        return send(std::forward<Ts>(ts)...);
}

/// @brief cpr::Post that a forced stop aborts
/// @param ts the request's options, as cpr::Post takes them, then optionally the Failure a non-200 answer is logged under
/// @return the cpr::Response, a cpr error when aborted; with a Failure a std::optional<cpr::Response> that holds only a 200
template <typename... Ts>
auto post(Ts&&... ts)
{
    return post(AbortAt::Forced, std::forward<Ts>(ts)...);
}

/// @brief POST a body that is already serialized json
/// @param abort_at the stop that aborts
/// @param serialized_body the json text, sent as it is
/// @param options the request's other options, as cpr::Post takes them, with no Header and no Failure among them
/// @return the response, a cpr error when aborted
template <typename... Ts>
cpr::Response post_json(AbortAt abort_at, std::string serialized_body, Ts&&... options)
{
    return post(
        abort_at,
        std::forward<Ts>(options)...,
        cpr::Body{std::move(serialized_body)},
        cpr::Header{{"Content-Type", "application/json"}}
    );
}

/// @brief POST a body that is already serialized json over a session, aborting as the session's own callback says
/// @param session the session, whose other headers stay
/// @param serialized_body the json text, sent as it is
/// @return the response, a cpr error when aborted
cpr::Response post_json(cpr::Session& session, std::string serialized_body);

/// @brief the json of a 200, never throwing
/// @param response the answer to read
/// @return the parsed body, null on any other status or an unreadable body
nlohmann::json json_200(const cpr::Response& response);

/// the tags of an answer, sent back so the server can say nothing changed; empty when it gave none
struct Validators
{
    std::string etag;
    std::string last_modified;
};

/// the tags a conditional fetch sends and compares
enum class Check
{
    ETag,
    LastModified,
    Both
};

/// how a conditional fetch ended: a new 200, nothing new, or any other answer
enum class FetchOutcome
{
    Changed,
    Unchanged,
    Failed
};

/// a conditional fetch's answer and the tags to send with the next one
struct ConditionalFetch
{
    FetchOutcome outcome;
    cpr::Response response;
    Validators validators;
};

namespace detail
{

/// @brief add the conditional headers for the tags at hand
/// @param headers the request's own headers
/// @param last the tags of the last answer
/// @param check the tags to send
/// @return the headers with If-None-Match and If-Modified-Since where they apply
cpr::Header conditional_headers(cpr::Header headers, const Validators& last, Check check);

/// @brief tell a new answer from an old or failed one
/// @param response the answer
/// @param last the tags of the last answer
/// @param check the tags to compare
/// @param same_tag_is_unchanged whether a 200 with the last tag counts as Unchanged
/// @return the outcome, the answer and the tags to keep
ConditionalFetch judge_answer(cpr::Response response, const Validators& last, Check check, bool same_tag_is_unchanged);

} // namespace detail

/// @brief GET that asks for the body only when it changed; logs nothing, and a forced stop aborts it
/// @param last the tags of the last answer, empty for a first fetch
/// @param check the tags to send and compare
/// @param same_tag_is_unchanged whether a 200 with the last tag counts as Unchanged
/// @param headers the request's own headers
/// @param options the request's other options, as cpr::Get takes them, with no Header and no Failure among them
/// @return the outcome, the answer and the tags for the next fetch, which stay `last` unless Changed
template <typename... Ts>
ConditionalFetch fetch_if_changed(const Validators& last, Check check, bool same_tag_is_unchanged, cpr::Header headers, Ts&&... options)
{
    return detail::judge_answer(
        get(AbortAt::Forced, std::forward<Ts>(options)..., detail::conditional_headers(std::move(headers), last, check)),
        last,
        check,
        same_tag_is_unchanged
    );
}

/// @brief call until it answers, making no further call once a stop was asked for
/// @param call answers an optional, empty when it should be tried again
/// @param next_try answers the sys_time of the next try, asked after each empty answer
/// @param token the caller's own stop, beside the process stop
/// @return the answer, empty only when a stop ended the tries
template <typename Call, typename NextTry>
std::invoke_result_t<Call> retry_until_answered(Call call, NextTry next_try, std::stop_token token = {})
{
    while (!stop::requested() && !token.stop_requested())
    {
        if (std::invoke_result_t<Call> answer = call())
            return answer;

        stop::waitFor(token, next_try() - std::chrono::system_clock::now());
    }

    return std::nullopt;
}

/// @brief send a request without its trailing Failure and answer only a 200
/// @param send the cpr call, given every option but the last
/// @param ts the request's options, then the Failure
/// @return the response on a 200, nullopt otherwise
template <typename Send, typename... Ts>
std::optional<cpr::Response> answer_200(Send send, Ts&&... ts)
{
    auto args = std::forward_as_tuple(std::forward<Ts>(ts)...);
    auto&& failure = std::get<sizeof...(Ts) - 1>(args);

    cpr::Response res = [&]<std::size_t... Is>(std::index_sequence<Is...>) {
        return send(std::get<Is>(std::move(args))...);
    }(std::make_index_sequence<sizeof...(Ts) - 1>{});

    if (res.status_code != 200)
    {
        if (res.error.code != cpr::ErrorCode::REQUEST_CANCELLED)
            log::failure(failure.src, failure.msg, res, std::move(failure.fields));

        return std::nullopt;
    }

    return res;
}

} // namespace utils::http
