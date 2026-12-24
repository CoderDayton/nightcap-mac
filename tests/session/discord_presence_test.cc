// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/discord_presence.h"

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace nightcap::session::discord {
namespace {

using nlohmann::json;

constexpr const char* kAppId = "123456789012345678";

config::DiscordRpcSettings Defaults() {
    config::DiscordRpcSettings settings;
    settings.application_id = kAppId;
    return settings;
}

Place FullPlace() { return Place{"Foo Game", "Maker", "https://tr.rbxcdn.com/icon.png"}; }

TEST(DiscordBuildActivity, BrowsingText) {
    const Activity a = build_activity(Defaults(), Phase::kBrowsing, nullptr, {}, 0);
    EXPECT_EQ(a.name, "Roblox");
    EXPECT_EQ(a.details, "Idle");
    EXPECT_EQ(a.state, "");
    EXPECT_FALSE(a.start.has_value());
    EXPECT_EQ(a.button_url, "");
    EXPECT_EQ(a.large_image, "");
    EXPECT_EQ(a.small_image, "");
}

TEST(DiscordBuildActivity, JoiningWithoutNameUsesJoiningText) {
    const Launch launch{5, "job", false};
    const Activity a = build_activity(Defaults(), Phase::kJoining, &launch, {}, 0);
    EXPECT_EQ(a.details, "Joining an experience");
    EXPECT_FALSE(a.start.has_value());
    EXPECT_EQ(a.button_url, "");
}

TEST(DiscordBuildActivity, PlayingShowsNameTimerAndPublicButton) {
    const Launch launch{5, "job", false};
    const Activity a = build_activity(Defaults(), Phase::kPlaying, &launch, FullPlace(), 1000);
    EXPECT_EQ(a.name, "Roblox");
    EXPECT_EQ(a.details, "Playing Foo Game");
    EXPECT_EQ(a.state, "by Maker");
    ASSERT_TRUE(a.start.has_value());
    EXPECT_EQ(*a.start, 1000);
    EXPECT_EQ(a.large_image, "https://tr.rbxcdn.com/icon.png");
    EXPECT_EQ(a.large_text, "Foo Game");
    EXPECT_EQ(a.small_image, "roblox_small");
    EXPECT_EQ(a.small_text, "Roblox");
    EXPECT_EQ(a.button_label, "Join Server");
    EXPECT_EQ(a.button_url, "https://coderdayton.github.io/nightcap/join.html#placeId=5&gameInstanceId=job");
}

TEST(DiscordBuildActivity, JoiningWithNameShowsPlaceButNoTimerOrButton) {
    const Launch launch{5, "job", false};
    const Activity a = build_activity(Defaults(), Phase::kJoining, &launch, FullPlace(), 0);
    EXPECT_EQ(a.details, "Playing Foo Game");
    EXPECT_FALSE(a.start.has_value());
    EXPECT_EQ(a.button_url, "");
}

TEST(DiscordBuildActivity, PrivateServerButtonFollowsPublicServersOnly) {
    const Launch launch{5, "job", true};
    config::DiscordRpcSettings settings = Defaults();
    Activity a = build_activity(settings, Phase::kPlaying, &launch, FullPlace(), 1000);
    EXPECT_EQ(a.button_url, "");
    EXPECT_EQ(a.button_label, "");
    settings.public_servers_only = false;
    a = build_activity(settings, Phase::kPlaying, &launch, FullPlace(), 1000);
    EXPECT_EQ(a.button_url, "https://coderdayton.github.io/nightcap/join.html#placeId=5&gameInstanceId=job");
    EXPECT_EQ(a.button_label, "Join Server");
}

TEST(DiscordBuildActivity, JoinDisabledOrNoLaunchHasNoButton) {
    const Launch launch{5, "job", false};
    config::DiscordRpcSettings settings = Defaults();
    settings.join_enabled = false;
    EXPECT_EQ(build_activity(settings, Phase::kPlaying, &launch, FullPlace(), 1000).button_url, "");
    EXPECT_EQ(build_activity(Defaults(), Phase::kPlaying, nullptr, FullPlace(), 1000).button_url, "");
}

TEST(DiscordBuildActivity, ButtonLabelIsVerbatim) {
    const Launch launch{5, "", false};
    config::DiscordRpcSettings settings = Defaults();
    settings.join_button_label = "{place_name}";
    EXPECT_EQ(build_activity(settings, Phase::kPlaying, &launch, FullPlace(), 1).button_label, "{place_name}");
}

TEST(DiscordBuildActivity, EmptyCreatorRemovesByLine) {
    Place place = FullPlace();
    place.creator.clear();
    const Activity a = build_activity(Defaults(), Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.state, "");
    EXPECT_EQ(a.details, "Playing Foo Game");
}

TEST(DiscordBuildActivity, HidingPlaceNameHidesNameIconAndCreator) {
    config::DiscordRpcSettings settings = Defaults();
    settings.show_place_name = false;
    settings.text.state = "Having fun";
    const Launch launch{5, "job", false};
    const Activity a = build_activity(settings, Phase::kPlaying, &launch, FullPlace(), 1000);
    EXPECT_EQ(a.details, "Having fun");
    EXPECT_EQ(a.state, "");
    EXPECT_EQ(a.large_image, "");
    EXPECT_EQ(a.large_text, "");
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.details.find("Foo"), std::string::npos);
    EXPECT_EQ(a.details.find("Maker"), std::string::npos);
}

TEST(DiscordBuildActivity, HiddenPlaceNameBlanksPlaceholderState) {
    config::DiscordRpcSettings settings = Defaults();
    settings.show_place_name = false;
    const Activity a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.details, "");
    EXPECT_EQ(a.state, "");
}

