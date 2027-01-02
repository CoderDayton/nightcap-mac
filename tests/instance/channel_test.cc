// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/channel.h"

#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/base/fd.h"
#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::TempDir;

sockaddr_un address_of(const fs::path& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, path.c_str(), sizeof address.sun_path - 1);
    return address;
}

int raw_request(const InstanceDir& dir, const std::string& packet) {
    UniqueFd client(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
    const sockaddr_un address = address_of(dir.channel_path());
    if (::connect(client.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) return -1;
    if (::send(client.get(), packet.data(), packet.size(), MSG_NOSIGNAL) < 0) return -2;
    char reply[16] = {};
    const ssize_t received = ::recv(client.get(), reply, sizeof reply, 0);
    if (received < 5 || std::string_view(reply, 4) != "NCI1") return -3;
    return static_cast<unsigned char>(reply[4]);
}

UniqueFd bind_socket(const fs::path& path) {
    UniqueFd bound(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
    const sockaddr_un address = address_of(path);
    EXPECT_EQ(::bind(bound.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address), 0);
    return bound;
}

class ChannelTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto made = InstanceDir::at(temp_.path() / "instance");
        ASSERT_TRUE(made) << made.error().message;
        dir_.emplace(std::move(*made));
    }

    std::shared_ptr<Channel> start(ChannelOptions options = {}, std::optional<std::string> first = {}) {
        auto started = Channel::start(*dir_, std::move(options), std::move(first));
        EXPECT_TRUE(started) << started.error().message;
        return started ? *started : nullptr;
    }

    TempDir temp_;
    std::optional<InstanceDir> dir_;
};

TEST_F(ChannelTest, StudiosTakesPlaceFilesAndNoLinks) {
    ChannelOptions options;
    options.opens = is_roblox_place_path;
    const auto channel = start(std::move(options), "/first.rbxl");
    ASSERT_NE(channel, nullptr);
    EXPECT_TRUE(send_place(*dir_, "/home/u/My Place.rbxlx"));
    EXPECT_FALSE(send_place(*dir_, "relative.rbxl"));
    EXPECT_FALSE(send_place(*dir_, "/home/u/model.rbxm"));
    EXPECT_FALSE(send_link(*dir_, "roblox://experiences/start?placeId=1"));
    EXPECT_EQ(channel->take_links(), (std::vector<std::string>{"/first.rbxl", "/home/u/My Place.rbxlx"}));
}

TEST_F(ChannelTest, StudioTakesItsSignInAndThePlayerDoesNot) {
    const std::string sign_in = "roblox-studio-auth:/?code=c&state=s";
    {
        ChannelOptions options;
        options.opens = opens_in_studio;
        const auto studio = start(std::move(options));
        ASSERT_NE(studio, nullptr);
        EXPECT_TRUE(send_link(*dir_, sign_in));
        EXPECT_FALSE(send_link(*dir_, "roblox://experiences/start?placeId=1"));
        EXPECT_EQ(studio->take_links(), std::vector<std::string>{sign_in});
    }
    const auto player = start();
    ASSERT_NE(player, nullptr);
    EXPECT_FALSE(send_link(*dir_, sign_in));
}

TEST_F(ChannelTest, ASignInsAnswerReachesTheStudioThatAsked) {
    const auto asking = [&](const std::string& state) {
        ChannelOptions options;
        options.opens = is_studio_sign_in_link;
        options.sign_in_key = studio_sign_in_key("https://authorize.roblox.com/?state=" + state);
        return start(std::move(options));
    };
    ChannelOptions options;
    options.opens = opens_in_studio;
    const auto first = start(std::move(options));
    auto second = asking("two");
    const auto third = asking("three");
    ASSERT_TRUE(first && second && third);

    const std::string answer = "roblox-studio-auth:/?code=c&state=two";
    EXPECT_TRUE(send_link(*dir_, answer));
    EXPECT_EQ(second->take_links(), std::vector<std::string>{answer});
    EXPECT_EQ(third->pending_links(), 0u);
    EXPECT_EQ(first->pending_links(), 0u);

    second.reset();
    EXPECT_TRUE(send_link(*dir_, answer));
    EXPECT_EQ(first->take_links(), std::vector<std::string>{answer});
}

TEST_F(ChannelTest, OldSignInsAreRemovedAndNothingElse) {
    const auto studio = start();
    const fs::path old = dir_->sign_in_path("123456789");
    {
        const UniqueFd left = bind_socket(old);
    }
    std::ofstream(dir_->sockets() / "in-a-file") << "kept";
    ASSERT_TRUE(fs::exists(old));
    remove_old_sign_ins(*dir_);
    EXPECT_FALSE(fs::exists(old));
    EXPECT_TRUE(fs::exists(dir_->sockets() / "in-a-file"));
    EXPECT_TRUE(fs::exists(dir_->channel_path()));
}

TEST_F(ChannelTest, ThePlayersTakesNoPlaceFiles) {
    const auto channel = start();
    ASSERT_NE(channel, nullptr);
    EXPECT_FALSE(send_place(*dir_, "/home/u/a.rbxl"));
    EXPECT_EQ(channel->pending_links(), 0u);
}

TEST_F(ChannelTest, LinksArriveInOrder) {
    const auto channel = start();
    ASSERT_TRUE(channel);
    for (const char* link : {"roblox://one", "roblox-player:two", "ROBLOX:three"}) {
        const Result<void> sent = send_link(*dir_, link);
        ASSERT_TRUE(sent) << sent.error().message;
    }
    EXPECT_EQ(channel->pending_links(), 3u);
    EXPECT_EQ(channel->take_links(), (std::vector<std::string>{"roblox://one", "roblox-player:two", "ROBLOX:three"}));
    EXPECT_TRUE(channel->take_links().empty());
    EXPECT_EQ(channel->pending_links(), 0u);
}

TEST_F(ChannelTest, TheFirstLinkComesFirst) {
    const auto channel = start({}, std::string("roblox:first"));
    ASSERT_TRUE(channel);
    ASSERT_TRUE(send_link(*dir_, "roblox:second"));
    EXPECT_EQ(channel->take_links(), (std::vector<std::string>{"roblox:first", "roblox:second"}));
}

TEST_F(ChannelTest, ReportsAFullQueue) {
    ChannelOptions options;
    options.maximum_pending_links = 2;
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    ASSERT_TRUE(send_link(*dir_, "roblox:1"));
    ASSERT_TRUE(send_link(*dir_, "roblox:2"));
    const Result<void> third = send_link(*dir_, "roblox:3");
    ASSERT_FALSE(third);
    EXPECT_NE(third.error().message.find("too many links"), std::string::npos) << third.error().message;
    EXPECT_EQ(channel->pending_links(), 2u);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen\nroblox:4"), 2);
}

TEST_F(ChannelTest, RefusesInvalidRequests) {
    const auto channel = start();
    ASSERT_TRUE(channel);
    EXPECT_FALSE(send_link(*dir_, "https://example.com"));
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen\nhttps://example.com"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen\nroblox:a\nb"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nfrobnicate\n"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/2\nopen\nroblox:x"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nquit\nextra"), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen\nroblox:" + std::string(70 * 1024, 'a')), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nopen\nroblox:ok"), 0);
    EXPECT_EQ(channel->take_links(), (std::vector<std::string>{"roblox:ok"}));
}

TEST_F(ChannelTest, RefusesBadOptions) {
    ChannelOptions none;
    none.maximum_pending_links = 0;
    EXPECT_FALSE(Channel::start(*dir_, std::move(none)));
    ChannelOptions many;
    many.maximum_pending_links = 65;
    EXPECT_FALSE(Channel::start(*dir_, std::move(many)));
    EXPECT_FALSE(Channel::start(*dir_, {}, std::string("https://example.com")));
    EXPECT_FALSE(fs::exists(dir_->channel_path()));
}

TEST_F(ChannelTest, DescribeGivesThePid) {
    const auto channel = start({});
    ASSERT_TRUE(channel);
    const Result<RunningDescription> description = describe(*dir_);
    ASSERT_TRUE(description) << description.error().message;
    EXPECT_EQ(description->pid, ::getpid());
}

TEST_F(ChannelTest, QuitCallsOnQuit) {
    auto called = std::make_shared<std::atomic<int>>(0);
    ChannelOptions options;
    options.on_quit = [called] { called->fetch_add(1); };
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    const Result<void> quit = request_quit(*dir_);
    ASSERT_TRUE(quit) << quit.error().message;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (called->load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(called->load(), 1);
}

TEST_F(ChannelTest, RaiseSaysWhetherAWindowCameToTheFront) {
    EXPECT_FALSE(request_raise(*dir_)) << "nothing is running";
    bool has_window = true;
    ChannelOptions options;
    std::string token;
    options.on_raise = [&](const std::string& given) {
        token = given;
        return has_window;
    };
    const auto channel = Channel::start(*dir_, std::move(options));
    ASSERT_TRUE(channel) << channel.error().message;
    EXPECT_TRUE(request_raise(*dir_, "click-1"));
    EXPECT_EQ(token, "click-1");
    has_window = false;
    EXPECT_FALSE(request_raise(*dir_));
}

TEST_F(ChannelTest, ShowLocationCallsOnShowLocation) {
    auto called = std::make_shared<std::atomic<int>>(0);
    ChannelOptions options;
    options.on_show_location = [called] { called->fetch_add(1); };
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    const Result<void> shown = request_show_location(*dir_);
    ASSERT_TRUE(shown) << shown.error().message;
    EXPECT_TRUE(request_show_location(*dir_));
    EXPECT_GE(called->load(), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nlocation\nextra"), 1);
}

TEST_F(ChannelTest, RestartCallsOnRestart) {
    auto called = std::make_shared<std::atomic<int>>(0);
    ChannelOptions options;
    options.on_restart = [called]() -> Result<void> {
        called->fetch_add(1);
        return {};
    };
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    const Result<void> restarted = request_restart(*dir_);
    ASSERT_TRUE(restarted) << restarted.error().message;
    EXPECT_EQ(called->load(), 1);
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nrestart\nextra"), 1);
}

TEST_F(ChannelTest, AFailedRestartIsReportedAtOnce) {
    ChannelOptions options;
    options.on_restart = []() -> Result<void> { return fail("no fork today"); };
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    const Result<void> restarted = request_restart(*dir_);
    ASSERT_FALSE(restarted);
    EXPECT_EQ(restarted.error().message, "the running Nightcap could not do the restart: no fork today");
}

TEST_F(ChannelTest, RestartWithoutAHandlerIsInvalid) {
    auto quit = std::make_shared<std::atomic<int>>(0);
    ChannelOptions options;
    options.on_quit = [quit] { quit->fetch_add(1); };
    const auto channel = start(std::move(options));
    ASSERT_TRUE(channel);
    const Result<void> restarted = request_restart(*dir_);
    ASSERT_FALSE(restarted);
    EXPECT_NE(restarted.error().message.find("invalid"), std::string::npos) << restarted.error().message;
    EXPECT_EQ(raw_request(*dir_, "NIGHTCAP-INSTANCE/1\nrestart\n"), 1);
    EXPECT_EQ(quit->load(), 0);
}

TEST_F(ChannelTest, RequestRestartReportsNotRunning) {
    const Result<void> restarted = request_restart(*dir_);
    ASSERT_FALSE(restarted);
    EXPECT_EQ(restarted.error().message.rfind("not running", 0), 0u) << restarted.error().message;
}

TEST_F(ChannelTest, OnQuitMayStopTheChannel) {
    std::shared_ptr<Channel> channel;
    std::atomic<Channel*> target{nullptr};
    ChannelOptions options;
    options.on_quit = [&target] {
        if (Channel* owner = target.load()) owner->stop();
    };
    channel = start(std::move(options));
    ASSERT_TRUE(channel);
    target = channel.get();
    ASSERT_TRUE(request_quit(*dir_));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (send_link(*dir_, "roblox:late", std::chrono::milliseconds(100)) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    channel->stop();
    EXPECT_FALSE(fs::exists(dir_->channel_path()));
}

TEST_F(ChannelTest, SendLinkWaitsForALateChannel) {
    std::shared_ptr<Channel> channel;
    std::thread owner([this, &channel] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        auto started = Channel::start(*dir_, {});
        if (started) channel = *started;
    });
    const Result<void> sent = send_link(*dir_, "roblox:late", std::chrono::seconds(10));
    owner.join();
    ASSERT_TRUE(sent) << sent.error().message;
    ASSERT_TRUE(channel);
    EXPECT_EQ(channel->take_links(), (std::vector<std::string>{"roblox:late"}));
}

TEST_F(ChannelTest, SendLinkGivesUpWithoutAChannel) {
    const auto started = std::chrono::steady_clock::now();
    const Result<void> sent = send_link(*dir_, "roblox:x", std::chrono::milliseconds(150));
    ASSERT_FALSE(sent);
    EXPECT_EQ(sent.error().message.rfind("not running", 0), 0u) << sent.error().message;
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(150));
}

TEST_F(ChannelTest, ClientsReportNotRunning) {
    const Result<RunningDescription> description = describe(*dir_);
    ASSERT_FALSE(description);
    EXPECT_EQ(description.error().message.rfind("not running", 0), 0u) << description.error().message;
    const Result<void> quit = request_quit(*dir_);
    ASSERT_FALSE(quit);
    EXPECT_EQ(quit.error().message.rfind("not running", 0), 0u) << quit.error().message;
    {
        const UniqueFd stale = bind_socket(dir_->channel_path());
    }
    const Result<RunningDescription> refused = describe(*dir_);
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message.rfind("not running", 0), 0u) << refused.error().message;
}

TEST_F(ChannelTest, StopIsIdempotentAndUnlinksOurSocket) {
    const auto channel = start({}, std::string("roblox:queued"));
    ASSERT_TRUE(channel);
    EXPECT_TRUE(fs::exists(dir_->channel_path()));
    channel->stop();
    EXPECT_FALSE(fs::exists(dir_->channel_path()));
    EXPECT_TRUE(channel->take_links().empty());
    channel->stop();
    EXPECT_FALSE(send_link(*dir_, "roblox:x", std::chrono::milliseconds(50)));
}

TEST_F(ChannelTest, StopLeavesASocketThatIsNotOurs) {
    const auto channel = start();
    ASSERT_TRUE(channel);
    ASSERT_EQ(::unlink(dir_->channel_path().c_str()), 0);
    const UniqueFd replacement = bind_socket(dir_->channel_path());
    channel->stop();
    EXPECT_TRUE(fs::exists(dir_->channel_path()));
}

TEST_F(ChannelTest, ReplacesAStaleSocket) {
    {
        const UniqueFd stale = bind_socket(dir_->channel_path());
    }
    ASSERT_TRUE(fs::is_socket(dir_->channel_path()));
    const auto channel = start();
    ASSERT_TRUE(channel);
    ASSERT_TRUE(send_link(*dir_, "roblox:x"));
    EXPECT_EQ(channel->pending_links(), 1u);
    struct stat info{};
    ASSERT_EQ(::lstat(dir_->channel_path().c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 077, 0u);
}

TEST_F(ChannelTest, RefusesARegularFileAtTheSocketPath) {
    testing::put(dir_->channel_path(), "not a socket");
    EXPECT_FALSE(Channel::start(*dir_, {}));
    EXPECT_EQ(testing::slurp(dir_->channel_path()), "not a socket");
}

}
}
