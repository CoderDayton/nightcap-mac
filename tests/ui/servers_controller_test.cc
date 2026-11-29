// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "bridge/launch_controller.h"
#include "bridge/servers_controller.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;
using session::PastServer;

constexpr char kOpen[] = "aaaa-1111";
constexpr char kGone[] = "bbbb-2222";

class ServersControllerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("nightcap-servers-ui-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) + "-" +
             ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
    history_ = root_ / "state" / "servers.json";
    config_ = root_ / "config.yaml";
    const fs::path game = root_ / "nightcap";
    std::ofstream(game) << "#!/bin/sh\necho \"$@\" > '" << (root_ / "args.tmp").string() << "' && mv '"
                        << (root_ / "args.tmp").string() << "' '" << (root_ / "args").string() << "'\n";
    fs::permissions(game, fs::perms::owner_all);
    launch_ = std::make_unique<LaunchController>(game);
  }
  void TearDown() override { fs::remove_all(root_); }

  void Seed(std::string config = "") {
    std::ofstream(config_) << config;
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
      AddServer(list, {.place_id = 7, .job_id = kGone, .public_server = true, .last_played = 1}, 20);
      AddServer(list, {.place_id = 7, .job_id = kOpen, .public_server = true, .last_played = 2}, 20);
      AddServer(list, {.place_id = 9, .job_id = "cc", .public_server = false, .last_played = 3}, 20);
    }));
  }
  std::unique_ptr<ServersController> Controller() {
    auto servers = std::make_unique<ServersController>(history_, config_, launch_.get());
    // Place 7 lists one server on its only page; place 9 is private and never asked about.
    servers->set_fetch([this](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
      urls_.push_back(url);
      return std::string(R"({"nextPageCursor":null,"data":[{"id":")") + kOpen +
             R"(","playing":3,"maxPlayers":10}]})";
    });
    servers->set_lookup([](std::int64_t place, const std::atomic<bool>&) {
      return session::discord::Place{.name = "Place " + std::to_string(place) + " name", .creator = {}, .icon_url = {}};
    });
    return servers;
  }
  QString Status(ServersController& servers, int row) { return servers.list()->value(row, "status").toString(); }
  std::string Args() {
    std::ifstream in(root_ / "args");
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }

  fs::path root_;
  fs::path history_;
  fs::path config_;
  std::unique_ptr<LaunchController> launch_;
  std::vector<std::string> urls_;
};

TEST_F(ServersControllerTest, NothingIsAskedWhileNoServerPageShows) {
  Seed();
  auto servers = Controller();
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
  QTest::qWait(50);
  EXPECT_TRUE(urls_.empty());
  EXPECT_EQ(servers->list()->value(0, "name").toString(), "Place 9");
}

TEST_F(ServersControllerTest, WatchingFillsNamesAndStatesAndKeepsTheNames) {
  Seed();
  auto servers = Controller();
  servers->setWatching(true);
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return !Status(*servers, 1).isEmpty(); }, 5000));
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->value(0, "name").toString() == "Place 9 name"; }, 5000));
  EXPECT_EQ(Status(*servers, 0), "") << "private servers get no state";
  EXPECT_EQ(Status(*servers, 1), "open");
  EXPECT_EQ(servers->list()->value(1, "players").toString(), "3/10");
  EXPECT_EQ(Status(*servers, 2), "closed");
  EXPECT_EQ(urls_.size(), 1u) << "one page answers for both servers of place 7";
  EXPECT_EQ(session::ReadServerHistory(history_)[0].place_name, "Place 9 name");

  servers->refresh();
  QTest::qWait(50);
  EXPECT_EQ(urls_.size(), 1u) << "at most one check a minute";
}

TEST_F(ServersControllerTest, HomeListsOnlyServersItCanJoin) {
  Seed();
  auto servers = Controller();
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
  // The private server has no code to get back in with.
  ASSERT_EQ(servers->recent()->count(), 2);
  EXPECT_EQ(servers->recent()->value(0, "jobId").toString(), kOpen);
  EXPECT_EQ(servers->recent()->value(0, "row").toInt(), 1);
  servers->setWatching(true);
  ASSERT_TRUE(QTest::qWaitFor([&] { return Status(*servers, 2) == "closed"; }, 5000));
  ASSERT_EQ(servers->recent()->count(), 1) << "a closed server is left off";
  EXPECT_EQ(servers->recent()->value(0, "jobId").toString(), kOpen);
}