TEST(DiscordBuildActivity, UnknownPlaceWhilePlayingWithoutName) {
    const Launch launch{5, "job", false};
    const Activity a = build_activity(Defaults(), Phase::kPlaying, &launch, {}, 1000);
    EXPECT_EQ(a.details, "Playing Unknown experience");
    ASSERT_TRUE(a.start.has_value());
}

TEST(DiscordBuildActivity, PlaceholdersInsideValuesStayLiteral) {
    Place place = FullPlace();
    place.name = "{place_icon}";
    place.creator = "{creator_name}";
    const Activity a = build_activity(Defaults(), Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.details, "Playing {place_icon}");
    EXPECT_EQ(a.state, "by {creator_name}");
    EXPECT_EQ(a.large_text, "{place_icon}");
}

TEST(DiscordBuildActivity, TruncatesTextWithoutSplittingCharacters) {
    config::DiscordRpcSettings settings = Defaults();
    settings.text.playing = "{place_name}";
    Place place = FullPlace();
    place.name = std::string(127, 'a') + "\xC3\xA9";
    Activity a = build_activity(settings, Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.details, std::string(127, 'a'));
    place.name = std::string(126, 'a') + "\xE2\x82\xAC";
    a = build_activity(settings, Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.details, std::string(126, 'a'));
    place.name = std::string(200, 'b');
    a = build_activity(settings, Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.details.size(), 128u);
    place.name = std::string(126, 'a') + "\xC3\xA9";
    a = build_activity(settings, Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.details, place.name);
}

TEST(DiscordBuildActivity, UnsafeIconUrlIsDropped) {
    Place place = FullPlace();
    place.icon_url = "http://tr.rbxcdn.com/icon.png";
    Activity a = build_activity(Defaults(), Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.large_image, "");
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.large_text, "");
    place.icon_url = "https://tr.rbxcdn.com/a\nb.png";
    a = build_activity(Defaults(), Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.large_image, "");
    place.icon_url = "https://" + std::string(510, 'x');
    a = build_activity(Defaults(), Phase::kPlaying, nullptr, place, 1000);
    EXPECT_EQ(a.large_image, "");
}

TEST(DiscordBuildActivity, InvalidLargeImageDropsBoth) {
    config::DiscordRpcSettings settings = Defaults();
    settings.images.large = "not a key!";
    const Activity a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.large_image, "");
    EXPECT_EQ(a.large_text, "");
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.small_text, "");
}

