#include "http.hpp"

#include "stop.hpp"

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

#include <string>
#include <utility>

namespace utils::http
{

static std::string header_or_empty(const cpr::Response& response, const std::string& name);

cpr::ProgressCallback abort_on_stop(AbortAt abort_at)
{
    // true lets the transfer go on
    return cpr::ProgressCallback{[abort_at](auto...) {
        switch (abort_at)
        {
        case AbortAt::Graceful:
            return !stop::requested();
        case AbortAt::Forced:
            return !stop::forced();
        case AbortAt::Never:
            return true;
        }

        return true;
    }};
}

void abort_on_stop(cpr::Session& session, AbortAt abort_at)
{
    session.SetProgressCallback(abort_on_stop(abort_at));
}

cpr::Response post_json(cpr::Session& session, std::string serialized_body)
{
    session.UpdateHeader(cpr::Header{{"Content-Type", "application/json"}});
    session.SetBody(cpr::Body{std::move(serialized_body)});

    return session.Post();
}

nlohmann::json json_200(const cpr::Response& response)
{
    if (response.status_code != 200)
        return nullptr;

    nlohmann::json body = nlohmann::json::parse(response.text, nullptr, false);
    if (body.is_discarded())
        return nullptr;

    return body;
}

namespace detail
{

cpr::Header conditional_headers(cpr::Header headers, const Validators& last, Check check)
{
    if (check != Check::LastModified && !last.etag.empty())
        headers["If-None-Match"] = last.etag;

    if (check != Check::ETag && !last.last_modified.empty())
        headers["If-Modified-Since"] = last.last_modified;

    return headers;
}

ConditionalFetch judge_answer(cpr::Response response, const Validators& last, Check check, bool same_tag_is_unchanged)
{
    if (response.status_code == 304)
        return {FetchOutcome::Unchanged, std::move(response), last};

    if (response.status_code != 200)
        return {FetchOutcome::Failed, std::move(response), last};

    const std::string etag = header_or_empty(response, "ETag");
    const std::string last_modified = header_or_empty(response, "Last-Modified");

    // the date only counts when there is no etag to compare
    bool same_tag = false;
    if (check != Check::LastModified && !etag.empty())
        same_tag = etag == last.etag;
    else if (check != Check::ETag && !last_modified.empty())
        same_tag = last_modified == last.last_modified;

    if (same_tag && same_tag_is_unchanged)
        return {FetchOutcome::Unchanged, std::move(response), last};

    // a tag the answer leaves out keeps its last value
    Validators validators{
        etag.empty() ? last.etag : etag,
        last_modified.empty() ? last.last_modified : last_modified
    };

    return {FetchOutcome::Changed, std::move(response), std::move(validators)};
}

} // namespace detail

/// @brief one header of an answer
/// @param response the answer
/// @param name the header, in any case
/// @return its value, empty when the answer does not carry it
static std::string header_or_empty(const cpr::Response& response, const std::string& name)
{
    const auto header = response.header.find(name);

    return header == response.header.end() ? "" : header->second;
}

} // namespace utils::http
