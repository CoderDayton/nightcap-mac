// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QBuffer>
#include <QImage>
#include <QTest>
#include <QUrl>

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
        servers->set_fetch([this](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            urls_.push_back(url);
            return fail("nothing to fetch here");
        });
        servers->set_lookup([](std::int64_t place, const std::atomic<bool>&) {
            return session::discord::Place{
                .name = "Place " + std::to_string(place) + " name", .creator = {}, .icon_url = {}};
        });
        return servers;
    }
    // The join service has kOpen and no other server.
    session::PostSignedIn JoinService() {
        return [this](const std::string&, const std::string& body, const std::string&,
                      const std::atomic<bool>&) -> Result<session::SignedInReply> {
            asked_.push_back(body);
            const bool up = body.find(kOpen) != std::string::npos;
            return session::SignedInReply{200, up ? R"({"status":2})" : R"({"status":5})", ""};
        };
    }
    static QString Icon(RecordList& list, int row) {
        return QUrl(list.value(row, "thumbnail").toString()).toLocalFile();
    }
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
    std::vector<std::string> asked_;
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

TEST_F(ServersControllerTest, WatchingFillsAndKeepsTheNamesAndAsksAboutNoServer) {
    Seed();
    auto servers = Controller();
    servers->set_join_post(JoinService());
    servers->setWatching(true);
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->value(0, "name").toString() == "Place 9 name"; }, 5000));
    QTest::qWait(50);
    EXPECT_EQ(session::ReadServerHistory(history_)[0].place_name, "Place 9 name");
    EXPECT_TRUE(asked_.empty()) << "a server is asked about only when rejoined";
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
}

TEST_F(ServersControllerTest, TheLastInviteLinkIsNeverAnOlderServers) {
    Seed();
    auto servers = Controller();
    EXPECT_EQ(servers->lastInviteLink(), "");
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    // The newest is private with no link code; the public one before it has a link of its own.
    EXPECT_EQ(servers->lastInviteLink(), "");
    EXPECT_EQ(servers->list()->value(0, "inviteLink").toString(), "");
    const QString open = servers->list()->value(1, "inviteLink").toString();
    EXPECT_TRUE(open.endsWith(QString("#placeId=7&gameInstanceId=") + kOpen)) << open.toStdString();

    // The game joined another server since.
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
        AddServer(list, {.place_id = 8, .job_id = "dd", .public_server = true, .last_played = 4}, 20);
    }));
    EXPECT_TRUE(servers->lastInviteLink().endsWith("#placeId=8&gameInstanceId=dd")) << "before the list reloads";
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 4; }, 5000));
    EXPECT_TRUE(servers->lastInviteLink().endsWith("#placeId=8&gameInstanceId=dd"));
}

TEST_F(ServersControllerTest, PlaceIconsAreFetchedOnceShrunkAndSharedByBothLists) {
    Seed();
    const fs::path icons = root_ / "thumbnails";
    fs::create_directories(icons);
    std::ofstream(icons / "404.png") << "a place no longer listed";
    QImage big(512, 512, QImage::Format_RGB32);
    big.fill(Qt::red);
    for (int y = 256; y < 512; ++y) {
        for (int x = 0; x < 512; ++x) big.setPixel(x, y, qRgb(0, 0, 255));
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    ASSERT_TRUE(big.save(&buffer, "PNG"));

    auto servers = Controller();
    servers->set_thumbnail_dir(icons);
    int icon_fetches = 0;
    servers->set_fetch([&](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        if (url.find("rbxcdn.com") != std::string::npos) {
            ++icon_fetches;
            return png.toStdString();
        }
        return fail("not an icon");
    });
    servers->set_lookup([](std::int64_t place, const std::atomic<bool>&) {
        return session::discord::Place{
            .name = "Named",
            .creator = {},
            .icon_url =
                place == 7 ? "https://tr.rbxcdn.com/abc/512/512/Image/Png" : "https://example.com?.rbxcdn.com/9.png"};
    });
    servers->setWatching(true);
    servers->load();
    const QString seven = QString::fromStdString((icons / "place-7.png").string());
    ASSERT_TRUE(QTest::qWaitFor([&] { return Icon(*servers->list(), 1) == seven; }, 5000));
    EXPECT_EQ(Icon(*servers->list(), 2), seven) << "one icon per place";
    EXPECT_EQ(Icon(*servers->recent(), 0), seven);
    EXPECT_EQ(servers->list()->value(0, "thumbnail").toString(), "") << "only Roblox's image CDN is asked";
    EXPECT_EQ(icon_fetches, 1);
    const QImage cached(seven);
    EXPECT_EQ(cached.width(), 128);
    EXPECT_EQ(qAlpha(cached.pixel(0, 0)), 0) << "the corners are cut in the file";
    EXPECT_EQ(cached.pixelColor(64, 10), QColor(Qt::red)) << "top stays on top";
    EXPECT_EQ(cached.pixelColor(64, 118), QColor(Qt::blue));
    EXPECT_FALSE(fs::exists(icons / "404.png"));

    // The next launcher start shows the cached icon without asking.
    auto again = Controller();
    again->set_thumbnail_dir(icons);
    again->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return again->list()->count() == 3; }, 5000));
    EXPECT_EQ(Icon(*again->list(), 1), seven);
    EXPECT_TRUE(urls_.empty());
}

