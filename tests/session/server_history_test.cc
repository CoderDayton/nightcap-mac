// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_history.h"

#include <sys/stat.h>

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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

TEST(ServerListTest, ARepeatVisitKeepsTheRegionUntilANewOneIsFound) {
    ServerList list;
    PastServer first = Server(1, kJob, 10);
    first.region = "Frankfurt, Germany";
    AddServer(list, first, 20);
    AddServer(list, Server(1, kJob, 12), 20);
    EXPECT_EQ(list[0].region, "Frankfurt, Germany");
    PastServer moved = Server(1, kJob, 13);
    moved.region = "Paris, France";
    AddServer(list, moved, 20);
    EXPECT_EQ(list[0].region, "Paris, France");
    AddServer(list, Server(1, "aa-bb", 14), 20);
    EXPECT_EQ(list[0].region, "") << "another server of the place may be elsewhere";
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

TEST(ServerListTest, InviteLinksNeverCarryAnAccessCode) {
    EXPECT_EQ(InviteLink(Server(42, kJob)),
              std::string("https://coderdayton.github.io/nightcap/join.html#placeId=42&gameInstanceId=") + kJob);
    EXPECT_EQ(InviteLink(Server(42, "")), "") << "no server to name";

    PastServer closed = Server(42, kJob, 1, false);
    EXPECT_EQ(InviteLink(closed), "");
    closed.access_code = "9a1f";
    for (const char* type : {"private", "reserved", "teleport-reserved", ""}) {
        for (const bool is_public : {false, true}) {
            closed.join_type = type;
            closed.public_server = is_public;
            EXPECT_EQ(InviteLink(closed), "") << type;
        }
    }
    closed.join_type = "private";
    closed.link_code = "0123";
    EXPECT_EQ(InviteLink(closed), "https://www.roblox.com/games/42?privateServerLinkCode=0123");
    closed.join_type = "reserved";
    EXPECT_EQ(InviteLink(closed), "");
}

TEST(ServerListTest, APastedInviteLinkJoinsLikeRejoin) {
    const PastServer open = Server(42, kJob);
    EXPECT_EQ(JoinLink(InviteLink(open)), RejoinLink(open));
    PastServer closed = Server(42, kJob, 1, false);
    closed.join_type = "private";
    closed.access_code = "9a1f";
    closed.link_code = "0123";
    EXPECT_EQ(JoinLink(InviteLink(closed)), RejoinLink(closed));

    const std::string page(kJoinPage);
    EXPECT_EQ(JoinLink(page + "#placeId=42"), "roblox://experiences/start?placeId=42");
    EXPECT_FALSE(JoinLink(page));
    EXPECT_FALSE(JoinLink(page + "#gameInstanceId=" + kJob));
    EXPECT_FALSE(JoinLink(page + "#placeId=42&gameInstanceId=a%26b"));
    EXPECT_FALSE(JoinLink("https://evil.example/nightcap/join.html#placeId=42"));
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

TEST(ServerListTest, ServerShareLinksGiveTheirCode) {
    EXPECT_EQ(ServerShareCode("https://www.roblox.com/share?code=4f2a9c0d1e&type=Server"), "4f2a9c0d1e");
    EXPECT_EQ(ServerShareCode(" roblox.com/share?type=server&code=4f2a "), "4f2a");
    EXPECT_EQ(ServerShareCode("https://roblox.com/share/?code=4f2a&type=Server&stamp=1"), "4f2a");

    EXPECT_FALSE(ServerShareCode("https://www.roblox.com/share?code=4f2a&type=ExperienceInvite"))
        << "other share kinds are not servers";
    EXPECT_FALSE(ServerShareCode("https://www.roblox.com/share?type=Server"));
    EXPECT_FALSE(ServerShareCode("https://evil.example/share?code=4f2a&type=Server"));
    EXPECT_FALSE(ServerShareCode("https://www.roblox.com/share?code=a%26b&type=Server")) << "codes stay link-safe";
    EXPECT_FALSE(JoinLink("https://www.roblox.com/share?code=4f2a&type=Server")) << "no place without resolving";
}

constexpr std::atomic<bool> kGo{false};

// Roblox's share-link and games APIs, answering as roblox.com does.
struct ShareRoblox {
    std::string invite = R"({"privateServerInviteData":{"status":"Valid","universeId":42,"linkCode":"77"}})";
    std::string games = R"({"data":[{"id":42,"rootPlaceId":920587237}]})";
    bool asks_for_token = true;
    long status = 200;
    std::vector<std::string> posts;
    std::vector<std::string> tokens;
    std::vector<std::string> fetched;

    PostSignedIn post() {
        return [this](const std::string& url, const std::string& body, const std::string& token,
                      const std::atomic<bool>&) -> Result<SignedInReply> {
            posts.push_back(url + " " + body);
            tokens.push_back(token);
            if (asks_for_token && token.empty()) return SignedInReply{403, "", "t0ken"};
            return SignedInReply{status, status == 200 ? invite : "", ""};
        };
    }
    FetchText fetch() {
        return [this](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            fetched.push_back(url);
            return games;
        };
    }
};

TEST(ServerShareTest, AShareCodeResolvesToItsServersLink) {
    ShareRoblox roblox;
    const Result<std::string> link = ResolveServerShare("4f2a", roblox.post(), roblox.fetch(), kGo);
    ASSERT_TRUE(link) << link.error().message;
    EXPECT_EQ(*link, "roblox://experiences/start?placeId=920587237&linkCode=77");
    ASSERT_EQ(roblox.posts.size(), 2u) << "one retry with the token Roblox asks for";
    EXPECT_EQ(roblox.posts[0],
              R"(https://apis.roblox.com/sharelinks/v1/resolve-link {"linkId":"4f2a","linkType":"Server"})");
    EXPECT_EQ(roblox.tokens, (std::vector<std::string>{"", "t0ken"}));
    EXPECT_EQ(roblox.fetched, (std::vector<std::string>{"https://games.roblox.com/v1/games?universeIds=42"}));
}

TEST(ServerShareTest, AnExpiredInviteStillJoinsAsOnRobloxCom) {
    ShareRoblox roblox;
    roblox.invite = R"({"privateServerInviteData":{"status":"Expired","universeId":42,"linkCode":"77"}})";
    EXPECT_TRUE(ResolveServerShare("4f2a", roblox.post(), roblox.fetch(), kGo));
}

TEST(ServerShareTest, ALinkThatCannotJoinSaysWhy) {
    ShareRoblox invalid;
    invalid.invite = R"({"privateServerInviteData":{"status":"Invalid","universeId":42,"linkCode":"77"}})";
    const Result<std::string> dead = ResolveServerShare("4f2a", invalid.post(), invalid.fetch(), kGo);
    ASSERT_FALSE(dead);
    EXPECT_NE(dead.error().message.find("no longer"), std::string::npos) << dead.error().message;
    EXPECT_TRUE(invalid.fetched.empty());

    ShareRoblox signed_out;
    signed_out.status = 401;
    const Result<std::string> refused = ResolveServerShare("4f2a", signed_out.post(), signed_out.fetch(), kGo);
    ASSERT_FALSE(refused);
    EXPECT_NE(refused.error().message.find("Sign in"), std::string::npos) << refused.error().message;

    ShareRoblox unsafe;
    unsafe.invite = R"({"privateServerInviteData":{"status":"Valid","universeId":42,"linkCode":"7&x=1"}})";
    EXPECT_FALSE(ResolveServerShare("4f2a", unsafe.post(), unsafe.fetch(), kGo)) << "codes stay link-safe";

    ShareRoblox placeless;
    placeless.games = R"({"data":[]})";
    EXPECT_FALSE(ResolveServerShare("4f2a", placeless.post(), placeless.fetch(), kGo));

    ShareRoblox stubborn;
    stubborn.status = 403;
    const Result<std::string> denied = ResolveServerShare("4f2a", stubborn.post(), stubborn.fetch(), kGo);
    ASSERT_FALSE(denied);
    EXPECT_EQ(stubborn.posts.size(), 2u) << "no second retry";
}

TEST_F(ServerHistoryTest, TheJoinsCodesRoundTrip) {
    PastServer server = Server(99, kJob, 1700000000, false);
    server.region = "Ashburn, United States";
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
    struct stat info{};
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

TEST_F(ServerHistoryTest, PlayTimeAddsUpPerPlaceInAPrivateFile) {
    const fs::path file = PlayTimeFile(root_ / "state");
    EXPECT_TRUE(ReadPlayTime(file).empty());
    ASSERT_TRUE(AddPlayTime(file, 42, 600, 100));
    ASSERT_TRUE(AddPlayTime(file, 7, 30, 150));
    ASSERT_TRUE(AddPlayTime(file, 42, 60, 200));
    ASSERT_TRUE(AddPlayTime(file, 42, 0, 300)) << "nothing to add is not an error";
    ASSERT_TRUE(AddPlayTime(file, -1, 60, 300));
    const PlayTimes times = ReadPlayTime(file);
    ASSERT_EQ(times.size(), 2u);
    EXPECT_EQ(times.at(42).seconds, 660);
    EXPECT_EQ(times.at(42).last_played, 200);
    EXPECT_EQ(times.at(7).seconds, 30);
    struct stat info{};
    ASSERT_EQ(::stat(file.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);

    ASSERT_TRUE(ClearPlayTime(file));
    EXPECT_TRUE(ReadPlayTime(file).empty());
}

TEST_F(ServerHistoryTest, PlayTimeKeepsTheMostRecentPlaces) {
    const fs::path file = PlayTimeFile(root_ / "state");
    for (std::int64_t place = 1; place <= static_cast<std::int64_t>(kPlayTimeKeep) + 2; ++place) {
        ASSERT_TRUE(AddPlayTime(file, place, 60, place));
    }
    const PlayTimes times = ReadPlayTime(file);
    EXPECT_EQ(times.size(), kPlayTimeKeep);
    EXPECT_FALSE(times.contains(1));
    EXPECT_FALSE(times.contains(2));
    EXPECT_TRUE(times.contains(3));
}

TEST(PlayClockTest, LapsAddUpToTheTimePlayedInEachPlace) {
    using std::chrono::seconds;
    const PlayClock::Clock::time_point t0{};
    PlayClock clock;
    EXPECT_FALSE(clock.Stop(t0)) << "nothing running";
    EXPECT_FALSE(clock.Start(42, t0));
    EXPECT_TRUE(clock.running());
    EXPECT_FALSE(clock.Due(t0 + seconds(299)));
    const auto first = clock.Due(t0 + seconds(300) + std::chrono::milliseconds(700));
    ASSERT_TRUE(first);
    EXPECT_EQ(first->place_id, 42);
    EXPECT_EQ(first->seconds, 300);
    // The 700 ms left over count toward the next lap.
    const auto teleport = clock.Start(7, t0 + seconds(400) + std::chrono::milliseconds(400));
    ASSERT_TRUE(teleport);
    EXPECT_EQ(teleport->place_id, 42);
    EXPECT_EQ(teleport->seconds, 100);
    const auto left = clock.Stop(t0 + seconds(460) + std::chrono::milliseconds(400));
    ASSERT_TRUE(left);
    EXPECT_EQ(left->place_id, 7);
    EXPECT_EQ(left->seconds, 60);
    EXPECT_FALSE(clock.running());
    EXPECT_FALSE(clock.Stop(t0 + seconds(500)));
    EXPECT_FALSE(clock.Start(0, t0 + seconds(500))) << "no place, no count";
    EXPECT_FALSE(clock.running());
}

TEST_F(ServerHistoryTest, PlayTimeSkipsEntriesThatDoNotParse) {
    const fs::path file = PlayTimeFile(root_ / "state");
    fs::create_directories(file.parent_path());
    std::ofstream(file) << R"({"places": [
    {"place_id": 5, "seconds": 90, "last_played": 3},
    {"place_id": 6, "seconds": -4},
    {"place_id": "7", "seconds": 9},
    8
  ]})";
    const PlayTimes times = ReadPlayTime(file);
    ASSERT_EQ(times.size(), 1u);
    EXPECT_EQ(times.at(5).seconds, 90);
}

std::string Contents(const fs::path& file) {
    std::ifstream in(file);
    return {std::istreambuf_iterator<char>(in), {}};
}

TEST_F(ServerHistoryTest, AnUpdateSetsABrokenFileAsideInsteadOfErasingIt) {
    Write("{\"servers\": [ cut short");
    ASSERT_TRUE(UpdateServerHistory(file_, [](ServerList& list) { AddServer(list, Server(1, kJob), 20); }));
    EXPECT_EQ(Contents(file_.string() + ".bad"), "{\"servers\": [ cut short");
    ASSERT_EQ(ReadServerHistory(file_).size(), 1u);
}

TEST_F(ServerHistoryTest, AnUpdateLeavesAFileItCannotReadAlone) {
    const fs::path real = root_ / "elsewhere.json";
    std::ofstream(real) << "kept";
    fs::create_directories(file_.parent_path());
    fs::create_symlink(real, file_);
    EXPECT_FALSE(UpdateServerHistory(file_, [](ServerList& list) { AddServer(list, Server(1, kJob), 20); }));
    EXPECT_TRUE(fs::is_symlink(file_));
    EXPECT_EQ(Contents(real), "kept");
}

TEST_F(ServerHistoryTest, PlayTimeSetsABrokenFileAsideAndLeavesAnUnreadableOneAlone) {
    const fs::path file = PlayTimeFile(root_ / "state");
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "{\"places\": [";
    ASSERT_TRUE(AddPlayTime(file, 42, 60, 1));
    EXPECT_EQ(Contents(file.string() + ".bad"), "{\"places\": [");
    EXPECT_EQ(ReadPlayTime(file).at(42).seconds, 60);

    const fs::path real = root_ / "elsewhere.json";
    std::ofstream(real) << "kept";
    fs::remove(file);
    fs::create_symlink(real, file);
    EXPECT_FALSE(AddPlayTime(file, 42, 60, 2));
    EXPECT_EQ(Contents(real), "kept");
}

}
}
