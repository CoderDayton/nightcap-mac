// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/game_mode.h"

#include <gtest/gtest.h>
#include <sched.h>

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nightcap::perf {
namespace {

cpu_set_t cpus(std::initializer_list<int> list) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int cpu : list) CPU_SET(static_cast<std::size_t>(cpu), &set);
    return set;
}

struct FakeDaemon {
    int start_result = 0;
    std::vector<int> end_results;
    std::optional<int> status;
    std::string error;
    int starts = 0;
    int ends = 0;
    int queries = 0;
};

GameModeClient client_for(const std::shared_ptr<FakeDaemon>& daemon) {
    GameModeClient client;
    client.request_start = [daemon] {
        ++daemon->starts;
        return daemon->start_result;
    };
    client.request_end = [daemon] {
        const int result = daemon->ends < static_cast<int>(daemon->end_results.size())
                               ? daemon->end_results[static_cast<std::size_t>(daemon->ends)]
                               : 0;
        ++daemon->ends;
        return result;
    };
    if (daemon->status) {
        client.query_status = [daemon] {
            ++daemon->queries;
            return *daemon->status;
        };
    }
    client.last_error = [daemon] { return daemon->error; };
    return client;
}

struct FakeAffinity {
    cpu_set_t current = cpus({0, 1, 2, 3});
    std::optional<cpu_set_t> pinned_after_start;
    bool read_fails = false;
    bool apply_fails = false;
    int reads = 0;
    std::vector<cpu_set_t> applied;
};

CpuAffinity affinity_for(const std::shared_ptr<FakeAffinity>& fake) {
    CpuAffinity affinity;
    affinity.read = [fake](cpu_set_t& set) {
        if (fake->read_fails) return false;
        set = fake->current;
        ++fake->reads;
        return true;
    };
    affinity.apply_to_all_threads = [fake](const cpu_set_t& set) {
        fake->applied.push_back(set);
        if (fake->apply_fails) return false;
        fake->current = set;
        return true;
    };
    return affinity;
}

GameModeClient pinning_client(const std::shared_ptr<FakeDaemon>& daemon, const std::shared_ptr<FakeAffinity>& fake) {
    GameModeClient client = client_for(daemon);
    client.request_start = [daemon, fake] {
        ++daemon->starts;
        if (daemon->start_result == 0 && fake->pinned_after_start) fake->current = *fake->pinned_after_start;
        return daemon->start_result;
    };
    return client;
}

TEST(GameModeStateTest, Names) {
    EXPECT_EQ(game_mode_state_name(GameModeState::kDisabled), "disabled");
    EXPECT_EQ(game_mode_state_name(GameModeState::kUnavailable), "unavailable");
    EXPECT_EQ(game_mode_state_name(GameModeState::kRequestFailed), "request-failed");
    EXPECT_EQ(game_mode_state_name(GameModeState::kDeclinedCorePinning), "declined-core-pinning");
    EXPECT_EQ(game_mode_state_name(GameModeState::kAlreadyActive), "already-active");
    EXPECT_EQ(game_mode_state_name(GameModeState::kActive), "active");
    EXPECT_EQ(game_mode_state_name(GameModeState::kStopped), "stopped");
    EXPECT_EQ(game_mode_state_name(GameModeState::kStopFailed), "stop-failed");
}

TEST(AffinityChangedTest, AnyDifferentSetIsAChange) {
    EXPECT_TRUE(affinity_changed(cpus({0, 1, 2, 3}), cpus({2, 3})));
    EXPECT_TRUE(affinity_changed(cpus({0, 1}), cpus({2, 3})));
    EXPECT_TRUE(affinity_changed(cpus({0, 1}), cpus({0, 1, 2})));
    EXPECT_TRUE(affinity_changed(cpus({0, 1, 2, 3}), cpus({3, 4})));
    EXPECT_FALSE(affinity_changed(cpus({0, 1, 2, 3}), cpus({0, 1, 2, 3})));
}

TEST(GameModeSessionTest, AutoDeclinesAMoveOffTheCpusItStartedOn) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->current = cpus({0, 1});
    fake->pinned_after_start = cpus({2, 3});
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kDeclinedCorePinning);
    ASSERT_EQ(fake->applied.size(), 1u);
    const cpu_set_t started = cpus({0, 1});
    EXPECT_TRUE(CPU_EQUAL(&fake->applied[0], &started));
}

