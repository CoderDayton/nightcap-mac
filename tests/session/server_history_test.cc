// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_history.h"

#include <sys/stat.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;

constexpr char kJob[] = "6f1d6a0e-5c1b-4d0e-9a51-1b2c3d4e5f60";

PastServer Server(std::int64_t place, std::string job, std::int64_t played = 1, bool is_public = true) {
  return {.place_id = place, .job_id = std::move(job), .public_server = is_public, .last_played = played};
}

class ServerHistoryTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string pattern = (fs::temp_directory_path() / "nightcap-servers-XXXXXX").string();
    ASSERT_NE(::mkdtemp(pattern.data()), nullptr);
    root_ = pattern;
    file_ = ServerHistoryFile(root_ / "state");
  }
  void TearDown() override { fs::remove_all(root_); }
  void Write(const std::string& text) {
    fs::create_directories(file_.parent_path());
    std::ofstream(file_) << text;
  }

  fs::path root_;
  fs::path file_;
};

TEST(ServerListTest, ARepeatVisitMovesToTheFrontAndKeepsItsName) {
  ServerList list;
  PastServer first = Server(1, kJob, 10);
  first.place_name = "Obby";
  AddServer(list, first, 20);
  AddServer(list, Server(2, "", 11), 20);
  AddServer(list, Server(1, kJob, 12), 20);
  ASSERT_EQ(list.size(), 2u);
  EXPECT_EQ(list[0].place_id, 1);
  EXPECT_EQ(list[0].last_played, 12);
  EXPECT_EQ(list[0].place_name, "Obby");
  EXPECT_EQ(list[1].place_id, 2);
}

TEST(ServerListTest, AnotherServerOfAKnownPlaceTakesItsName) {
  ServerList list;
  PastServer known = Server(1, kJob);
  known.place_name = "Obby";
  known.icon_url = "https://tr.rbxcdn.com/icon";
  AddServer(list, known, 20);
  AddServer(list, Server(1, "aa-bb"), 20);
  ASSERT_EQ(list.size(), 2u);
  EXPECT_EQ(list[0].job_id, "aa-bb");
  EXPECT_EQ(list[0].place_name, "Obby");
  EXPECT_EQ(list[0].icon_url, "https://tr.rbxcdn.com/icon");
}

TEST(ServerListTest, TheOldestFallOffPastTheLimit) {
  ServerList list;
  for (int place = 1; place <= 7; ++place) AddServer(list, Server(place, ""), 5);
  ASSERT_EQ(list.size(), 5u);
  EXPECT_EQ(list.front().place_id, 7);
  EXPECT_EQ(list.back().place_id, 3);
}

TEST(ServerListTest, RejoinLinksRepeatWhatTheJoinUsed) {
  EXPECT_EQ(RejoinLink(Server(42, kJob)),
            std::string("roblox://experiences/start?placeId=42&gameInstanceId=") + kJob);
  EXPECT_EQ(RejoinLink(Server(42, "")), "roblox://experiences/start?placeId=42");

  PastServer link = Server(42, kJob, 1, false);
  link.join_type = "private";
  link.access_code = "9a1f";
  link.link_code = "0123";
  EXPECT_EQ(RejoinLink(link), "roblox://experiences/start?placeId=42&linkCode=0123");
  link.link_code.clear();
  EXPECT_EQ(RejoinLink(link), "roblox://experiences/start?placeId=42&accessCode=9a1f");
  link.join_type = "teleport-reserved";
  EXPECT_EQ(RejoinLink(link), "roblox://experiences/start?placeId=42&reservedServerAccessCode=9a1f");
  link.join_type = "reserved";
  EXPECT_EQ(RejoinLink(link), "roblox://experiences/start?placeId=42&reservedServerAccessCode=9a1f");
  EXPECT_TRUE(CanRejoin(link));

  PastServer party = Server(42, kJob, 1, false);
  party.join_type = "party";
  EXPECT_EQ(RejoinLink(party), "roblox://experiences/start?placeId=42") << "nothing to repeat: the place";
  EXPECT_FALSE(CanRejoin(party));
  EXPECT_TRUE(CanRejoin(Server(42, kJob)));
}

