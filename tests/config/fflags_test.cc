// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/fflags.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "support/scratch.h"

namespace nightcap::config {
namespace {

using Kind = FflagsFault::Kind;

FflagsFault FaultOf(std::string_view text) {
    const auto checked = ValidateFflags(text);
    EXPECT_FALSE(checked.has_value()) << text;
    return checked.has_value() ? FflagsFault{} : checked.error();
}

TEST(FflagsTest, AnEmptyOrBlankFileHasNoFlags) {
    for (const std::string_view text : {"", " \n\t\r\n"}) {
        const auto checked = ValidateFflags(text);
        ASSERT_TRUE(checked.has_value());
        EXPECT_TRUE(checked->empty());
    }
}

TEST(FflagsTest, ConvertsValuesToTheTextTheClientReads) {
    const auto checked =
        ValidateFflags("{\n  // note\n  \"FFlagA\": true, \"FFlagB\": false, \"DFIntC\": -3, \"FStringD\": \"x\"\n}");
    ASSERT_TRUE(checked.has_value()) << checked.error().message();
    EXPECT_EQ(*checked, (FflagValues{{"DFIntC", "-3"}, {"FFlagA", "True"}, {"FFlagB", "False"}, {"FStringD", "x"}}));
}

TEST(FflagsTest, PrefersOpenGlOnlyWhenTheClientFlagIsTrue) {
    EXPECT_FALSE(PrefersOpenGl({}));
    EXPECT_TRUE(PrefersOpenGl({{"FFlagDebugGraphicsPreferOpenGL", "True"}}));
    EXPECT_TRUE(PrefersOpenGl({{"FFlagDebugGraphicsPreferOpenGL", "true"}}));
    EXPECT_FALSE(PrefersOpenGl({{"FFlagDebugGraphicsPreferOpenGL", "False"}}));
    EXPECT_FALSE(PrefersOpenGl({{"FFlagDebugGraphicsPreferVulkan", "True"}}));
}

TEST(FflagsTest, ReportsEachFaultWithWhereAndWhat) {
    FflagsFault fault = FaultOf("{\n  \"a\": 1,\n  \"b\" 2\n}\n");
    EXPECT_EQ(fault.kind, Kind::kSyntax);
    EXPECT_EQ(fault.message(), "Not valid JSON at line 3, column 7");
    EXPECT_EQ(FaultOf("{\r  \"\xc3\xa9\": }\r").column, 8u);
    EXPECT_EQ(FaultOf("[1, 2]").kind, Kind::kNotAnObject);
    fault = FaultOf("{\"a\": 1,\n \"a\": 2}");
    EXPECT_EQ(fault.kind, Kind::kRepeated);
    EXPECT_EQ(fault.name, "a");
    EXPECT_EQ(fault.line, 2u);
    EXPECT_EQ(fault.message(), "\"a\" is listed twice");
    EXPECT_EQ(FaultOf("{\"\": 1}").kind, Kind::kEmptyName);
    for (const std::string_view value : {"1.5", "null", "[1]", "{}"}) {
        fault = FaultOf("{\"ok\": 1,\n\"FFlagX\": " + std::string(value) + "}");
        EXPECT_EQ(fault.kind, Kind::kBadValue) << value;
        EXPECT_EQ(fault.name, "FFlagX");
        EXPECT_EQ(fault.line, 2u);
    }
    EXPECT_EQ(FaultOf("{\"n\": {\"x\": 1, \"x\": 2}}").kind, Kind::kBadValue);
    EXPECT_EQ(FaultOf(std::string(kMaximumFflagsBytes + 1, ' ')).kind, Kind::kTooLarge);
}

TEST(FflagsTest, TheLauncherReadsTheFileThroughTheSameValidator) {
    test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "fflags.json";
    FflagsMergeResult merged = LoadAndMergeFflagsFile(file);
    ASSERT_TRUE(merged) << merged.error;
    EXPECT_EQ(merged.json, "{}");
    EXPECT_EQ(merged.count, 0u);
    test_support::WriteFile(file, "");
    merged = LoadAndMergeFflagsFile(file);
    ASSERT_TRUE(merged) << merged.error;
    EXPECT_EQ(merged.json, "{}");
    test_support::WriteFile(file, "{\"b\": 1, \"a\": true}");
    merged = LoadAndMergeFflagsFile(file);
    ASSERT_TRUE(merged) << merged.error;
    EXPECT_EQ(merged.json, "{\"a\":\"True\",\"b\":\"1\"}");
    EXPECT_EQ(merged.count, 2u);
    test_support::WriteFile(file, "{\"a\": 1, \"a\": 2}");
    merged = LoadAndMergeFflagsFile(file);
    EXPECT_EQ(merged.error, file.string() + ": \"a\" is listed twice");
    std::filesystem::remove(file);
    std::filesystem::create_symlink(scratch.path() / "elsewhere.json", file);
    merged = LoadAndMergeFflagsFile(file);
    EXPECT_NE(merged.error.find("symlink"), std::string::npos) << merged.error;
}

}
}