TEST_F(ServersControllerTest, AStaleIconIsFetchedAgainUnderANewUrlAndAFreshOneCostsNoCheck) {
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
        AddServer(list,
                  {.place_id = 7,
                   .job_id = kOpen,
                   .public_server = true,
                   .last_played = 1,
                   .place_name = "Seven",
                   .icon_url = "https://tr.rbxcdn.com/abc/512/512/Image/Png"},
                  20);
    }));
    const fs::path icons = root_ / "thumbnails";
    fs::create_directories(icons);
    QImage old(128, 128, QImage::Format_RGB32);
    old.fill(Qt::blue);
    ASSERT_TRUE(old.save(QString::fromStdString((icons / "place-7.png").string())));
    fs::last_write_time(icons / "place-7.png", fs::file_time_type::clock::now() - std::chrono::days(8));
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    ASSERT_TRUE(old.save(&buffer, "PNG"));

    int icon_fetches = 0;
    const auto counting = [&](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
        ++icon_fetches;
        return png.toStdString();
    };
    auto servers = Controller();
    servers->set_thumbnail_dir(icons);
    servers->set_fetch(counting);
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 1; }, 5000));
    const QString stale = servers->list()->value(0, "thumbnail").toString();
    EXPECT_FALSE(stale.isEmpty()) << "the stale icon shows until the new one arrives";
    servers->setWatching(true);
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->value(0, "thumbnail").toString() != stale; }, 5000));
    EXPECT_EQ(icon_fetches, 1);

    auto again = Controller();
    again->set_thumbnail_dir(icons);
    again->set_fetch(counting);
    bool checked = false;
    QObject::connect(again.get(), &ServersController::changed, [&] { checked = checked || again->checking(); });
    again->setWatching(true);
    again->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return again->list()->count() == 1; }, 5000));
    QTest::qWait(50);
    EXPECT_FALSE(checked) << "named and fresh: nothing to ask";
    EXPECT_EQ(icon_fetches, 1);
}

TEST_F(ServersControllerTest, EachIconShowsWhenItArrivesWhileASlowOneStillLoads) {
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
        AddServer(list,
                  {.place_id = 7,
                   .job_id = kGone,
                   .last_played = 1,
                   .place_name = "Slow",
                   .icon_url = "https://tr.rbxcdn.com/slow/Png"},
                  20);
        AddServer(list,
                  {.place_id = 9,
                   .job_id = kOpen,
                   .last_played = 2,
                   .place_name = "Quick",
                   .icon_url = "https://tr.rbxcdn.com/quick/Png"},
                  20);
    }));
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::green);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    ASSERT_TRUE(image.save(&buffer, "PNG"));
    std::atomic<bool> release{false};
    auto servers = Controller();
    servers->set_thumbnail_dir(root_ / "thumbnails");
    servers->set_fetch([&](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
        while (url.find("slow") != std::string::npos && !release && !cancel)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return png.toStdString();
    });
    servers->setWatching(true);
    servers->load();
    // Newest first: row 0 is place 9, row 1 the slow place 7.
    ASSERT_TRUE(QTest::qWaitFor([&] { return !Icon(*servers->list(), 0).isEmpty(); }, 5000));
    EXPECT_FALSE(servers->list()->value(0, "thumbnailLoading").toBool());
    EXPECT_TRUE(servers->list()->value(1, "thumbnailLoading").toBool()) << "the slow one shows a spinner";
    EXPECT_TRUE(Icon(*servers->list(), 1).isEmpty());
    release = true;
    ASSERT_TRUE(QTest::qWaitFor([&] { return !Icon(*servers->list(), 1).isEmpty(); }, 5000));
    EXPECT_FALSE(servers->list()->value(1, "thumbnailLoading").toBool());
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
    servers->set_lookup([&asked](std::int64_t, const std::atomic<bool>& cancel) {
        asked = true;
        for (int i = 0; i < 1000 && !cancel; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return session::discord::Place{};
    });
    servers->setWatching(true);
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return asked.load(); }, 5000));
    const auto start = std::chrono::steady_clock::now();
    servers->clear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 0; }, 5000));
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2))
        << "the check is cancelled, not waited out";
    EXPECT_TRUE(session::ReadServerHistory(history_).empty());
}