TEST(DiscordBuildActivity, AssetKeyIsAccepted) {
    config::DiscordRpcSettings settings = Defaults();
    settings.images.large = "my_logo-1";
    const Activity a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.large_image, "my_logo-1");
    EXPECT_EQ(a.large_text, "Foo Game");
    EXPECT_EQ(a.small_image, "roblox_small");
}

TEST(DiscordBuildActivity, AssetKeyLimits) {
    config::DiscordRpcSettings settings = Defaults();
    settings.images.large = std::string(32, 'k');
    EXPECT_EQ(build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1).large_image, std::string(32, 'k'));
    settings.images.large = std::string(33, 'k');
    EXPECT_EQ(build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1).large_image, "");
}

TEST(DiscordBuildActivity, SmallImageNeedsLargeOne) {
    config::DiscordRpcSettings settings = Defaults();
    settings.images.large = "";
    Activity a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.small_text, "");
    settings = Defaults();
    settings.images.small = "bad key";
    a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.large_image, "https://tr.rbxcdn.com/icon.png");
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.small_text, "");
}

TEST(DiscordBuildActivity, NoTimerWhenDisabledOrNotStarted) {
    config::DiscordRpcSettings settings = Defaults();
    settings.show_elapsed_time = false;
    EXPECT_FALSE(build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000).start);
    EXPECT_FALSE(build_activity(Defaults(), Phase::kPlaying, nullptr, FullPlace(), 0).start);
}

TEST(DiscordBuildActivity, RobloxAppKeepsUrlsButDropsAssetKeys) {
    config::DiscordRpcSettings settings = Defaults();
    settings.application_id.clear();
    settings.app = config::DiscordApp::kRoblox;
    Activity a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.large_image, "https://tr.rbxcdn.com/icon.png");
    EXPECT_EQ(a.small_image, "");
    EXPECT_EQ(a.small_text, "");
    settings.images.large = "my_logo";
    a = build_activity(settings, Phase::kPlaying, nullptr, FullPlace(), 1000);
    EXPECT_EQ(a.large_image, "");
}

GameStatus Status(std::string details, std::string state) {
    GameStatus status;
    status.details = {Change::kSet, std::move(details)};
    status.state = {Change::kSet, std::move(state)};
    return status;
}

TEST(DiscordGameStatus, ReplacesOnlyWhatTheGameSet) {
    const Launch launch{5, "job", false};
    const Activity base = build_activity(Defaults(), Phase::kPlaying, &launch, FullPlace(), 1000);
    GameStatus status = Status("Wave 12", "");
    status.state.change = Change::kClear;
    status.end = {Change::kSet, 2000};
    const Activity a = apply_game_status(base, status, {});
    EXPECT_EQ(a.details, "Wave 12");
    EXPECT_EQ(a.state, "");
    EXPECT_EQ(a.start, base.start);
    EXPECT_EQ(a.end, 2000);
    EXPECT_EQ(a.large_image, base.large_image);
    EXPECT_EQ(a.button_url, base.button_url);
    EXPECT_EQ(json::parse(activity_json(a))["timestamps"]["end"], 2000);
}

TEST(DiscordGameStatus, ImagesUseLookedUpUrlsAndFallBackWhileMissing) {
    const Activity base = build_activity(Defaults(), Phase::kPlaying, nullptr, FullPlace(), 1000);
    GameStatus status;
    status.large.asset = {Change::kSet, 77};
    status.large.text = {Change::kSet, "Map"};
    status.small.asset = {Change::kClear, 0};
    Activity a = apply_game_status(base, status, {{77, "https://tr.rbxcdn.com/map.png"}});
    EXPECT_EQ(a.large_image, "https://tr.rbxcdn.com/map.png");
    EXPECT_EQ(a.large_text, "Map");
    EXPECT_EQ(a.small_image, "");
    a = apply_game_status(base, status, {});
    EXPECT_EQ(a.large_image, base.large_image);
    EXPECT_EQ(a.large_text, base.large_text);
    a = apply_game_status(base, status, {{77, ""}});
    EXPECT_EQ(a.large_image, base.large_image);
    EXPECT_EQ(a.large_text, base.large_text);
}

