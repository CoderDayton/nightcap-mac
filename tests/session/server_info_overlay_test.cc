// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_info_overlay.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>
#include <thread>
#include <vector>

#include "nightcap/config/yaml_document.h"
#include "nightcap/graphics/overlay_source.h"
#include "session/hud_raster.h"
#include "support/fake_stun.h"
#include "support/scratch.h"

namespace nightcap::session {
namespace {

constexpr std::size_t kPopup = overlay::LayerOf(overlay::Item::kLocation);
constexpr std::size_t kStats = overlay::LayerOf(overlay::Item::kStats);

std::atomic<int> g_datagram_installs{0};
std::atomic<DatagramHook> g_datagram{nullptr};

bool Eventually(const std::function<bool()>& done, std::chrono::milliseconds limit = std::chrono::seconds(3)) {
    const auto until = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < until) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

GameEvent Server() {
    GameEvent event;
    event.kind = GameEvent::Kind::kServer;
    event.address = "128.116.2.33";
    event.port = 53358;
    return event;
}

class ServerInfoOverlayTest : public ::testing::Test {
protected:
    void SetUp() override {
        g_datagram_installs = 0;
        g_datagram = nullptr;
        Write("version: 1\n");
    }
    void TearDown() override { graphics::SetOverlaySource(nullptr); }

    std::filesystem::path File() const { return scratch_.path() / "nightcap/config.yaml"; }
    void Write(std::string_view text) const { test_support::WriteFile(File(), text); }

    std::unique_ptr<ServerInfoOverlay> Make(config::OverlaySettings settings, GeoFetch fetch = {}) {
        OverlayOptions options;
        options.stack = stack_;
        options.settings = settings;
        options.config_file = File();
        options.geo_cache_file = scratch_.path() / "cache/geo.json";
        options.fetch =
            fetch ? std::move(fetch) : [](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
            return std::string(R"({"city":"Ashburn","country":"US"})");
        };
        options.install_datagram_hook = [](DatagramHook hook) {
            ++g_datagram_installs;
            g_datagram = hook;
        };
        return std::make_unique<ServerInfoOverlay>(std::move(options));
    }

