#include "loopback_server.hpp"

#include <service_utils/http.hpp>
#include <service_utils/stop.hpp>

#include <cpr/cpr.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <future>
#include <mutex>
#include <string>
#include <thread>

using namespace std::chrono_literals;

TEST(Http, TheFirstSigtermAbortsGracefulRequestsTheSecondTheRestAndNeverFinishes)
{
    std::atomic<int> arrived{0};
    std::atomic<bool> released{false};
    LoopbackServer* running = nullptr;

    // every answer is held until the test releases it
    LoopbackServer server([&](const HttpRequest&) {
        ++arrived;

        while (!released && !running->closing())
            std::this_thread::sleep_for(20ms);

        return HttpReply{200, {}, "done"};
    });
    running = &server;

    utils::stop::install_handlers();

    const cpr::Url url{server.url("/slow")};

    std::future<cpr::Response> plain = std::async(std::launch::async, [url] {
        return utils::http::get(url, cpr::Timeout{30000});
    });
    std::future<cpr::Response> graceful = std::async(std::launch::async, [url] {
        return utils::http::get(utils::http::AbortAt::Graceful, url, cpr::Timeout{30000});
    });
    std::future<cpr::Response> never = std::async(std::launch::async, [url] {
        return utils::http::get(utils::http::AbortAt::Never, url, cpr::Timeout{30000});
    });

    for (int waited = 0; arrived < 3 && waited < 500; ++waited)
        std::this_thread::sleep_for(20ms);

    ASSERT_EQ(arrived, 3);


    std::raise(SIGTERM);

    EXPECT_EQ(utils::stop::level(), utils::stop::Level::Graceful);
    EXPECT_EQ(graceful.wait_for(10s), std::future_status::ready);
    EXPECT_EQ(plain.wait_for(2500ms), std::future_status::timeout);


    std::raise(SIGTERM);

    EXPECT_EQ(utils::stop::level(), utils::stop::Level::Forced);
    EXPECT_EQ(plain.wait_for(10s), std::future_status::ready);
    EXPECT_EQ(never.wait_for(1500ms), std::future_status::timeout);


    released = true;

    EXPECT_NE(graceful.get().status_code, 200);
    EXPECT_NE(plain.get().status_code, 200);

    const cpr::Response finished = never.get();
    EXPECT_EQ(finished.status_code, 200);
    EXPECT_EQ(finished.text, "done");
}

TEST(Http, AConditionalFetchReportsWhatChangedAndKeepsTheLastValidatorsOtherwise)
{
    std::mutex mutex;
    std::string sent_tag;

    LoopbackServer server([&](const HttpRequest& request) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto header = request.headers.find("if-none-match");
            sent_tag = header == request.headers.end() ? "" : header->second;
        }

        if (request.path == "/new")
            return HttpReply{200, {{"ETag", "\"v2\""}}, "second"};

        if (request.path == "/same")
            return HttpReply{200, {{"ETag", "\"v1\""}}, "first"};

        if (request.path == "/unmodified")
            return HttpReply{304, {{"ETag", "\"v1\""}}, ""};

        return HttpReply{500, {{"ETag", "\"v9\""}}, "broken"};
    });

    const utils::http::Validators last{"\"v1\"", ""};

    auto fetch = [&](const std::string& path, bool same_tag_is_unchanged) {
        return utils::http::fetch_if_changed(
            last,
            utils::http::Check::ETag,
            same_tag_is_unchanged,
            cpr::Header{},
            cpr::Url{server.url(path)},
            cpr::Timeout{10000}
        );
    };


    const utils::http::ConditionalFetch changed = fetch("/new", true);

    EXPECT_EQ(sent_tag, "\"v1\"");
    EXPECT_EQ(changed.outcome, utils::http::FetchOutcome::Changed);
    EXPECT_EQ(changed.response.text, "second");
    EXPECT_EQ(changed.validators.etag, "\"v2\"");

    const utils::http::ConditionalFetch same = fetch("/same", true);

    EXPECT_EQ(same.outcome, utils::http::FetchOutcome::Unchanged);
    EXPECT_EQ(same.validators.etag, "\"v1\"");

    const utils::http::ConditionalFetch same_allowed = fetch("/same", false);

    EXPECT_EQ(same_allowed.outcome, utils::http::FetchOutcome::Changed);
    EXPECT_EQ(same_allowed.response.text, "first");
    EXPECT_EQ(same_allowed.validators.etag, "\"v1\"");

    const utils::http::ConditionalFetch unmodified = fetch("/unmodified", true);

    EXPECT_EQ(unmodified.outcome, utils::http::FetchOutcome::Unchanged);
    EXPECT_EQ(unmodified.validators.etag, "\"v1\"");

    const utils::http::ConditionalFetch failed = fetch("/broken", true);

    EXPECT_EQ(failed.outcome, utils::http::FetchOutcome::Failed);
    EXPECT_EQ(failed.response.status_code, 500);
    EXPECT_EQ(failed.validators.etag, "\"v1\"");
}