TEST(DiscordJoinUrl, WithAndWithoutServerId) {
    EXPECT_EQ(join_url({5, "", false}), "https://coderdayton.github.io/nightcap/join.html#placeId=5");
    EXPECT_EQ(join_url({5, "abc-1._~", false}),
              "https://coderdayton.github.io/nightcap/join.html#placeId=5&gameInstanceId=abc-1._~");
}

TEST(DiscordJoinUrl, PercentEncodesWithUppercaseHex) {
    EXPECT_EQ(join_url({5, "a b/\xC3\xA9", false}),
              "https://coderdayton.github.io/nightcap/join.html#placeId=5&gameInstanceId=a%20b%2F%C3%A9");
}

TEST(DiscordJoinUrl, InvalidTargetsGiveEmpty) {
    EXPECT_EQ(join_url({0, "job", false}), "");
    EXPECT_EQ(join_url({-3, "", false}), "");
    EXPECT_EQ(join_url({5, std::string("a\nb"), false}), "");
    EXPECT_EQ(join_url({5, std::string("a\x7f"), false}), "");
    EXPECT_EQ(join_url({5, std::string(129, 'a'), false}), "");
    EXPECT_NE(join_url({5, std::string(128, 'a'), false}), "");
}

TEST(DiscordIsPublic, NeedsValidTargetAndPublicServer) {
    EXPECT_TRUE(is_public({5, "job", false}));
    EXPECT_FALSE(is_public({5, "job", true}));
    EXPECT_FALSE(is_public({0, "job", false}));
    EXPECT_FALSE(is_public({5, std::string(129, 'a'), false}));
}

void ExpectNoEmptyStrings(const json& value) {
    if (value.is_string()) {
        EXPECT_FALSE(value.get<std::string>().empty());
    }
    if (value.is_object() || value.is_array()) {
        for (const auto& item : value) ExpectNoEmptyStrings(item);
    }
}

TEST(DiscordActivityJson, EmptyActivityHasOnlyTypeAndInstance) {
    const json j = json::parse(activity_json({}));
    EXPECT_EQ(j, json::parse(R"({"type":0,"instance":true})"));
}

TEST(DiscordActivityJson, NoEmptyStringsAppear) {
    Activity a;
    a.details = "d";
    a.large_image = "big";
    a.large_text = "";
    a.small_image = "small";
    a.small_text = "";
    a.button_label = "label";
    a.button_url = "";
    const json j = json::parse(activity_json(a));
    ExpectNoEmptyStrings(j);
    EXPECT_FALSE(j.contains("name"));
    EXPECT_FALSE(j.contains("state"));
    EXPECT_FALSE(j.contains("buttons"));
    EXPECT_FALSE(j["assets"].contains("large_text"));
    EXPECT_FALSE(j["assets"].contains("small_text"));
}

TEST(DiscordActivityJson, FullActivity) {
    Activity a;
    a.name = "Roblox";
    a.details = "Playing X";
    a.state = "by Y";
    a.start = 1234;
    a.large_image = "big";
    a.large_text = "bt";
    a.small_image = "small";
    a.small_text = "st";
    a.button_label = "Join";
    a.button_url = "https://example.com/j";
    const json j = json::parse(activity_json(a));
    EXPECT_EQ(j["name"], "Roblox");
    EXPECT_EQ(j["details"], "Playing X");
    EXPECT_EQ(j["state"], "by Y");
    EXPECT_EQ(j["timestamps"]["start"], 1234);
    EXPECT_EQ(j["assets"]["large_image"], "big");
    EXPECT_EQ(j["assets"]["large_text"], "bt");
    EXPECT_EQ(j["assets"]["small_image"], "small");
    EXPECT_EQ(j["assets"]["small_text"], "st");
    ASSERT_EQ(j["buttons"].size(), 1u);
    EXPECT_EQ(j["buttons"][0]["label"], "Join");
    EXPECT_EQ(j["buttons"][0]["url"], "https://example.com/j");
}

