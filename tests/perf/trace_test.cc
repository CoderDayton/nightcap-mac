// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/resource.h>

#include <cmath>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/perf/trace.h"

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;

class TraceTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = fs::temp_directory_path() / ("nightcap-trace-" + std::to_string(::getpid()) + "-" +
                                            ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(dir_);
        fs::create_directories(dir_);
        path_ = (dir_ / "trace.json").string();
    }
    void TearDown() override { fs::remove_all(dir_); }

    std::string Text() const {
        std::ifstream in(path_, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }
    nlohmann::json Parsed() const { return nlohmann::json::parse(Text()); }

    fs::path dir_;
    std::string path_;
};

TEST_F(TraceTest, OpenWritesAnEmptyArray) {
    auto writer = TraceWriter::Open(path_);
    ASSERT_NE(writer, nullptr);
    EXPECT_EQ(Text(), "[\n]\n");
    writer->Close();
    EXPECT_EQ(Text(), "[\n]\n");
}

TEST_F(TraceTest, OpenFailureNamesThePath) {
    std::string error;
    const std::string missing = (dir_ / "no" / "such" / "trace.json").string();
    EXPECT_EQ(TraceWriter::Open(missing, &error), nullptr);
    EXPECT_EQ(error.rfind("could not open profile trace " + missing + ": ", 0), 0U) << error;
}

TEST_F(TraceTest, SlicesUseWholeMicroseconds) {
    auto writer = TraceWriter::Open(path_);
    writer->Slice("draw", "metal", 5'000'123'456ULL, 5'002'623'456ULL, {{"count", 7}, {"bytes", -3}});
    writer->Slice("bare", nullptr, 10'000, 9'000);
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), 2U);
    EXPECT_EQ(events[0]["name"], "draw");
    EXPECT_EQ(events[0]["cat"], "metal");
    EXPECT_EQ(events[0]["ph"], "X");
    EXPECT_EQ(events[0]["ts"], 5000123);
    EXPECT_EQ(events[0]["dur"], 2500);
    EXPECT_EQ(events[0]["args"]["count"], 7);
    EXPECT_EQ(events[0]["args"]["bytes"], -3);
    EXPECT_EQ(events[0]["pid"], ::getpid());
    EXPECT_EQ(events[0]["tid"], ::gettid());
    EXPECT_FALSE(events[1].contains("cat"));
    EXPECT_FALSE(events[1].contains("args"));
    EXPECT_EQ(events[1]["dur"], 0);
}