TEST_F(ServersControllerTest, RejoinAsksNothingWhenTheSettingIsOff) {
    Seed("launcher:\n  check_servers: false\n");
    auto servers = Controller();
    servers->set_join_post(JoinService());
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    servers->rejoin(2);
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), std::string("roblox://experiences/start?placeId=7&gameInstanceId=") + kGone + "\n");
    EXPECT_TRUE(asked_.empty());
}

TEST_F(ServersControllerTest, RejoinOpensTheServerAndAShutDownOneOpensThePlace) {
    Seed();
    auto servers = Controller();
    launch_->set_settle(std::chrono::milliseconds(1));
    servers->set_join_post(JoinService());
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));

    servers->rejoin(1);
    EXPECT_TRUE(servers->joining());
    servers->rejoin(1);
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(asked_.size(), 1u) << "a second click while asking does nothing";
    EXPECT_EQ(Args(), std::string("roblox://experiences/start?placeId=7&gameInstanceId=") + kOpen + "\n");
    ASSERT_TRUE(QTest::qWaitFor([&] { return !launch_->starting(); }, 5000));

    fs::remove(root_ / "args");
    servers->rejoin(2);
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), "roblox://experiences/start?placeId=7\n");
    EXPECT_FALSE(servers->joining());
}

TEST_F(ServersControllerTest, RejoinStartsNothingIfTheGameCannotStartOnceAsked) {
    Seed();
    auto servers = Controller();
    servers->set_join_post(JoinService());
    bool can_start = true;
    servers->set_can_join([&] { return can_start; });
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    servers->rejoin(1);
    can_start = false;
    ASSERT_TRUE(QTest::qWaitFor([&] { return !servers->joining(); }, 5000));
    QTest::qWait(50);
    EXPECT_FALSE(fs::exists(root_ / "args"));
    EXPECT_FALSE(servers->error().isEmpty());
}

TEST_F(ServersControllerTest, AShareLinkJoinsTheServerItResolvesTo) {
    Seed();
    auto servers = Controller();
    launch_->set_settle(std::chrono::milliseconds(1));
    std::vector<std::string> posted;
    servers->set_share_post([&](const std::string&, const std::string& body, const std::string&,
                                const std::atomic<bool>&) -> Result<session::SignedInReply> {
        posted.push_back(body);
        return session::SignedInReply{
            200, R"({"privateServerInviteData":{"status":"Valid","universeId":42,"linkCode":"77"}})", ""};
    });
    servers->set_fetch([](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
        return std::string(R"({"data":[{"rootPlaceId":920587237}]})");
    });
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));

    EXPECT_TRUE(servers->join("https://www.roblox.com/share?code=4f2a&type=Server"));
    EXPECT_TRUE(servers->joining());
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), "roblox://experiences/start?placeId=920587237&linkCode=77\n");
    EXPECT_EQ(posted.size(), 1u);
    EXPECT_FALSE(servers->joining());
    EXPECT_EQ(servers->error(), "");
}

TEST_F(ServersControllerTest, AShareLinkThatCannotResolveSaysWhyAndStartsNothing) {
    Seed();
    auto servers = Controller();
    servers->set_share_post(
        [](const std::string&, const std::string&, const std::string&,
           const std::atomic<bool>&) -> Result<session::SignedInReply> { return session::SignedInReply{401, "", ""}; });
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));

    EXPECT_TRUE(servers->join("https://www.roblox.com/share?code=4f2a&type=Server"));
    ASSERT_TRUE(QTest::qWaitFor([&] { return !servers->joining(); }, 5000));
    EXPECT_TRUE(servers->error().contains("Sign in")) << servers->error().toStdString();
    QTest::qWait(50);
    EXPECT_FALSE(fs::exists(root_ / "args"));

    auto offline = std::make_unique<ServersController>(history_, config_, launch_.get());
    EXPECT_TRUE(offline->join("https://www.roblox.com/share?code=4f2a&type=Server"));
    offline->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return !offline->joining(); }, 5000));
    EXPECT_FALSE(offline->error().isEmpty()) << "no network here, said rather than silently dropped";
}