TEST(DiscordActivityJson, SmallImageNeedsLargeImage) {
    Activity a;
    a.small_image = "small";
    a.small_text = "st";
    EXPECT_FALSE(json::parse(activity_json(a)).contains("assets"));
}

TEST(DiscordActivityJson, InvalidUtf8IsReplacedNotThrown) {
    Activity a;
    a.details = "bad \xFF byte";
    std::string out;
    EXPECT_NO_THROW(out = activity_json(a));
    EXPECT_FALSE(json::parse(out, nullptr, false).is_discarded());
}

struct Frame {
    std::uint32_t op = 0;
    std::string payload;
};

class FakeDiscord {
public:
    FakeDiscord() {
        std::filesystem::path root = std::filesystem::temp_directory_path();
        if (root.string().size() + 40 >= sizeof(sockaddr_un{}.sun_path)) root = "/tmp";
        std::string pattern = (root / "nightcap-discord-XXXXXX").string();
        std::vector<char> buffer(pattern.begin(), pattern.end());
        buffer.push_back('\0');
        if (mkdtemp(buffer.data()) == nullptr) return;
        dir_ = buffer.data();
        listen_fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (listen_fd_ < 0) return;
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        const std::string path = dir_ + "/discord-ipc-0";
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(listen_fd_, 4) != 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
    }

    ~FakeDiscord() {
        if (client_fd_ >= 0) ::close(client_fd_);
        if (listen_fd_ >= 0) ::close(listen_fd_);
        std::error_code ec;
        if (!dir_.empty()) std::filesystem::remove_all(dir_, ec);
    }

    bool ok() const { return listen_fd_ >= 0; }
    const std::string& dir() const { return dir_; }

    bool Accept(int timeout_ms) {
        pollfd p{listen_fd_, POLLIN, 0};
        if (::poll(&p, 1, timeout_ms) <= 0) return false;
        client_fd_ = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
        return client_fd_ >= 0;
    }

    std::optional<Frame> Read(int timeout_ms) {
        std::uint8_t header[8];
        if (!ReadExact(header, 8, timeout_ms)) return std::nullopt;
        Frame frame;
        const auto byte = [&](int i) { return static_cast<std::uint32_t>(header[i]); };
        frame.op = byte(0) | byte(1) << 8 | byte(2) << 16 | byte(3) << 24;
        const std::uint32_t length = byte(4) | byte(5) << 8 | byte(6) << 16 | byte(7) << 24;
        frame.payload.resize(length);
        if (length != 0 && !ReadExact(reinterpret_cast<std::uint8_t*>(frame.payload.data()), length, timeout_ms)) {
            return std::nullopt;
        }
        return frame;
    }

    bool Send(std::uint32_t op, const std::string& payload) {
        std::string wire(8, '\0');
        const auto length = static_cast<std::uint32_t>(payload.size());
        for (std::size_t i = 0; i < 4; ++i) {
            wire[i] = static_cast<char>(op >> (8 * i));
            wire[4 + i] = static_cast<char>(length >> (8 * i));
        }
        wire += payload;
        return ::send(client_fd_, wire.data(), wire.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(wire.size());
    }

    std::optional<json> Handshake() {
        if (!Accept(5000)) return std::nullopt;
        const std::optional<Frame> frame = Read(5000);
        if (!frame || frame->op != 0) return std::nullopt;
        if (!Send(1, R"({"cmd":"DISPATCH","evt":"READY","data":{"v":1}})")) return std::nullopt;
        return std::optional<json>(std::in_place, json::parse(frame->payload, nullptr, false));
    }

    std::optional<json> ReadActivityCommand(int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        for (;;) {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0) return std::nullopt;
            const std::optional<Frame> frame = Read(static_cast<int>(left.count()));
            if (!frame) return std::nullopt;
            if (frame->op != 1) continue;
            json parsed = json::parse(frame->payload, nullptr, false);
            if (parsed.is_object() && parsed.value("cmd", "") == "SET_ACTIVITY") {
                return std::optional<json>(std::in_place, std::move(parsed));
            }
        }
    }

private:
    bool ReadExact(std::uint8_t* out, std::size_t length, int timeout_ms) {
        std::size_t got = 0;
        while (got < length) {
            pollfd p{client_fd_, POLLIN, 0};
            if (::poll(&p, 1, timeout_ms) <= 0) return false;
            const ssize_t n = ::recv(client_fd_, out + got, length - got, 0);
            if (n <= 0) return false;
            got += static_cast<std::size_t>(n);
        }
        return true;
    }