TEST_F(ServersControllerTest, ClosedServersGoWhenTheSettingAsks) {
  Seed("launcher:\n  remove_closed_servers: true\n");
  auto servers = Controller();
  servers->setWatching(true);
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 2; }, 5000));
  EXPECT_EQ(servers->list()->value(1, "jobId").toString(), kOpen);
  EXPECT_EQ(session::ReadServerHistory(history_).size(), 2u);
}

TEST_F(ServersControllerTest, ALowerLimitTrimsTheFile) {
  Seed("launcher:\n  server_history: 5\n");
  ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
    for (int i = 0; i < 4; ++i) AddServer(list, {.place_id = 100 + i, .job_id = "dd", .public_server = true}, 20);
  }));
  ASSERT_EQ(session::ReadServerHistory(history_).size(), 7u);
  auto servers = Controller();
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return session::ReadServerHistory(history_).size() == 5u; }, 5000));
  EXPECT_EQ(servers->list()->count(), 5);
}

TEST_F(ServersControllerTest, ClearDoesNotWaitForARunningCheck) {
  Seed();
  auto servers = Controller();
  std::atomic<bool> asked{false};
  servers->set_fetch([&asked](const std::string&, const std::atomic<bool>& cancel) -> Result<std::string> {
    asked = true;
    for (int i = 0; i < 1000 && !cancel; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return fail("cancelled");
  });
  servers->set_lookup({});
  servers->setWatching(true);
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return asked.load(); }, 5000));
  const auto start = std::chrono::steady_clock::now();
  servers->clear();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 0; }, 5000));
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2)) << "the check is cancelled, not waited out";
  EXPECT_TRUE(session::ReadServerHistory(history_).empty());
}

TEST_F(ServersControllerTest, ChecksStayOffWhenTheSettingSaysSoButNamesStillCome) {
  Seed("launcher:\n  check_servers: false\n");
  auto servers = Controller();
  servers->setWatching(true);
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->value(0, "name").toString() == "Place 9 name"; }, 5000));
  QTest::qWait(50);
  EXPECT_TRUE(urls_.empty());
  EXPECT_EQ(Status(*servers, 1), "");
}

TEST_F(ServersControllerTest, RejoinOpensTheServerAndAClosedOneOpensThePlace) {
  Seed();
  auto servers = Controller();
  launch_->set_settle(std::chrono::milliseconds(1));
  servers->setWatching(true);
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return Status(*servers, 2) == "closed"; }, 5000));

  servers->rejoin(1);
  ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
  EXPECT_EQ(Args(), std::string("roblox://experiences/start?placeId=7&gameInstanceId=") + kOpen + "\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return !launch_->starting(); }, 5000));

  fs::remove(root_ / "args");
  servers->rejoin(2);
  ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
  EXPECT_EQ(Args(), "roblox://experiences/start?placeId=7\n");
}

TEST_F(ServersControllerTest, RemoveAndClearWriteTheFile) {
  Seed();
  auto servers = Controller();
  servers->load();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
  servers->remove(0);
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 2; }, 5000));
  EXPECT_EQ(session::ReadServerHistory(history_).size(), 2u);
  servers->clear();
  ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 0; }, 5000));
  EXPECT_TRUE(session::ReadServerHistory(history_).empty());
}

TEST(ServersAgoTest, RecentTimesReadAsAgo) {
  EXPECT_EQ(ServersController::Ago(1000, 1030), "Just now");
  EXPECT_EQ(ServersController::Ago(1000, 1000 + 5 * 60), "5 min ago");
  EXPECT_EQ(ServersController::Ago(1000, 1000 + 3 * 3600), "3 h ago");
  EXPECT_EQ(ServersController::Ago(1000, 1000 + 30 * 3600), "Yesterday");
  EXPECT_EQ(ServersController::Ago(1000, 1000 + 4 * 86400), "4 days ago");
  EXPECT_EQ(ServersController::Ago(0, 1000), "");
}

}
}