TEST(GameModeSessionTest, OffIsDisabledWithoutLoadingAnything) {
    auto session = GameModeSession::start(GameModePolicy::kOff);
    EXPECT_EQ(session.state(), GameModeState::kDisabled);
    EXPECT_FALSE(session.active());
    EXPECT_FALSE(session.owns_request());
    auto daemon = std::make_shared<FakeDaemon>();
    auto injected = GameModeSession::start_with(GameModePolicy::kOff, client_for(daemon));
    EXPECT_EQ(injected.state(), GameModeState::kDisabled);
    EXPECT_EQ(daemon->starts, 0);
}

TEST(GameModeSessionTest, MissingEntryPointsAreUnavailable) {
    auto daemon = std::make_shared<FakeDaemon>();
    GameModeClient client = client_for(daemon);
    client.request_end = nullptr;
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, std::move(client));
    EXPECT_EQ(session.state(), GameModeState::kUnavailable);
    EXPECT_EQ(session.detail(), "libgamemode client entry points are unavailable");
    EXPECT_EQ(daemon->starts, 0);
    auto empty = GameModeSession::start_with(GameModePolicy::kAuto, GameModeClient{});
    EXPECT_EQ(empty.state(), GameModeState::kUnavailable);
}

TEST(GameModeSessionTest, AnActiveRequestElsewhereIsAlreadyActive) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->status = 2;
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    EXPECT_EQ(session.state(), GameModeState::kAlreadyActive);
    EXPECT_TRUE(session.active());
    EXPECT_FALSE(session.owns_request());
    EXPECT_EQ(daemon->starts, 0);
    EXPECT_TRUE(session.stop());
    EXPECT_EQ(daemon->ends, 0);
}

TEST(GameModeSessionTest, OtherStatusesStillRequest) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->status = 0;
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    EXPECT_EQ(daemon->queries, 1);
    EXPECT_EQ(session.state(), GameModeState::kActive);
}

TEST(GameModeSessionTest, ARejectedRequestUsesTheDaemonError) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->start_result = -1;
    daemon->error = "daemon said no";
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    EXPECT_EQ(session.state(), GameModeState::kRequestFailed);
    EXPECT_EQ(session.detail(), "daemon said no");
    EXPECT_FALSE(session.owns_request());
    EXPECT_FALSE(session.active());
}

TEST(GameModeSessionTest, ARejectedRequestWithoutAnErrorHasADefaultDetail) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->start_result = -1;
    GameModeClient client = client_for(daemon);
    client.last_error = nullptr;
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, std::move(client));
    EXPECT_EQ(session.state(), GameModeState::kRequestFailed);
    EXPECT_EQ(session.detail(), "GameMode request was rejected");
}

TEST(GameModeSessionTest, AnAcceptedRequestIsOwnedAndReleasedOnStop) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    EXPECT_EQ(session.state(), GameModeState::kActive);
    EXPECT_TRUE(session.active());
    EXPECT_TRUE(session.owns_request());
    EXPECT_EQ(daemon->starts, 1);
    ASSERT_TRUE(session.stop());
    EXPECT_EQ(session.state(), GameModeState::kStopped);
    EXPECT_TRUE(session.detail().empty());
    EXPECT_FALSE(session.owns_request());
    EXPECT_EQ(daemon->ends, 1);
    EXPECT_TRUE(session.stop());
    EXPECT_EQ(daemon->ends, 1);
}

TEST(GameModeSessionTest, AFailedReleaseIsReportedOnce) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->end_results = {-1};
    daemon->error = "release refused";
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    const auto stopped = session.stop();
    ASSERT_FALSE(stopped);
    EXPECT_EQ(stopped.error().message, "release refused");
    EXPECT_EQ(session.state(), GameModeState::kStopFailed);
    EXPECT_EQ(session.detail(), "release refused");
    EXPECT_FALSE(session.owns_request());
    EXPECT_TRUE(session.stop());
    EXPECT_EQ(daemon->ends, 1);
}

TEST(GameModeSessionTest, AFailedReleaseWithoutAnErrorHasADefaultDetail) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->end_results = {-1};
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    const auto stopped = session.stop();
    ASSERT_FALSE(stopped);
    EXPECT_EQ(stopped.error().message, "GameMode release request failed");
}

