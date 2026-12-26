#include <service_utils/env_readers.hpp>
#include <service_utils/service.hpp>

#include <gtest/gtest.h>

#include <cstdlib>
#include <stdexcept>
#include <string>

static void set_variable(const char* name, const char* value);

TEST(Service, RunAnswersTheBodysCodeOrOneOnARefusalAThrowOrABadLogLevel)
{
    set_variable("LOG_LEVEL", "info");

    EXPECT_EQ(utils::service::run("worker", [] { return 7; }), 7);

    EXPECT_EQ(
        utils::service::run(
            "worker",
            [] {
                utils::env::read_or_refuse("SERVICE_TEST_UNSET_SETTING");
                return 0;
            }
        ),
        1
    );

    EXPECT_EQ(utils::service::run("worker", []() -> int { throw std::runtime_error("broken body"); }), 1);


    set_variable("LOG_LEVEL", "loud");

    EXPECT_EQ(utils::service::run("worker", [] { return 0; }), 1);
}

static void set_variable(const char* name, const char* value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}