TEST_F(ServersControllerTest, AShareLinkGivenBeforeTheListLoadsJoinsOnceItHas) {
    Seed();
    // As in the launcher, the clients that resolve share links only exist once the list has loaded.
    auto servers = std::make_unique<ServersController>(history_, config_, launch_.get());
    launch_->set_settle(std::chrono::milliseconds(1));
    EXPECT_TRUE(servers->join("https://www.roblox.com/share?code=4f2a&type=Server"));
    EXPECT_TRUE(servers->joining());
    EXPECT_EQ(servers->error(), "");

    servers->set_share_post([](const std::string&, const std::string&, const std::string&,
                               const std::atomic<bool>&) -> Result<session::SignedInReply> {
        return session::SignedInReply{
            200, R"({"privateServerInviteData":{"status":"Valid","universeId":42,"linkCode":"77"}})", ""};
    });
    servers->set_fetch([](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
        return std::string(R"({"data":[{"rootPlaceId":920587237}]})");
    });
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), "roblox://experiences/start?placeId=920587237&linkCode=77\n");
}

TEST_F(ServersControllerTest, AShareLinkStartsNothingIfTheGameCannotStartOnceResolved) {
    Seed();
    auto servers = Controller();
    servers->set_share_post([](const std::string&, const std::string&, const std::string&,
                               const std::atomic<bool>&) -> Result<session::SignedInReply> {
        return session::SignedInReply{
            200, R"({"privateServerInviteData":{"status":"Valid","universeId":42,"linkCode":"77"}})", ""};
    });
    servers->set_fetch([](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
        return std::string(R"({"data":[{"rootPlaceId":920587237}]})");
    });
    bool can_start = true;
    servers->set_can_join([&] { return can_start; });
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));

    EXPECT_TRUE(servers->join("https://www.roblox.com/share?code=4f2a&type=Server"));
    can_start = false;  // An update starts downloading while the link resolves.
    ASSERT_TRUE(QTest::qWaitFor([&] { return !servers->joining(); }, 5000));
    QTest::qWait(50);
    EXPECT_FALSE(fs::exists(root_ / "args"));
    EXPECT_FALSE(servers->error().isEmpty());
}

TEST_F(ServersControllerTest, RemoveAndClearWriteTheFile) {
    Seed();
    const fs::path play_time = session::PlayTimeFile(history_.parent_path());
    ASSERT_TRUE(session::AddPlayTime(play_time, 7, 600, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    servers->remove(0);
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 2; }, 5000));
    EXPECT_EQ(session::ReadServerHistory(history_).size(), 2u);
    EXPECT_EQ(session::ReadPlayTime(play_time).size(), 1u) << "removing one server keeps the game's time";
    servers->clear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 0; }, 5000));
    EXPECT_TRUE(session::ReadServerHistory(history_).empty());
    EXPECT_TRUE(session::ReadPlayTime(play_time).empty());
}

TEST_F(ServersControllerTest, UndoPutsBackAClearedHistoryAndItsPlayTime) {
    Seed();
    const fs::path play_time = session::PlayTimeFile(history_.parent_path());
    ASSERT_TRUE(session::AddPlayTime(play_time, 7, 600, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    EXPECT_FALSE(servers->canUndoClear());
    servers->clear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->canUndoClear(); }, 5000));
    EXPECT_EQ(servers->list()->count(), 0);

    servers->undoClear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    EXPECT_FALSE(servers->canUndoClear());
    const session::ServerList restored = session::ReadServerHistory(history_);
    ASSERT_EQ(restored.size(), 3u);
    EXPECT_EQ(restored[0].job_id, "cc") << "in the order they were played";
    const session::PlayTimes times = session::ReadPlayTime(play_time);
    ASSERT_TRUE(times.contains(7));
    EXPECT_EQ(times.at(7).seconds, 600);
    EXPECT_EQ(times.at(7).last_played, 2);
}

