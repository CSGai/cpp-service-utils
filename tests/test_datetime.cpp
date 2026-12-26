#include <service_utils/datetime.hpp>

#include <gtest/gtest.h>

#include <chrono>

using utils::datetime::parseStamp;

TEST(Datetime, ParseStampReadsBothFormatsAndAnswersEmptyOnWhatItCannotRead)
{
    using namespace std::chrono;

    const sys_seconds instant = sys_days{2026y / September / 22} + hours{14};

    EXPECT_EQ(parseStamp("2026-09-22T14:00:00Z"), instant);
    EXPECT_EQ(parseStamp("2026-09-22T10:00:00-04:00"), instant);

    EXPECT_EQ(parseStamp("Tue, 22 Sep 2026 14:00:00 GMT"), instant);
    EXPECT_EQ(parseStamp("Tue, 22 Sep 2026 16:00:00 +0200"), instant);

    // a zone it does not know reads as UTC
    EXPECT_EQ(parseStamp("Tue, 22 Sep 2026 14:00:00 XYZ"), instant);

    EXPECT_FALSE(parseStamp("").has_value());
    EXPECT_FALSE(parseStamp("yesterday afternoon").has_value());
    EXPECT_FALSE(parseStamp("2026-13-01T00:00:00Z").has_value());
}