TEST(ServerListTest, JoinLinksComeFromAnIdOrARobloxLink) {
  const std::string start = "roblox://experiences/start?placeId=";
  EXPECT_EQ(JoinLink(" 920587237 "), start + "920587237");
  EXPECT_EQ(JoinLink("https://www.roblox.com/games/920587237/Adopt-Me"), start + "920587237");
  EXPECT_EQ(JoinLink("roblox.com/de/games/920587237"), start + "920587237");
  EXPECT_EQ(JoinLink("https://www.roblox.com/games/920587237/Adopt-Me?privateServerLinkCode=0123456789"),
            start + "920587237&linkCode=0123456789");
  EXPECT_EQ(JoinLink(std::string("https://www.roblox.com/games/start?placeId=42&gameInstanceId=") + kJob),
            start + "42&gameInstanceId=" + kJob);
  EXPECT_EQ(JoinLink("roblox://experiences/start?placeId=42&linkCode=77"), start + "42&linkCode=77");
  EXPECT_EQ(JoinLink("roblox://placeId=42"), start + "42");
  EXPECT_EQ(JoinLink("https://www.roblox.com/games/920587237#!/game-instances"), start + "920587237");
  EXPECT_EQ(JoinLink("https://www.roblox.com/games/42/X?privateServerLinkCode=77#!/about"), start + "42&linkCode=77");

  EXPECT_FALSE(JoinLink(""));
  EXPECT_FALSE(JoinLink("Adopt Me"));
  EXPECT_FALSE(JoinLink("https://evil.example/games/42")) << "only roblox.com";
  EXPECT_FALSE(JoinLink("https://www.roblox.com.evil.example/games/42"));
  EXPECT_FALSE(JoinLink("https://www.roblox.com/games/42?privateServerLinkCode=a%26b")) << "codes stay link-safe";
  EXPECT_FALSE(JoinLink("0"));
}

TEST_F(ServerHistoryTest, TheJoinsCodesRoundTrip) {
  PastServer server = Server(99, kJob, 1700000000, false);
  server.join_type = "private";
  server.access_code = "9a1f-77";
  server.link_code = "0123";
  ASSERT_TRUE(UpdateServerHistory(file_, [&](ServerList& list) { AddServer(list, server, 20); }));
  const ServerList read = ReadServerHistory(file_);
  ASSERT_EQ(read.size(), 1u);
  EXPECT_EQ(read[0], server);
}

TEST_F(ServerHistoryTest, AMissingFileIsAnEmptyList) { EXPECT_TRUE(ReadServerHistory(file_).empty()); }

TEST_F(ServerHistoryTest, UpdatesRoundTripThroughAPrivateFile) {
  PastServer server = Server(99, kJob, 1700000000);
  server.place_name = "Brookhaven";
  ASSERT_TRUE(UpdateServerHistory(file_, [&](ServerList& list) { AddServer(list, server, 20); }));
  EXPECT_EQ(ReadServerHistory(file_), ServerList{server});
  struct stat info {};
  ASSERT_EQ(::stat(file_.c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777, 0600u);

  ASSERT_TRUE(UpdateServerHistory(file_, [](ServerList& list) { list.clear(); }));
  EXPECT_TRUE(ReadServerHistory(file_).empty());
}

TEST_F(ServerHistoryTest, EntriesThatDoNotParseAreSkipped) {
  Write(R"({"servers": [
    {"place_id": 5, "job_id": "ab-12", "public": true, "last_played": 3, "name": "Kept"},
    {"place_id": "5"},
    {"place_id": -1, "job_id": ""},
    {"place_id": 6, "job_id": "../../etc"},
    {"place_id": 5, "job_id": "ab-12"},
    7
  ]})");
  const ServerList list = ReadServerHistory(file_);
  ASSERT_EQ(list.size(), 1u);
  EXPECT_EQ(list[0].place_name, "Kept");
  EXPECT_TRUE(list[0].public_server);
}

TEST_F(ServerHistoryTest, AFileThatIsNotJsonIsAnEmptyList) {
  Write("not json");
  EXPECT_TRUE(ReadServerHistory(file_).empty());
}

}
}