    std::string dir_;
    int listen_fd_ = -1;
    int client_fd_ = -1;
};

PresenceOptions OptionsFor(const FakeDiscord& fake, PlaceLookup lookup) {
    PresenceOptions options;
    options.settings = Defaults();
    options.socket_dirs = {fake.dir()};
    options.lookup = std::move(lookup);
    return options;
}

PlaceLookup FullLookup() {
    return [](std::int64_t, const std::atomic<bool>&) { return FullPlace(); };
}

std::unique_ptr<Presence> StartPresence(PresenceOptions options) {
    Result<std::unique_ptr<Presence>> started = Presence::start(std::move(options));
    EXPECT_TRUE(started.has_value());
    if (!started) return nullptr;
    return std::move(*started);
}

TEST(DiscordPresence, StartFailsWithoutApplicationId) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    PresenceOptions options = OptionsFor(fake, FullLookup());
    options.settings.application_id.clear();
    if (!config::DiscordApplicationId(options.settings).empty()) GTEST_SKIP() << "this build bundles an app";
    const Result<std::unique_ptr<Presence>> started = Presence::start(std::move(options));
    ASSERT_FALSE(started.has_value());
    EXPECT_EQ(started.error().message, "no Discord application ID is bundled");
}

TEST(DiscordPresence, RobloxAppIsUsedWithoutAnOwnId) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    PresenceOptions options = OptionsFor(fake, FullLookup());
    options.settings.application_id.clear();
    options.settings.app = config::DiscordApp::kRoblox;
    const std::unique_ptr<Presence> presence = StartPresence(std::move(options));
    ASSERT_NE(presence, nullptr);
    const std::optional<json> handshake = fake.Handshake();
    ASSERT_TRUE(handshake.has_value());
    EXPECT_EQ((*handshake)["client_id"], "363445589247131668");
}

TEST(DiscordPresence, StartFailsWhenDisabled) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    PresenceOptions options = OptionsFor(fake, FullLookup());
    options.settings.enabled = false;
    const Result<std::unique_ptr<Presence>> started = Presence::start(std::move(options));
    ASSERT_FALSE(started.has_value());
    EXPECT_EQ(started.error().message, "Discord presence is disabled");
}

TEST(DiscordPresence, HandshakeIsCorrect) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    const std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    const std::optional<json> handshake = fake.Handshake();
    ASSERT_TRUE(handshake.has_value());
    EXPECT_EQ(*handshake, json::parse(R"({"v":1,"client_id":"123456789012345678"})"));
}

TEST(DiscordPresence, InitialStateIsBrowsing) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    const std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    const std::optional<json> command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value());
    EXPECT_EQ((*command)["args"]["activity"]["details"], "Idle");
    EXPECT_EQ((*command)["args"]["pid"], static_cast<std::int64_t>(::getpid()));
    EXPECT_EQ((*command)["nonce"], "1");
}