TEST_F(ServersControllerTest, UndoKeepsWhatWasPlayedSinceTheClear) {
    Seed();
    const fs::path play_time = session::PlayTimeFile(history_.parent_path());
    ASSERT_TRUE(session::AddPlayTime(play_time, 7, 600, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    servers->clear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->canUndoClear(); }, 5000));
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
        AddServer(list, {.place_id = 7, .job_id = kOpen, .public_server = true, .last_played = 5}, 20);
    }));
    ASSERT_TRUE(session::AddPlayTime(play_time, 7, 60, 5));

    servers->undoClear();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    const session::ServerList restored = session::ReadServerHistory(history_);
    ASSERT_EQ(restored.size(), 3u) << "the server played again is listed once";
    EXPECT_EQ(restored[0].job_id, kOpen);
    EXPECT_EQ(restored[0].last_played, 5);
    EXPECT_EQ(session::ReadPlayTime(play_time).at(7).seconds, 660);
}

TEST_F(ServersControllerTest, RowsShowWhereTheServerIsAndTheTimeInItsGame) {
    Seed();
    ASSERT_TRUE(session::UpdateServerHistory(history_, [](session::ServerList& list) {
        for (PastServer& server : list) {
            if (server.place_id == 9) server.region = "Frankfurt, Germany";
        }
    }));
    ASSERT_TRUE(session::AddPlayTime(session::PlayTimeFile(history_.parent_path()), 7, 3 * 3600 + 40 * 60, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    EXPECT_EQ(servers->list()->value(0, "region").toString(), "Frankfurt, Germany");
    EXPECT_EQ(servers->list()->value(0, "playTime").toString(), "") << "no time counted in place 9";
    EXPECT_EQ(servers->list()->value(1, "playTime").toString(), "3 h 40 min");
    EXPECT_EQ(servers->list()->value(2, "playTime").toString(), "3 h 40 min") << "the game's total on each server";
    EXPECT_EQ(servers->recent()->value(0, "playTime").toString(), "3 h 40 min");
    EXPECT_FALSE(servers->historyOff());
}

TEST_F(ServersControllerTest, PlayTimeHidesWhenTheSettingIsOff) {
    Seed("launcher:\n  play_time: false\n");
    ASSERT_TRUE(session::AddPlayTime(session::PlayTimeFile(history_.parent_path()), 7, 3600, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->list()->count() == 3; }, 5000));
    EXPECT_EQ(servers->list()->value(1, "playTime").toString(), "");
}

TEST_F(ServersControllerTest, NoHistoryKeptListsNothing) {
    Seed("launcher:\n  server_history: 0\n");
    const fs::path play_time = session::PlayTimeFile(history_.parent_path());
    ASSERT_TRUE(session::AddPlayTime(play_time, 7, 600, 2));
    auto servers = Controller();
    servers->load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return servers->historyOff(); }, 5000));
    ASSERT_TRUE(QTest::qWaitFor([&] { return session::ReadServerHistory(history_).empty(); }, 5000));
    ASSERT_TRUE(QTest::qWaitFor([&] { return !fs::exists(play_time); }, 5000)) << "0 keeps no play time either";
    EXPECT_EQ(servers->list()->count(), 0);
    EXPECT_EQ(servers->recent()->count(), 0);
}

TEST(ServersAgoTest, RecentTimesReadAsAgo) {
    EXPECT_EQ(ServersController::Ago(1000, 1030), "Just now");
    EXPECT_EQ(ServersController::Ago(1000, 1000 + 5 * 60), "5 min ago");
    EXPECT_EQ(ServersController::Ago(1000, 1000 + 3 * 3600), "3 h ago");
    EXPECT_EQ(ServersController::Ago(1000, 1000 + 30 * 3600), "Yesterday");
    EXPECT_EQ(ServersController::Ago(1000, 1000 + 4 * 86400), "4 days ago");
    EXPECT_EQ(ServersController::Ago(0, 1000), "");
}

TEST(ServersAgoTest, PlayTimeReadsInHoursAndMinutes) {
    EXPECT_EQ(ServersController::PlayedFor(59), "");
    EXPECT_EQ(ServersController::PlayedFor(60), "1 min");
    EXPECT_EQ(ServersController::PlayedFor(59 * 60), "59 min");
    EXPECT_EQ(ServersController::PlayedFor(3600), "1 h");
    EXPECT_EQ(ServersController::PlayedFor(3600 + 5 * 60), "1 h 5 min");
    EXPECT_EQ(ServersController::PlayedFor(10 * 3600 + 59 * 60), "10 h");
}

}
}