TEST_F(TraceTest, CountersWriteShortestNumbersAndZeroForNonFinite) {
    auto writer = TraceWriter::Open(path_);
    writer->Counter("frame interval (ms)", 2'000'000, 16.25);
    writer->Counter("nan", 3'000, std::numeric_limits<double>::quiet_NaN());
    writer->Counter("inf", 3'000, std::numeric_limits<double>::infinity());
    writer->Close();
    const std::string text = Text();
    EXPECT_NE(text.find("{\"name\":\"frame interval (ms)\",\"ph\":\"C\",\"ts\":2000,"), std::string::npos);
    EXPECT_NE(text.find("\"args\":{\"value\":16.25}"), std::string::npos);
    const nlohmann::json events = nlohmann::json::parse(text);
    EXPECT_EQ(events[1]["args"]["value"], 0);
    EXPECT_EQ(events[2]["args"]["value"], 0);
}

TEST_F(TraceTest, EscapesStringsAndReplacesInvalidUtf8) {
    auto writer = TraceWriter::Open(path_);
    writer->Slice("q\"b\\s\n\x01", "caf\xc3\xa9", 0, 1000);
    writer->Slice("bad\xff\xc3(\xed\xa0\x80\xf0\x9f\x98\x80", nullptr, 0, 1000);
    writer->Close();
    const nlohmann::json events = Parsed();
    EXPECT_EQ(events[0]["name"], "q\"b\\s\n\x01");
    EXPECT_EQ(events[0]["cat"], "caf\xc3\xa9");
    EXPECT_EQ(events[1]["name"], "bad\xef\xbf\xbd\xef\xbf\xbd(\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd\xf0\x9f\x98\x80");
}

TEST_F(TraceTest, FileIsValidAfterEveryFlush) {
    auto writer = TraceWriter::Open(path_);
    for (int round = 1; round <= 3; ++round) {
        writer->Slice("step", "test", 0, 1000);
        writer->Flush();
        EXPECT_EQ(Parsed().size(), static_cast<std::size_t>(round));
    }
}

TEST_F(TraceTest, CloseIsIdempotentAndDropsLaterEvents) {
    auto writer = TraceWriter::Open(path_);
    writer->Slice("kept", nullptr, 0, 1);
    writer->Close();
    writer->Close();
    writer->Slice("late", nullptr, 0, 1);
    writer->Flush();
    writer.reset();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_EQ(events[0]["name"], "kept");
}

TEST_F(TraceTest, DestructorWritesWhatIsPending) {
    {
        auto writer = TraceWriter::Open(path_);
        writer->Counter("c", 0, 1);
    }
    EXPECT_EQ(Parsed().size(), 1U);
}

TEST_F(TraceTest, ConcurrentWritersKeepEveryEvent) {
    constexpr int kThreads = 8;
    constexpr int kSlices = 20'000;
    auto writer = TraceWriter::Open(path_);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < kSlices; ++i) writer->Slice("work", "test", 0, 1000, {{"i", i}});
        });
    }
    for (std::thread& thread : threads) thread.join();
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), static_cast<std::size_t>(kThreads * kSlices));
    std::set<std::int64_t> tids;
    for (const nlohmann::json& event : events) tids.insert(event["tid"].get<std::int64_t>());
    EXPECT_EQ(tids.size(), static_cast<std::size_t>(kThreads));
    EXPECT_EQ(writer->dropped(), 0U);
}

TEST_F(TraceTest, ThreadNamesComeFirstWhenAsked) {
    auto writer = TraceWriter::Open(path_, nullptr, {.thread_names = true});
    std::thread([&] {
        pthread_setname_np(pthread_self(), "named-worker");
        writer->Slice("work", nullptr, 0, 1);
    }).join();
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), 2U);
    EXPECT_EQ(events[0]["ph"], "M");
    EXPECT_EQ(events[0]["name"], "thread_name");
    EXPECT_EQ(events[0]["args"]["name"], "named-worker");
    EXPECT_EQ(events[0]["tid"], events[1]["tid"]);
}

TEST_F(TraceTest, FullPendingBufferDropsAndCountsEvents) {
    auto writer = TraceWriter::Open(path_, nullptr, {.max_pending_bytes = 4096});
    for (int i = 0; i < 1000; ++i) writer->Slice("burst", "test", 0, 1000);
    const std::uint64_t dropped = writer->dropped();
    EXPECT_GT(dropped, 0U);
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events.back()["name"], "dropped trace events");
    EXPECT_EQ(events.back()["args"]["value"], static_cast<double>(dropped));
    EXPECT_EQ(events.size() - 1 + dropped, 1000U);
}

void WriteUntilTheFileSizeLimit(const std::string& path) {
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit limit{};
    limit.rlim_cur = limit.rlim_max = 8192;
    setrlimit(RLIMIT_FSIZE, &limit);
    auto writer = TraceWriter::Open(path);
    for (int i = 0; i < 2000; ++i) writer->Slice("big", "test", 0, 1000);
    writer->Flush();
    writer->Slice("after", "test", 0, 1000);
    writer->Close();
    std::exit(0);
}

TEST_F(TraceTest, WriteFailureClosesTheTraceAndLeavesItLoadable) {
    GTEST_FLAG_SET(death_test_style, "fast");
    EXPECT_EXIT(WriteUntilTheFileSizeLimit(path_), ::testing::ExitedWithCode(0), "trace write failed");
    EXPECT_EQ(Text(), "[\n]\n");
}

void RecordInForkedChild(TraceWriter& writer) {
    writer.Slice("child", "test", 0, 1000);
    writer.Close();
    std::exit(0);
}