TEST(DiscordPresence, PlayingSendsLookedUpPlaceWithoutUnknownFirst) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    std::atomic<int> lookups{0};
    std::atomic<std::int64_t> looked_up{0};
    const std::unique_ptr<Presence> presence =
        StartPresence(OptionsFor(fake, [&](std::int64_t id, const std::atomic<bool>&) {
            ++lookups;
            looked_up = id;
            return FullPlace();
        }));
    ASSERT_NE(presence, nullptr);
    const Launch launch{42, "job-1", false};
    presence->set(Phase::kPlaying, &launch);
    ASSERT_TRUE(fake.Handshake().has_value());
    const std::optional<json> command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value());
    const json& activity = (*command)["args"]["activity"];
    EXPECT_EQ(activity["details"], "Playing Foo Game");
    EXPECT_EQ(activity["state"], "by Maker");
    EXPECT_TRUE(activity["timestamps"].contains("start"));
    EXPECT_EQ(activity["assets"]["large_image"], "https://tr.rbxcdn.com/icon.png");
    EXPECT_EQ(activity["buttons"][0]["url"],
              "https://coderdayton.github.io/nightcap/join.html#placeId=42&gameInstanceId=job-1");
    EXPECT_EQ(looked_up.load(), 42);
    EXPECT_EQ(lookups.load(), 1);
    EXPECT_EQ(command->dump().find("Unknown experience"), std::string::npos);
}

TEST(DiscordPresence, NameOnlyLookupSendsWithoutIcon) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    std::atomic<int> lookups{0};
    const std::unique_ptr<Presence> presence =
        StartPresence(OptionsFor(fake, [&](std::int64_t, const std::atomic<bool>&) {
            if (lookups++ == 0) return Place{"Foo Game", "", ""};
            return FullPlace();
        }));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    const Launch launch{42, "job-1", false};
    presence->set(Phase::kPlaying, &launch);
    const std::optional<json> first = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ((*first)["args"]["activity"]["details"], "Playing Foo Game");
    EXPECT_FALSE((*first)["args"]["activity"].contains("assets"));
}

TEST(DiscordPresence, PingGetsPongWithSamePayload) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    const std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    ASSERT_TRUE(fake.Send(3, "hello-ping"));
    std::optional<Frame> pong;
    for (int i = 0; i < 5; ++i) {
        std::optional<Frame> frame = fake.Read(2000);
        if (!frame) break;
        if (frame->op == 4) {
            pong = std::move(frame);
            break;
        }
    }
    ASSERT_TRUE(pong.has_value());
    EXPECT_EQ(pong->payload, "hello-ping");
}

TEST(DiscordPresence, DestructionClearsActivityWithinThreeSeconds) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    const auto begin = std::chrono::steady_clock::now();
    presence.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(3));
    const std::optional<json> command = fake.ReadActivityCommand(2000);
    ASSERT_TRUE(command.has_value());
    EXPECT_TRUE((*command)["args"]["activity"].is_null());
}

TEST(DiscordPresence, DestructionReturnsWhileHandshakeStalls) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Accept(5000));
    const auto begin = std::chrono::steady_clock::now();
    presence.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(3));
}

TEST(DiscordPresence, DestructionCancelsRunningLookup) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    std::atomic<bool> entered{false};
    std::unique_ptr<Presence> presence =
        StartPresence(OptionsFor(fake, [&](std::int64_t, const std::atomic<bool>& cancel) {
            entered = true;
            while (!cancel.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return Place{};
        }));
    ASSERT_NE(presence, nullptr);
    const Launch launch{42, "job", false};
    presence->set(Phase::kPlaying, &launch);
    ASSERT_TRUE(fake.Handshake().has_value());
    for (int i = 0; i < 200 && !entered.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    ASSERT_TRUE(entered.load());
    const auto begin = std::chrono::steady_clock::now();
    presence.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(3));
}

std::string Details(const json& command) { return command["args"]["activity"].value("details", ""); }

