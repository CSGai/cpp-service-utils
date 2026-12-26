#include "loopback_server.hpp"

#include <service_utils/Aggregate.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

using utils::aggregate::Queue;

// the bodies one endpoint was posted, each as the ids it carried
class Received
{
public:
    HttpReply take(const HttpRequest& request)
    {
        std::vector<std::string> ids;
        for (const nlohmann::json& item : nlohmann::json::parse(request.body))
            ids.push_back(item.at("id").get<std::string>());

        std::lock_guard<std::mutex> lock(mutex_);
        bodies_.push_back(ids);

        return HttpReply{200, {}, "{}"};
    }

    std::vector<std::vector<std::string>> bodies()
    {
        std::lock_guard<std::mutex> lock(mutex_);

        return bodies_;
    }

    bool wait_for_id(const std::string& id)
    {
        for (int waited = 0; waited < 1000; ++waited)
        {
            for (const std::vector<std::string>& body : bodies())
            {
                for (const std::string& received : body)
                {
                    if (received == id)
                        return true;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        return false;
    }

private:
    std::mutex mutex_;
    std::vector<std::vector<std::string>> bodies_;
};

TEST(Sender, ARefusingRouteKeepsItsRoundsWhileTheOtherRouteDeliversOnce)
{
    Received alpha;
    Received beta;
    LoopbackServer alpha_server([&](const HttpRequest& request) { return alpha.take(request); });
    LoopbackServer beta_server([&](const HttpRequest& request) { return beta.take(request); }, false);

    utils::aggregate::Routes routes{{"alpha", alpha_server.url("/alpha")}, {"beta", beta_server.url("/beta")}};
    utils::aggregate::Sender sender{routes, utils::aggregate::SenderSettings{.tries = 1, .retry_wait = std::chrono::seconds{0}}};

    Queue queue;
    queue.expect("feed", 5);

    std::jthread sending([&](std::stop_token token) { sender.run(token, queue); });

    auto push_round = [&queue](const std::vector<std::pair<std::string, std::string>>& items) {
        for (const auto& [type, id] : items)
            queue.push({{"type", type}, {"id", id}});

        queue.done("feed");
    };

    // the second round leaving proves the first was tried on both routes
    push_round({{"alpha", "a1"}, {"beta", "b1"}, {"beta", "b1-second"}});
    ASSERT_TRUE(alpha.wait_for_id("a1"));

    push_round({{"alpha", "a2"}, {"beta", "b2"}});
    ASSERT_TRUE(alpha.wait_for_id("a2"));


    beta_server.listen();

    push_round({{"alpha", "a3"}, {"beta", "b3"}});
    ASSERT_TRUE(alpha.wait_for_id("a3"));
    ASSERT_TRUE(beta.wait_for_id("b3"));

    sending.request_stop();
    sending.join();

    EXPECT_EQ(alpha.bodies(), (std::vector<std::vector<std::string>>{{"a1"}, {"a2"}, {"a3"}}));
    EXPECT_EQ(beta.bodies(), (std::vector<std::vector<std::string>>{{"b1", "b1-second"}, {"b2"}, {"b3"}}));
}

// an interval-0 source only gates the very first round, then it is dropped
TEST(Queue, IntervalZeroGatesFirstRoundOnly)
{
    Queue q;
    q.expect("once", 0);
    q.expect("recurring", 5);

    q.push({{"v", "first"}});

    // every registered source starts with next_due 0, so both are due at round1's tick
    q.done("once");
    q.done("recurring");

    std::stop_source ss;
    std::vector<nlohmann::json> round1 = q.wait_round(ss.get_token());
    ASSERT_EQ(round1.size(), 1u);
    EXPECT_EQ(round1[0]["v"], "first");

    // second round now depends only on "recurring"; "once" no longer gates anything
    q.push({{"v", "second"}});
    q.done("recurring");

    std::vector<nlohmann::json> round2 = q.wait_round(ss.get_token());
    ASSERT_EQ(round2.size(), 1u);
    EXPECT_EQ(round2[0]["v"], "second");
}

// a dropped source must not hold the round: the barrier re-checks when it leaves
TEST(Queue, UnregisterReleasesARoundWaitingOnAnIntervalZeroSource)
{
    Queue q;
    q.expect("periodic", 5);
    q.expect("never", 0);

    q.push({{"v", "kept"}});
    q.done("periodic");

    std::thread dropper([&q] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        q.unregister("never");
    });

    std::stop_source ss;
    std::vector<nlohmann::json> round = q.wait_round(ss.get_token());
    dropper.join();

    ASSERT_EQ(round.size(), 1u);
    EXPECT_EQ(round[0]["v"], "kept");
}

TEST(Queue, UnregisterOfAnUnknownIdIsHarmless)
{
    Queue q;
    q.expect("periodic", 5);

    EXPECT_NO_THROW(q.unregister("nobody"));

    q.push({{"v", "still"}});
    q.done("periodic");

    std::stop_source ss;
    std::vector<nlohmann::json> round = q.wait_round(ss.get_token());

    ASSERT_EQ(round.size(), 1u);
}
