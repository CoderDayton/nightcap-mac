// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/ime.h"

#include <gtest/gtest.h>

#include <random>
#include <string>
#include <thread>
#include <vector>

namespace nightcap::window {
namespace {

class RecordingSink final : public ImeSink {
public:
    bool start(const ImeCaret& caret) override {
        calls += 'S';
        protocol_ok = protocol_ok && !live;
        live = start_ok;
        if (start_ok) shown = caret;
        ++starts;
        return start_ok;
    }
    bool move(const ImeCaret& caret) override {
        calls += 'M';
        protocol_ok = protocol_ok && live;
        shown = caret;
        return true;
    }
    bool stop() override {
        calls += 'T';
        protocol_ok = protocol_ok && live;
        live = false;
        ++stops;
        return true;
    }

    std::string calls;
    ImeCaret shown;
    bool live = false;
    bool start_ok = true;
    bool protocol_ok = true;
    int starts = 0;
    int stops = 0;
};

constexpr ImeCaret kBox{10, 20, 200, 18, 3};
constexpr ImeCaret kOther{0, 100, 80, 18, 0};

TEST(PlanImeTest, IsAPureDiffOfAppliedAgainstWanted) {
    const ImeIntent off{3, std::nullopt};
    const ImeIntent on{3, kBox};
    const ImeIntent next{4, kOther};
    EXPECT_TRUE(PlanIme(off, off, false).empty());
    EXPECT_TRUE(PlanIme(on, on, false).empty());
    EXPECT_EQ(PlanIme(on, on, true).size(), 1U);
    EXPECT_EQ(*PlanIme(on, on, true).begin(), (ImeStep{ImeVerb::kMove, kBox}));
    EXPECT_EQ(*PlanIme(on, off, false).begin(), (ImeStep{ImeVerb::kStop, {}}));
    EXPECT_EQ(*PlanIme(off, ImeIntent{4, kBox}, false).begin(), (ImeStep{ImeVerb::kStart, kBox}));
    const ImePlan restart = PlanIme(on, next, false);
    ASSERT_EQ(restart.size(), 2U);
    EXPECT_EQ(restart.begin()[0].verb, ImeVerb::kStop);
    EXPECT_EQ(restart.begin()[1], (ImeStep{ImeVerb::kStart, kOther}));
    EXPECT_EQ(*PlanIme(on, ImeIntent{3, kOther}, false).begin(), (ImeStep{ImeVerb::kMove, kOther}));
    EXPECT_TRUE(PlanIme(off, ImeIntent{3, kBox}, false).empty()) << "a failed start waits for the next activation";
}

TEST(ImeBridgeTest, PublishingCostsNothingUntilReconciled) {
    RecordingSink sink;
    ImeBridge ime(sink);
    EXPECT_TRUE(ime.Publish(kBox));
    EXPECT_EQ(sink.calls, "");
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "S");
    EXPECT_TRUE(ime.live());
    EXPECT_EQ(sink.shown, kBox);
    EXPECT_TRUE(ime.Publish(std::nullopt));
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "ST");
    EXPECT_FALSE(ime.live());
}

TEST(ImeBridgeTest, AnActivationUndoneBeforeReconcileDoesNothing) {
    RecordingSink sink;
    ImeBridge ime(sink);
    ime.Publish(kBox);
    ime.Publish(std::nullopt);
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "");
}

TEST(ImeBridgeTest, AMovedCaretOnlyMovesAndARemapMovesInPlace) {
    RecordingSink sink;
    ImeBridge ime(sink);
    ime.Publish(kBox);
    ime.Reconcile();
    ImeCaret moved = kBox;
    moved.x = 50;
    ime.Publish(moved);
    ime.Reconcile();
    EXPECT_EQ(sink.calls, "SM");
    EXPECT_EQ(ime.applied().caret, moved);
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "SM");
    EXPECT_TRUE(ime.Reconcile(true));
    EXPECT_EQ(sink.calls, "SMM");
}