TEST(DiscordPresence, GameStatusShowsWhilePlayingAndANewJoinClearsIt) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    PresenceOptions options = OptionsFor(fake, FullLookup());
    std::atomic<std::int64_t> asked{0};
    options.asset_lookup = [&](std::int64_t id, const std::atomic<bool>&) {
        asked = id;
        return std::string("https://tr.rbxcdn.com/asset.png");
    };
    const std::unique_ptr<Presence> presence = StartPresence(std::move(options));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    const Launch launch{42, "job", false};
    presence->set(Phase::kPlaying, &launch);
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());

    GameStatus status = Status("Wave 12", "Squad");
    status.large.asset = {Change::kSet, 99};
    presence->apply(status);
    std::optional<json> command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value());
    EXPECT_EQ(Details(*command), "Wave 12");
    EXPECT_EQ((*command)["args"]["activity"]["assets"]["large_image"], "https://tr.rbxcdn.com/asset.png");
    EXPECT_EQ(asked.load(), 99);

    presence->apply(status);
    EXPECT_FALSE(fake.ReadActivityCommand(500).has_value());

    const Launch next{43, "job-2", false};
    presence->set(Phase::kJoining, &next);
    command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value());
    EXPECT_EQ(command->dump().find("Wave 12"), std::string::npos);
}

TEST(DiscordPresence, NewSettingsShowOnTheSameConnection) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    const std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    const Launch launch{42, "job", false};
    presence->set(Phase::kPlaying, &launch);
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());

    config::DiscordRpcSettings next = Defaults();
    next.text.playing = "In {place_name}";
    next.show_elapsed_time = false;
    // The app and the on/off switch stay as started: changing them means another connection.
    next.app = config::DiscordApp::kRoblox;
    next.enabled = false;
    presence->update(next);
    const std::optional<json> command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value()) << "no new activity on the same connection";
    EXPECT_EQ(Details(*command), "In Foo Game");
    EXPECT_FALSE((*command)["args"]["activity"].contains("timestamps"));

    presence->update(next);
    EXPECT_FALSE(fake.ReadActivityCommand(500).has_value()) << "unchanged settings sent again";
}

TEST(DiscordPresence, GameStatusFollowsTheSettingOnceUpdated) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    PresenceOptions options = OptionsFor(fake, FullLookup());
    options.settings.game_status = false;
    const std::unique_ptr<Presence> presence = StartPresence(std::move(options));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    const Launch launch{42, "job", false};
    presence->set(Phase::kPlaying, &launch);
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    config::DiscordRpcSettings next = Defaults();
    next.game_status = true;
    presence->update(next);
    ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
    presence->apply(Status("Wave 12", "Squad"));
    const std::optional<json> command = fake.ReadActivityCommand(3000);
    ASSERT_TRUE(command.has_value());
    EXPECT_EQ(Details(*command), "Wave 12");
}

TEST(DiscordPresence, GameStatusIsIgnoredWhenOffOrThePlaceIsHidden) {
    for (const bool hide_place : {false, true}) {
        FakeDiscord fake;
        ASSERT_TRUE(fake.ok());
        PresenceOptions options = OptionsFor(fake, FullLookup());
        options.settings.game_status = hide_place;
        options.settings.show_place_name = !hide_place;
        const std::unique_ptr<Presence> presence = StartPresence(std::move(options));
        ASSERT_NE(presence, nullptr);
        ASSERT_TRUE(fake.Handshake().has_value());
        ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
        const Launch launch{42, "job", false};
        presence->set(Phase::kPlaying, &launch);
        ASSERT_TRUE(fake.ReadActivityCommand(3000).has_value());
        presence->apply(Status("Wave 12", "Squad"));
        EXPECT_FALSE(fake.ReadActivityCommand(800).has_value());
    }
}

TEST(DiscordPresence, RateLimitsToFiveSendsPerWindow) {
    FakeDiscord fake;
    ASSERT_TRUE(fake.ok());
    const std::unique_ptr<Presence> presence = StartPresence(OptionsFor(fake, FullLookup()));
    ASSERT_NE(presence, nullptr);
    ASSERT_TRUE(fake.Handshake().has_value());
    int sends = 0;
    for (int i = 0; i < 7; ++i) {
        const Launch launch{100 + i, "job", false};
        presence->set(Phase::kPlaying, &launch);
        if (fake.ReadActivityCommand(250)) ++sends;
    }
    while (fake.ReadActivityCommand(1000)) ++sends;
    EXPECT_EQ(sends, 5);
}

}
}