    test_support::ScratchDir scratch_;
    std::shared_ptr<overlay::Stack> stack_ = overlay::Stack::Create();
};

TEST_F(ServerInfoOverlayTest, NothingRunsWhileEveryOptionIsOff) {
    auto overlay = Make({});
    overlay->Start();
    overlay->OnGameEvent(Server());
    EXPECT_FALSE(overlay->worker_running());
    EXPECT_FALSE(overlay->hooks_installed());
    EXPECT_EQ(g_datagram_installs, 0);
    EXPECT_EQ(graphics::CurrentOverlaySource(), nullptr);
}

TEST_F(ServerInfoOverlayTest, TurningPingOnInTheConfigStartsItAndOffStopsIt) {
    auto overlay = Make({});
    overlay->Start();
    Write("version: 1\noverlay:\n  ping: true\n");
    ASSERT_TRUE(Eventually([&] { return overlay->hooks_installed() && overlay->worker_running(); }));
    EXPECT_NE(g_datagram.load(), nullptr);
    EXPECT_NE(graphics::CurrentOverlaySource(), nullptr);
    Write("version: 1\noverlay:\n  ping: false\n");
    ASSERT_TRUE(Eventually([&] { return !overlay->hooks_installed() && !overlay->worker_running(); }));
    EXPECT_EQ(g_datagram.load(), nullptr);
    EXPECT_EQ(graphics::CurrentOverlaySource(), nullptr);
}

TEST_F(ServerInfoOverlayTest, FpsAloneNeedsNoPacketHook) {
    config::OverlaySettings settings;
    settings.fps = true;
    auto overlay = Make(settings);
    overlay->Start();
    EXPECT_TRUE(overlay->worker_running());
    EXPECT_FALSE(overlay->hooks_installed());
    EXPECT_EQ(g_datagram_installs, 0);
}

TEST_F(ServerInfoOverlayTest, StopUnregistersTheObservers) {
    config::OverlaySettings settings;
    settings.ping = true;
    auto overlay = Make(settings);
    overlay->Start();
    ASSERT_TRUE(overlay->hooks_installed());
    overlay->OnGameEvent(Server());
    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_port = htons(53358);
    inet_pton(AF_INET, "128.116.2.33", &peer.sin_addr);
    std::thread traffic([&] {
        for (int i = 0; i < 2000; ++i) {
            ServerInfoOverlay::ObserveDatagram(i % 2 == 0, reinterpret_cast<sockaddr*>(&peer), sizeof peer, 54);
        }
    });
    overlay->Stop();
    traffic.join();
    EXPECT_FALSE(overlay->hooks_installed());
    EXPECT_EQ(g_datagram.load(), nullptr);
    EXPECT_EQ(graphics::CurrentOverlaySource(), nullptr);
    ServerInfoOverlay::ObserveDatagram(false, reinterpret_cast<sockaddr*>(&peer), sizeof peer, 54);
}

// STUN needs only the server's address, from the client's log, not the packet hooks.
TEST_F(ServerInfoOverlayTest, PingShowsWhileAnotherOverlayOwnsThePacketHooks) {
    if (!hud::MatchFont("sans-serif:bold")) GTEST_SKIP() << "no font";
    test_support::FakeStun stun("127.0.4.70", true, true);
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.4.70";
    config::OverlaySettings settings;
    settings.ping = true;
    auto owner = Make(settings);
    owner->Start();
    ASSERT_TRUE(owner->hooks_installed());
    auto overlay = Make(settings);
    overlay->Start();
    ASSERT_FALSE(overlay->hooks_installed());
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    ASSERT_NE(source, nullptr);
    source->NoteView(1280, 720, 1.0F);
    GameEvent server = Server();
    server.address = "127.0.4.33";
    overlay->OnGameEvent(server);
    // The HUD is drawn again only when what it shows changes: here, from no ping to one.
    const auto hud = [&]() -> std::uint64_t {
        const auto frame = source->Frame();
        return frame != nullptr && frame->layers[kStats].bitmap != nullptr ? frame->layers[kStats].bitmap->id : 0;
    };
    ASSERT_TRUE(Eventually([&] { return hud() != 0; }));
    const std::uint64_t without_ping = hud();
    stun.Answer();
    EXPECT_TRUE(Eventually([&] { return hud() != 0 && hud() != without_ping; }, std::chrono::seconds(4)));
}

// Some Roblox blocks have no STUN server; Nightcap's list names a same-city block that has one.
TEST_F(ServerInfoOverlayTest, PingTimesASameCityBlockWhenTheServersOwnHasNoStunServer) {
    if (!hud::MatchFont("sans-serif:bold")) GTEST_SKIP() << "no font";
    test_support::FakeStun stun("127.0.7.72", true, true);
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.7.72";
    config::OverlaySettings settings;
    settings.ping = true;
    settings.location = true;
    auto overlay = Make(settings, [](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        if (url != kNightcapServerList.url) return fail("offline");
        return std::string(R"([{"cidr":"127.0.6.0/24","city":"Ashburn","country":"United States"},)"
                           R"({"cidr":"127.0.7.0/24","city":"Ashburn","country":"United States","pop":"iad"}])");
    });
    overlay->Start();
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    ASSERT_NE(source, nullptr);
    source->NoteView(1280, 720, 1.0F);
    GameEvent server = Server();
    server.address = "127.0.6.33";
    overlay->OnGameEvent(server);
    const auto hud = [&]() -> std::uint64_t {
        const auto frame = source->Frame();
        return frame != nullptr && frame->layers[kStats].bitmap != nullptr ? frame->layers[kStats].bitmap->id : 0;
    };
    ASSERT_TRUE(Eventually([&] { return hud() != 0; }));
    const std::uint64_t without_ping = hud();
    stun.Answer();
    EXPECT_TRUE(Eventually([&] { return hud() != 0 && hud() != without_ping; }, std::chrono::seconds(4)));
}

TEST_F(ServerInfoOverlayTest, LeavingTheGameHidesTheHud) {
    if (!hud::MatchFont("sans-serif:bold")) GTEST_SKIP() << "no font";
    config::OverlaySettings settings;
    settings.fps = true;
    auto overlay = Make(settings);
    overlay->Start();
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    ASSERT_NE(source, nullptr);
    source->NoteView(1280, 720, 1.0F);
    overlay->OnGameEvent(Server());
    ASSERT_TRUE(Eventually([&] {
        const auto frame = source->Frame();
        return frame != nullptr && frame->layers[kStats].bitmap != nullptr && frame->layers[kStats].opacity >= 1.0F;
    }));
    EXPECT_EQ(source->Frame()->layers[kPopup].bitmap, nullptr);
    GameEvent left;
    left.kind = GameEvent::Kind::kLeft;
    const auto started = std::chrono::steady_clock::now();
    overlay->OnGameEvent(left);
    ASSERT_TRUE(Eventually([&] { return source->Frame() == nullptr; }, std::chrono::milliseconds(600)));
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(600));
}

TEST_F(ServerInfoOverlayTest, ANewUpdateIntervalInTheConfigAppliesWhilePlaying) {
    if (!hud::MatchFont("sans-serif:bold")) GTEST_SKIP() << "no font";
    config::OverlaySettings settings;
    settings.fps = true;
    settings.update_interval_ms = 4000;
    Write("version: 1\noverlay:\n  fps: true\n  update_interval_ms: 4000\n");
    auto overlay = Make(settings);
    overlay->Start();
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    ASSERT_NE(source, nullptr);
    std::atomic<bool> playing{true};
    // The overlay draws a reading only when the whole-number frame rate changes, so the rate falls about 240 fps a
    // second: no two readings 250 ms apart can match.
    std::thread frames([&] {
        const auto began = std::chrono::steady_clock::now();
        while (playing) {
            source->NoteView(1280, 720, 1.0F);
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
            const double fps = std::max(100.0, 1000.0 - 240.0 * std::fmod(seconds, 3.5));
            std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int>(1e6 / fps)));
        }
    });
    overlay->OnGameEvent(Server());
    const auto readings = [&](std::size_t wanted, std::chrono::milliseconds span) {
        std::set<std::uint64_t> seen;
        const auto until = std::chrono::steady_clock::now() + span;
        while (seen.size() < wanted && std::chrono::steady_clock::now() < until) {
            if (const auto frame = source->Frame(); frame != nullptr && frame->layers[kStats].bitmap != nullptr) {
                seen.insert(frame->layers[kStats].bitmap->id);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return seen.size();
    };
    const std::size_t slow = readings(2, std::chrono::milliseconds(1500));
    Write("version: 1\noverlay:\n  fps: true\n  update_interval_ms: 250\n");
    // At the old 4000 ms, 4 readings take at least 12 s; a slow runner only makes 250 ms take longer.
    const std::size_t fast = readings(4, std::chrono::seconds(10));
    playing = false;
    frames.join();
    EXPECT_LE(slow, 1U);
    EXPECT_GE(fast, 4U);
}

TEST_F(ServerInfoOverlayTest, ShowsTheLocationAsItsOwnLayer) {
    if (!hud::MatchFont("sans-serif:bold")) GTEST_SKIP() << "no font";
    config::OverlaySettings settings;
    settings.location = true;
    settings.ping = true;
    auto overlay = Make(settings);
    overlay->Start();
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    ASSERT_NE(source, nullptr);
    source->NoteView(1920, 1080, 1.0F);
    overlay->OnGameEvent(Server());
    ASSERT_TRUE(Eventually([&] {
        const auto frame = source->Frame();
        return frame != nullptr && frame->layers[kPopup].bitmap != nullptr && frame->layers[kStats].bitmap != nullptr &&
               frame->layers[kPopup].opacity >= 1.0F && frame->layers[kStats].opacity >= 1.0F;
    }));
    const auto frame = source->Frame();
    const graphics::OverlayLayer& popup = frame->layers[kPopup];
    const graphics::OverlayLayer& stats = frame->layers[kStats];
    EXPECT_EQ(popup.bitmap->height, 44U);
    EXPECT_EQ(popup.y, 12);
    EXPECT_EQ(stats.x, 24);
    EXPECT_EQ(stats.y, 1080 - 44 - 24);
    const std::size_t bytes = popup.bitmap->rgba.size() + stats.bitmap->rgba.size();
    EXPECT_LT(bytes, 64U * 1024U);
    RecordProperty("layer_bytes_1080p", static_cast<int>(bytes));
    std::printf("layer bytes at 1080p: popup %zu (%ux%u), hud %zu (%ux%u)\n", popup.bitmap->rgba.size(),
                popup.bitmap->width, popup.bitmap->height, stats.bitmap->rgba.size(), stats.bitmap->width,
                stats.bitmap->height);
}

TEST_F(ServerInfoOverlayTest, EditModeShowsWhatIsSwitchedOnOutsideAGame) {
    config::OverlaySettings settings;
    settings.location = settings.fps = true;
    const auto overlay = Make(settings);
    overlay->Start();
    stack_->NoteView(1280, 720, 1.0F);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(stack_->Frame(), nullptr);
    stack_->Edit(overlay::EditLook{});
    EXPECT_TRUE(
        Eventually([&] { return stack_->Where(overlay::Item::kLocation) && stack_->Where(overlay::Item::kStats); }));
    stack_->Edit(std::nullopt);
    EXPECT_TRUE(Eventually([&] { return stack_->Frame() == nullptr; }));
}

TEST_F(ServerInfoOverlayTest, TakesItsSizeAndOpacityFromTheStack) {
    constexpr auto kItem = overlay::Item::kStats;
    config::OverlaySettings settings;
    settings.fps = true;
    const auto overlay = Make(settings);
    overlay->Start();
    stack_->NoteView(1920, 1080, 1.0F);
    overlay->OnGameEvent(Server());
    // The background, above the text.
    const auto drawn = [&](std::uint32_t height, int alpha) {
        const auto frame = stack_->Frame();
        if (frame == nullptr || frame->layers[kStats].bitmap == nullptr) return false;
        const graphics::OverlayBitmap& bitmap = *frame->layers[kStats].bitmap;
        const std::size_t pixel = std::size_t{bitmap.width} * 3 + bitmap.width / 2;
        return bitmap.height == height && std::abs(bitmap.rgba[pixel * 4 + 3] - alpha) <= 1;
    };
    ASSERT_TRUE(Eventually([&] { return drawn(44, 191); }));
    stack_->SetStyle(kItem, {.size = 1.5F, .opacity = 0.2F});
    EXPECT_TRUE(Eventually([&] { return drawn(66, 51); }));

    const auto shown = [&] {
        stack_->NoteView(1920, 1080, 1.0F);
        return stack_->Frame() != nullptr;
    };
    settings.fps = false;
    overlay->Apply(settings);
    EXPECT_FALSE(stack_->on(kItem));
    EXPECT_TRUE(Eventually([&] { return !shown(); }));
    settings.fps = true;
    overlay->Apply(settings);
    EXPECT_TRUE(stack_->on(kItem));
    overlay->OnGameEvent(Server());
    EXPECT_TRUE(Eventually([&] { return shown() && drawn(66, 51); }));
}

TEST_F(ServerInfoOverlayTest, EditModeShowsWhatIsOffAndSwitchingItOnSavesIt) {
    constexpr auto kItem = overlay::Item::kStats;
    const auto overlay = Make({});
    overlay->Start();
    const overlay::Controls controls = overlay->Controls();
    const auto edit = [&](bool open) {
        stack_->Edit(open ? std::optional(overlay::EditLook{}) : std::nullopt);
        controls.toggled();
    };
    const auto saved = [&](std::string_view key) {
        return config::GetConfigValue(test_support::ReadFile(File()), key);
    };
    stack_->NoteView(1280, 720, 1.0F);
    EXPECT_FALSE(stack_->on(kItem));
    edit(true);
    ASSERT_TRUE(Eventually([&] {
        stack_->NoteView(1280, 720, 1.0F);
        return stack_->Where(kItem) && stack_->Where(overlay::Item::kLocation);
    }));
    EXPECT_EQ(stack_->NameOf(kItem), "Ping/FPS");
    EXPECT_FALSE(overlay->hooks_installed());

    controls.turn(kItem, true);
    ASSERT_TRUE(Eventually([&] { return overlay->hooks_installed() && saved("overlay.ping").value == "true"; }));
    EXPECT_EQ(saved("overlay.fps").value, "true");
    EXPECT_TRUE(stack_->on(kItem));
    Write("version: 1\noverlay:\n  fps: false\n  ping: true\n");
    ASSERT_TRUE(Eventually([&] { return controls.choices(kItem)[1].chosen == 0U; }));
    controls.turn(kItem, false);
    ASSERT_TRUE(Eventually([&] { return !overlay->hooks_installed() && saved("overlay.ping").value == "false"; }));
    controls.turn(kItem, true);
    ASSERT_TRUE(Eventually([&] { return saved("overlay.ping").value == "true"; }));
    EXPECT_EQ(saved("overlay.fps").value, "false") << "only what was on last";
    controls.turn(kItem, false);
    edit(false);
    EXPECT_TRUE(Eventually([&] { return !overlay->worker_running(); }));
}

TEST_F(ServerInfoOverlayTest, TheCountryFlagIsASwitchOnTheLocationsCard) {
    constexpr auto kItem = overlay::Item::kLocation;
    config::OverlaySettings settings;
    settings.location = true;
    const auto overlay = Make(settings);
    overlay->Start();
    const overlay::Controls controls = overlay->Controls();
    const auto saved = [&] {
        return config::GetConfigValue(test_support::ReadFile(File()), "overlay.location_flag").value;
    };
    ASSERT_EQ(controls.choices(kItem).size(), 1U);
    EXPECT_EQ(controls.choices(kItem)[0].label, "Country flag");
    EXPECT_EQ(controls.choices(kItem)[0].chosen, 0U);
    controls.choose(kItem, 0, 1);
    EXPECT_EQ(controls.choices(kItem)[0].chosen, 1U);
    ASSERT_TRUE(Eventually([&] { return saved() == "true"; }));
    controls.choose(kItem, 0, 0);
    ASSERT_TRUE(Eventually([&] { return saved() == "false"; }));
    EXPECT_TRUE(stack_->on(kItem)) << "only the flag goes";
}

TEST_F(ServerInfoOverlayTest, PingAndFpsAreSwitchesOnOneCardAndTheLastOneOffTurnsItOff) {
    constexpr auto kItem = overlay::Item::kStats;
    config::OverlaySettings settings;
    settings.fps = settings.ping = true;
    const auto overlay = Make(settings);
    overlay->Start();
    const overlay::Controls controls = overlay->Controls();
    const auto saved = [&](std::string_view key) {
        return config::GetConfigValue(test_support::ReadFile(File()), key).value;
    };
    const auto on = [&] {
        const std::vector<overlay::Choice> choices = controls.choices(kItem);
        return std::pair(choices[0].chosen, choices[1].chosen);
    };
    EXPECT_EQ(controls.choices(kItem)[0].label, "Ping");
    EXPECT_EQ(controls.choices(kItem)[1].label, "FPS");
    EXPECT_EQ(on(), std::pair(std::size_t{1}, std::size_t{1}));
    controls.choose(kItem, 1, 0);
    EXPECT_EQ(on(), std::pair(std::size_t{1}, std::size_t{0}));
    EXPECT_TRUE(stack_->on(kItem));
    ASSERT_TRUE(Eventually([&] { return saved("overlay.fps") == "false"; }));
    controls.choose(kItem, 0, 0);
    EXPECT_FALSE(stack_->on(kItem));
    ASSERT_TRUE(Eventually([&] { return saved("overlay.ping") == "false"; }));
    controls.turn(kItem, true);
    ASSERT_TRUE(Eventually([&] { return saved("overlay.ping") == "true"; }));
    EXPECT_EQ(on(), std::pair(std::size_t{1}, std::size_t{0})) << "only what was on last";
}

TEST_F(ServerInfoOverlayTest, AClickJustBeforeTheGameClosesIsStillSaved) {
    auto overlay = Make({});
    overlay->Start();
    const overlay::Controls controls = overlay->Controls();
    controls.turn(overlay::Item::kKeys, true);
    controls.choose(overlay::Item::kKeys, 0, 1);
    controls.choose(overlay::Item::kKeys, 1, 2);
    controls.choose(overlay::Item::kKeys, 2, 0);
    controls.choose(overlay::Item::kKeys, 3, 2);
    EXPECT_EQ(controls.choices(overlay::Item::kKeys)[1].chosen, 2U);
    ASSERT_TRUE(Eventually([&] { return stack_->on(overlay::Item::kKeys); }));
    overlay.reset();
    controls.turn(overlay::Item::kKeys, false);
    const std::string text = test_support::ReadFile(File());
    EXPECT_EQ(config::GetConfigValue(text, "overlay.keys").value, "true");
    EXPECT_EQ(config::GetConfigValue(text, "overlay.keys_style").value, "outline");
    EXPECT_EQ(config::GetConfigValue(text, "overlay.keys_preset").value, "full");
    EXPECT_EQ(config::GetConfigValue(text, "overlay.keys_mouse").value, "off");
    EXPECT_EQ(config::GetConfigValue(text, "overlay.keys_device").value, "controller");
}

TEST_F(ServerInfoOverlayTest, ANewPositionTakesADraggedOverlayBackButStoppingDoesNot) {
    config::OverlaySettings settings;
    settings.fps = true;
    const auto overlay = Make(settings);
    overlay->Start();
    stack_->NoteView(1280, 720, 1.0F);
    stack_->Move(overlay::Item::kStats, {500, 300, 80, 44});
    settings.position = config::OverlayPosition::kTopRight;
    overlay->Apply(settings);
    EXPECT_FALSE(stack_->moved(overlay::Item::kStats));
    stack_->Move(overlay::Item::kStats, {500, 300, 80, 44});
    overlay->Stop();
    EXPECT_TRUE(stack_->moved(overlay::Item::kStats));
}

}
}