TEST(ImeBridgeTest, MovingFocusBetweenBoxesRestartsSoNoCommitCrossesOver) {
    RecordingSink sink;
    ImeBridge ime(sink);
    ime.Publish(kBox);
    ime.Reconcile();
    ime.Publish(std::nullopt);
    ime.Publish(kOther);
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "STS");
    EXPECT_EQ(sink.shown, kOther);
    EXPECT_TRUE(ime.live());
}

TEST(ImeBridgeTest, AnEmptyCaretUsesASafeDefault) {
    RecordingSink sink;
    ImeBridge ime(sink);
    ime.Publish(ImeCaret{});
    ime.Reconcile();
    EXPECT_EQ(sink.shown, ImeBridge::kFallbackCaret);
}

TEST(ImeBridgeTest, AFailedStartLeavesNothingLiveAndIsNotRetried) {
    RecordingSink sink;
    sink.start_ok = false;
    ImeBridge ime(sink);
    ime.Publish(kBox);
    EXPECT_FALSE(ime.Reconcile());
    EXPECT_FALSE(ime.live());
    sink.start_ok = true;
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_EQ(sink.calls, "S");
    ime.Publish(std::nullopt);
    ime.Publish(kBox);
    ime.Reconcile();
    EXPECT_EQ(sink.calls, "SS");
    EXPECT_TRUE(ime.live());
}

TEST(ImeBridgeTest, CloseStopsAndRefusesLaterPublishes) {
    RecordingSink sink;
    ImeBridge ime(sink);
    ime.Publish(kBox);
    ime.Reconcile();
    ime.Close();
    EXPECT_EQ(sink.calls, "ST");
    EXPECT_FALSE(ime.Publish(kBox));
    EXPECT_TRUE(ime.Reconcile());
    EXPECT_FALSE(ime.live());
    EXPECT_EQ(sink.calls, "ST");
}

TEST(ImeBridgeTest, PublishesFromManyThreadsCoalesceToOneStart) {
    RecordingSink sink;
    ImeBridge ime(sink);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&ime] {
            for (int i = 0; i < 1000; ++i) ime.Publish(kBox);
        });
    }
    for (std::thread& thread : threads) thread.join();
    ime.Reconcile();
    EXPECT_EQ(sink.calls, "S");
}

TEST(ImeBridgePropertyTest, AnyPublishSequenceConvergesWithOneStartPerActivation) {
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        std::mt19937 random(seed);
        RecordingSink sink;
        ImeBridge ime(sink);
        std::optional<ImeCaret> last;
        bool deactivated = false;
        bool was_live = false;
        int starts = 0;
        int stops = 0;
        for (int step = 0; step < 200; ++step) {
            if (random() % 3 != 0) {
                std::optional<ImeCaret> caret;
                if (random() % 3 != 0) caret = ImeCaret{int(random() % 9), int(random() % 9), int(random() % 3), 5, 0};
                ime.Publish(caret);
                if (caret && (caret->width <= 0 || caret->height <= 0)) caret = ImeBridge::kFallbackCaret;
                deactivated = deactivated || !caret;
                last = caret;
                continue;
            }
            ASSERT_TRUE(ime.Reconcile(random() % 4 == 0));
            stops += was_live && (!last || deactivated);
            starts += last && (!was_live || deactivated);
            was_live = last.has_value();
            deactivated = false;
            ASSERT_TRUE(sink.protocol_ok) << "seed " << seed << " step " << step;
            ASSERT_EQ(sink.live, last.has_value()) << "seed " << seed << " step " << step;
            ASSERT_EQ(ime.live(), sink.live);
            if (last) {
                ASSERT_EQ(sink.shown, *last) << "seed " << seed << " step " << step;
            }
            ASSERT_EQ(sink.starts, starts) << "seed " << seed << " step " << step;
            ASSERT_EQ(sink.stops, stops) << "seed " << seed << " step " << step;
        }
        ime.Publish(std::nullopt);
        ASSERT_TRUE(ime.Reconcile());
        ASSERT_FALSE(sink.live);
        ASSERT_EQ(sink.starts, sink.stops) << "seed " << seed;
    }
}

}
}