TEST(GameModeSessionTest, TheDestructorReleases) {
    auto daemon = std::make_shared<FakeDaemon>();
    {
        auto session = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    }
    EXPECT_EQ(daemon->ends, 1);
}

TEST(GameModeSessionTest, MovingTransfersTheRequest) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto first = GameModeSession::start_with(GameModePolicy::kAuto, client_for(daemon));
    GameModeSession second(std::move(first));
    EXPECT_EQ(first.state(), GameModeState::kStopped);
    EXPECT_FALSE(first.owns_request());
    EXPECT_FALSE(first.active());
    EXPECT_TRUE(first.stop());
    EXPECT_EQ(daemon->ends, 0);
    EXPECT_EQ(second.state(), GameModeState::kActive);
    EXPECT_TRUE(second.owns_request());
    ASSERT_TRUE(second.stop());
    EXPECT_EQ(daemon->ends, 1);
}

TEST(GameModeSessionTest, AFailedRestoreAfterDecliningIsReported) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->pinned_after_start = cpus({2, 3});
    fake->apply_fails = true;
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kDeclinedCorePinning);
    EXPECT_EQ(session.detail(),
              "GameMode changed which CPUs the process may use; the earlier CPU set could not be restored on every "
              "thread");
    EXPECT_EQ(fake->applied.size(), 1u);
}

TEST(GameModeSessionTest, AutoDeclinesCorePinningAndRestoresTheAffinity) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->pinned_after_start = cpus({2, 3});
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kDeclinedCorePinning);
    EXPECT_EQ(session.detail(), "GameMode changed which CPUs the process may use");
    EXPECT_FALSE(session.active());
    EXPECT_FALSE(session.owns_request());
    EXPECT_EQ(daemon->ends, 1);
    ASSERT_EQ(fake->applied.size(), 1u);
    const cpu_set_t all = cpus({0, 1, 2, 3});
    EXPECT_TRUE(CPU_EQUAL(&fake->applied[0], &all));
    EXPECT_TRUE(session.stop());
    EXPECT_EQ(daemon->ends, 1);
}

TEST(GameModeSessionTest, AFailedReleaseAfterDecliningKeepsTheRequestForStop) {
    auto daemon = std::make_shared<FakeDaemon>();
    daemon->end_results = {-1, 0};
    auto fake = std::make_shared<FakeAffinity>();
    fake->pinned_after_start = cpus({3});
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kDeclinedCorePinning);
    EXPECT_TRUE(session.owns_request());
    EXPECT_EQ(fake->applied.size(), 1u);
    ASSERT_TRUE(session.stop());
    EXPECT_EQ(daemon->ends, 2);
    EXPECT_EQ(session.state(), GameModeState::kStopped);
    EXPECT_FALSE(session.owns_request());
}

TEST(GameModeSessionTest, AutoKeepsASessionThatLeavesTheCpusAlone) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->pinned_after_start = cpus({0, 1, 2, 3});
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kActive);
    EXPECT_EQ(fake->reads, 2);
    EXPECT_TRUE(fake->applied.empty());
}

TEST(GameModeSessionTest, AFailedFirstReadSkipsThePinningCheck) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->read_fails = true;
    fake->pinned_after_start = cpus({2, 3});
    auto session = GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), affinity_for(fake));
    EXPECT_EQ(session.state(), GameModeState::kActive);
    EXPECT_TRUE(fake->applied.empty());
}

TEST(GameModeSessionTest, AnAffinityWithoutApplySkipsThePinningCheck) {
    auto daemon = std::make_shared<FakeDaemon>();
    auto fake = std::make_shared<FakeAffinity>();
    fake->pinned_after_start = cpus({2, 3});
    CpuAffinity affinity = affinity_for(fake);
    affinity.apply_to_all_threads = nullptr;
    auto session =
        GameModeSession::start_with(GameModePolicy::kAuto, pinning_client(daemon, fake), std::move(affinity));
    EXPECT_EQ(session.state(), GameModeState::kActive);
    EXPECT_EQ(fake->reads, 0);
}

TEST(HostCpuAffinityTest, ReadsTheCallingThread) {
    const CpuAffinity affinity = host_cpu_affinity();
    ASSERT_TRUE(affinity.read);
    ASSERT_TRUE(affinity.apply_to_all_threads);
    cpu_set_t set;
    ASSERT_TRUE(affinity.read(set));
    EXPECT_GT(CPU_COUNT(&set), 0);
}

}
}