TEST_F(TraceTest, ForkedChildRecordsNothing) {
    GTEST_FLAG_SET(death_test_style, "fast");
    auto writer = TraceWriter::Open(path_);
    writer->Slice("before", "test", 0, 1000);
    EXPECT_EXIT(RecordInForkedChild(*writer), ::testing::ExitedWithCode(0), "");
    writer->Slice("after", "test", 0, 1000);
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), 2U);
    EXPECT_EQ(events[0]["name"], "before");
    EXPECT_EQ(events[1]["name"], "after");
}

TEST_F(TraceTest, RandomNamesFromConcurrentWritersAlwaysParse) {
    auto writer = TraceWriter::Open(path_);
    std::vector<std::vector<std::string>> names(4);
    std::mt19937 random(1234);
    for (auto& list : names) {
        for (int i = 0; i < 300; ++i) {
            std::string name(random() % 12, '\0');
            for (char& c : name) c = static_cast<char>(random() % 255 + 1);
            list.push_back(std::move(name));
        }
    }
    std::vector<std::thread> threads;
    for (const auto& list : names) {
        threads.emplace_back([&writer, &list] {
            for (const std::string& name : list)
                writer->Slice(name.c_str(), name.c_str(), 0, 1000, {{name.c_str(), 1}});
        });
    }
    for (std::thread& thread : threads) thread.join();
    writer->Close();
    nlohmann::json events;
    ASSERT_NO_THROW(events = Parsed());
    EXPECT_EQ(events.size(), 1200U);
}

TEST(TraceScopeTest, NullWriterRecordsNothing) {
    TraceScope scope(nullptr, "nothing", "test");
    scope.Arg("a", 1);
}

TEST_F(TraceTest, ScopeRecordsOneSliceWithItsArgs) {
    auto writer = TraceWriter::Open(path_);
    {
        TraceScope scope(writer.get(), "scoped", "test");
        for (int i = 0; i < 4; ++i) scope.Arg("n", i);
    }
    writer->Close();
    const nlohmann::json events = Parsed();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_EQ(events[0]["name"], "scoped");
    EXPECT_EQ(events[0]["args"]["n"], 3);
}

TEST(TraceClockTest, ClocksMoveForward) {
    const std::uint64_t wall = TraceClockNanos();
    const std::uint64_t thread_cpu = TraceThreadCpuNanos();
    volatile double sink = 0;
    for (int i = 0; i < 2'000'000; ++i) sink = sink + std::sqrt(static_cast<double>(i));
    EXPECT_GT(TraceClockNanos(), wall);
    EXPECT_GT(TraceThreadCpuNanos(), thread_cpu);
    EXPECT_GT(TraceProcessCpuNanos(), 0U);
}

TEST(FrameCpuSamplerTest, FirstSampleOnlyPrimes) {
    FrameCpuSampler sampler;
    FrameCpuSample sample;
    EXPECT_FALSE(sampler.Sample(1, 100, 1000, &sample));
    ASSERT_TRUE(sampler.Sample(1, 2'000'100, 5'001'000, &sample));
    EXPECT_DOUBLE_EQ(sample.process_ms, 5.0);
    EXPECT_TRUE(sample.has_thread);
    EXPECT_DOUBLE_EQ(sample.thread_ms, 2.0);
}

TEST(FrameCpuSamplerTest, OtherThreadOrBackwardsClocksGiveNoThreadTime) {
    FrameCpuSampler sampler;
    FrameCpuSample sample;
    sampler.Sample(1, 5'000'000, 9'000'000, &sample);
    ASSERT_TRUE(sampler.Sample(2, 6'000'000, 8'000'000, &sample));
    EXPECT_FALSE(sample.has_thread);
    EXPECT_DOUBLE_EQ(sample.process_ms, 0.0);
    ASSERT_TRUE(sampler.Sample(2, 1'000'000, 10'000'000, &sample));
    EXPECT_FALSE(sample.has_thread);
    EXPECT_DOUBLE_EQ(sample.process_ms, 1.0);
}

}
}
