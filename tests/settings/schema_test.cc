// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>

#include "nightcap/config/key_table.h"
#include "nightcap/settings/layout.h"
#include "nightcap/settings/schema.h"

namespace nightcap::settings {
namespace {

std::vector<std::string_view> LaidOutKeys() {
    std::vector<std::string_view> keys;
    for (const Page& page : Layout()) {
        for (const Group& group : page.groups) {
            if (!group.switch_key.empty()) keys.push_back(group.switch_key);
            for (const Row& row : group.rows) keys.insert(keys.end(), row.keys.begin(), row.keys.end());
        }
    }
    return keys;
}

TEST(LayoutTest, EverySettingIsLaidOutOnceAndEveryLaidOutKeyIsASetting) {
    std::map<std::string_view, int> seen;
    for (std::string_view key : LaidOutKeys()) {
        ++seen[key];
        EXPECT_NE(FindSetting(key), nullptr) << key;
    }
    // The vr.* keys stay valid in config.yaml but have no tab.
    for (const Setting& setting : Catalogue()) {
        EXPECT_EQ(seen[setting.key], setting.key.starts_with("vr.") ? 0 : 1) << setting.key;
    }
    EXPECT_EQ(seen.size(), Catalogue().size());
}

TEST(LayoutTest, TabsInTheDesignOrderWithUniqueGroupIds) {
    std::vector<std::string_view> titles;
    std::set<std::string_view> groups;
    for (const Page& page : Layout()) {
        titles.push_back(page.title);
        EXPECT_FALSE(page.icon.empty());
        EXPECT_EQ(FindPage(page.id), &page);
        EXPECT_EQ(page.groups.empty(), page.kind == PageKind::kFlags) << page.id;
        for (const Group& group : page.groups) {
            EXPECT_TRUE(groups.insert(group.id).second) << group.id;
            EXPECT_FALSE(group.title.empty());
        }
    }
    EXPECT_EQ(titles, (std::vector<std::string_view>{
                          "Game", "Overlays", "Graphics", "Mods", "FFlags", "Network", "Discord", "Appearance",
                          "Launcher", "System"}));
    EXPECT_EQ(FindPage("nowhere"), nullptr);
}

TEST(LayoutTest, EveryPageHasASidebarSectionAndSectionsStayTogether) {
    std::set<std::string_view> finished;
    std::string_view current;
    for (const Page& page : Layout()) {
        EXPECT_FALSE(page.section.empty()) << page.id;
        if (page.section != current) {
            EXPECT_FALSE(finished.contains(page.section)) << page.section << " is split by " << current;
            finished.insert(current);
            current = page.section;
        }
        std::set<std::string_view> headings;
        std::string_view heading;
        for (const Group& group : page.groups) {
            if (group.section == heading) continue;
            EXPECT_TRUE(headings.insert(group.section).second) << page.id << ": " << group.section << " is split";
            heading = group.section;
        }
    }
}

TEST(LayoutTest, CardSwitchesAreTogglesAndRowsThatShareALineAreAlike) {
    for (const Page& page : Layout()) {
        for (const Group& group : page.groups) {
            if (!group.switch_key.empty()) {
                EXPECT_EQ(FindSetting(group.switch_key)->control, Control::kToggle);
            }
            for (const Row& row : group.rows) {
                ASSERT_FALSE(row.keys.empty()) << group.id;
                const Control first = FindSetting(row.keys.front())->control;
                for (std::string_view key : row.keys) EXPECT_EQ(FindSetting(key)->control, first) << key;
                EXPECT_TRUE(row.keys.size() == 1 || !row.label.empty()) << group.id;
                EXPECT_TRUE(row.zero_label.empty() || FindSetting(row.keys.front())->minimum == 0) << row.keys.front();
            }
        }
    }
}

TEST(LayoutTest, AKeyIsFoundWithItsPageGroupAndRow) {
    const Placement height = FindPlacement("window.height");
    ASSERT_NE(height.row, nullptr);
    EXPECT_EQ(height.page->id, "game");
    EXPECT_EQ(height.group->id, "window");
    EXPECT_EQ(height.row->label, "Starting size");
    const Placement presence = FindPlacement("integrations.discord_rpc.enabled");
    EXPECT_EQ(presence.group->id, "presence");
    EXPECT_EQ(presence.row, nullptr);
    EXPECT_EQ(FindPlacement("no.such.key").page, nullptr);
}

TEST(LayoutTest, HowFramesAreDrawnHasAPageOfItsOwn) {
    const auto on = [](const char* page, std::initializer_list<const char*> keys) {
        for (const char* key : keys) {
            const Placement placement = FindPlacement(key);
            ASSERT_NE(placement.page, nullptr) << key;
            EXPECT_EQ(placement.page->id, page) << key;
        }
    };
    on("graphics", {"graphics.frame_rate_limit", "graphics.upscaler", "graphics.anti_aliasing", "graphics.sharpness",
                    "graphics.bloom", "graphics.bloom_threshold", "graphics.gpu", "performance.gamemode"});
    on("game", {"window.high_dpi", "input.system_cursor"});
    on("overlays", {"overlay.edit_key", "overlay.fps", "overlay.location", "overlay.keys", "performance.mangohud"});
    on("game",
       {"audio.output_device", "launch.wrapper", "runtime.headless", "runtime.do_not_disturb", "appearance.theme"});
    on("launcher", {"launcher.after_play", "runtime.app_menu_entry"});
    for (const char* key : {"launcher.after_play", "launcher.reopen_after_game"}) {
        EXPECT_EQ(FindPlacement(key).row->side, Side::kPlayer) << key;
    }
    EXPECT_FALSE(FindPlacement("launcher.open_game_directly").row->studio_hint.empty());
    EXPECT_EQ(FindPlacement("appearance.theme").group->id, "roblox_menus");
    EXPECT_EQ(FindPage("visuals"), nullptr);
    on("appearance", {"launcher.desktop_colors", "launcher.system_title_bar", "launcher.corner_radius",
                      "launcher.window_opacity", "launcher.text_size", "launcher.blur_desktop"});
    // The title bar, corners, see-through and glass share one card; it hides Glass where the desktop can't blur. The
    // title bar leads, since Corners needs Nightcap's own.
    const Placement surface = FindPlacement("launcher.corner_radius");
    EXPECT_EQ(surface.group->kind, GroupKind::kSurface);
    for (const char* key : {"launcher.system_title_bar", "launcher.blur_desktop", "launcher.window_opacity"}) {
        EXPECT_EQ(FindPlacement(key).group, surface.group) << key;
    }
    EXPECT_EQ(FindPlacement("launcher.system_title_bar").row, &surface.group->rows.front());
    EXPECT_TRUE(std::ranges::none_of(surface.page->groups, [](const Group& group) { return group.id == "frame"; }));
    // The themes lead the page; their tiles stand in for the desktop colors switch.
    const Placement theme = FindPlacement("launcher.desktop_colors");
    EXPECT_EQ(theme.group, &theme.page->groups.front());
    EXPECT_EQ(theme.group->kind, GroupKind::kThemes);
    // The accent's swatches sit in the theme's card, under its tiles.
    EXPECT_EQ(FindPlacement("launcher.accent").group, theme.group);
    // The background follows the theme, in one card that also says why a picture can't be shown.
    on("appearance", {"launcher.background", "launcher.background_file", "launcher.background_fit",
                      "launcher.background_dim", "launcher.background_blur"});
    const Placement background = FindPlacement("launcher.background");
    EXPECT_EQ(background.group, &background.page->groups[1]);
    EXPECT_EQ(background.group->kind, GroupKind::kBackground);
    for (const char* key :
         {"launcher.background_file", "launcher.background_fit", "launcher.background_dim",
          "launcher.background_blur"}) {
        EXPECT_EQ(FindPlacement(key).group, background.group) << key;
    }
    const Placement strength = FindPlacement("graphics.bloom");
    const Placement threshold = FindPlacement("graphics.bloom_threshold");
    EXPECT_EQ(strength.group, threshold.group);
    EXPECT_LT(strength.row, threshold.row);
}

TEST(SchemaTest, EveryDependentSettingSaysWhyItIsOff) {
    for (const Setting& setting : Catalogue()) {
        EXPECT_EQ(setting.active_when_any.empty() && setting.active_when_all.empty(), setting.inactive_reason.empty())
            << setting.key;
    }
}

TEST(SchemaTest, GlassWorksWithOrWithoutAPictureAndLeavesDimAlone) {
    const auto with = [](std::string background, bool glass) {
        return [background, glass](std::string_view key) {
            if (key == "launcher.background") return Value(background);
            if (key == "launcher.blur_desktop") return Value(glass);
            return Value();
        };
    };
    const Setting& glass = *FindSetting("launcher.blur_desktop");
    EXPECT_EQ(glass.label, "Glass");
    EXPECT_TRUE(IsActive(glass, with("none", false)));
    EXPECT_TRUE(IsActive(glass, with("picture", false)));
    const Setting& dim = *FindSetting("launcher.background_dim");
    EXPECT_FALSE(IsActive(dim, with("none", true)));
    EXPECT_TRUE(IsActive(dim, with("picture", true)));
}

TEST(SchemaTest, VsyncSitsUnderThePresentModeThatTakesItOverUnlessAuto) {
    const Placement placed = FindPlacement("graphics.vsync");
    ASSERT_NE(placed.row, nullptr);
    EXPECT_EQ(placed.group->id, "frame_rate");
    ASSERT_NE(placed.row, &placed.group->rows.front());
    EXPECT_EQ((placed.row - 1)->keys.front(), "graphics.present_mode");
    const Setting& vsync = *FindSetting("graphics.vsync");
    const auto with = [](std::optional<std::string> mode) {
        return [mode](std::string_view key) { return key == "graphics.present_mode" && mode ? Value(*mode) : Value(); };
    };
    EXPECT_TRUE(IsActive(vsync, with(std::nullopt)));
    EXPECT_TRUE(IsActive(vsync, with("auto")));
    for (const char* mode : {"fifo", "mailbox", "immediate"}) EXPECT_FALSE(IsActive(vsync, with(mode))) << mode;
    EXPECT_EQ(CanonicalChoice(*FindSetting("graphics.present_mode"), "auto"), "");
    // Unset and an old `auto` both mean off, so there is no third choice.
    ASSERT_EQ(vsync.choices.size(), 2U);
    EXPECT_EQ(CanonicalChoice(vsync, ""), "off");
    EXPECT_EQ(CanonicalChoice(vsync, "auto"), "off");
}

TEST(SchemaTest, TheUpscalerSitsAboveTheRenderScaleItTurnsOn) {
    const Placement upscaler = FindPlacement("graphics.upscaler");
    const Placement scale = FindPlacement("graphics.render_scale");
    ASSERT_NE(upscaler.row, nullptr);
    ASSERT_NE(scale.row, nullptr);
    EXPECT_EQ(upscaler.group, scale.group);
    EXPECT_LT(upscaler.row, scale.row);
    const Setting& render_scale = *FindSetting("graphics.render_scale");
    const auto with = [](std::optional<std::string> choice) {
        return
            [choice](std::string_view key) { return key == "graphics.upscaler" && choice ? Value(*choice) : Value(); };
    };
    EXPECT_FALSE(IsActive(render_scale, with(std::nullopt)));
    EXPECT_TRUE(IsActive(render_scale, with("sgsr2")));
    EXPECT_TRUE(IsActive(render_scale, with("fsr3")));
    EXPECT_EQ(CanonicalChoice(*FindSetting("graphics.upscaler"), "off"), "");
}

TEST(SchemaTest, AntiAliasingAndSharpeningShareAGroupApartFromTheUpscaler) {
    const Placement picker = FindPlacement("graphics.upscaler");
    const Placement anti_aliasing = FindPlacement("graphics.anti_aliasing");
    const Placement amount = FindPlacement("graphics.sharpness");
    ASSERT_NE(picker.row, nullptr);
    ASSERT_NE(anti_aliasing.row, nullptr);
    ASSERT_NE(amount.row, nullptr);
    EXPECT_NE(picker.group, anti_aliasing.group);
    EXPECT_EQ(anti_aliasing.group, amount.group);
    EXPECT_EQ(anti_aliasing.row + 1, amount.row);
}

TEST(SchemaTest, SharpeningIsOffAloneAndStaysOnWithAnUpscalerOrAntiAliasing) {
    const Setting& sharpness = *FindSetting("graphics.sharpness");
    EXPECT_EQ(FindSetting("graphics.sharpen_without_upscaler"), nullptr);
    const auto with = [](std::string_view row, std::string choice) {
        return [row, choice](std::string_view key) { return key == row ? Value(choice) : Value(); };
    };
    const auto nothing = with("", "");
    EXPECT_TRUE(IsActive(sharpness, nothing)) << "sharpening alone needs no other setting";
    EXPECT_FALSE(IsRequired(sharpness, nothing));
    EXPECT_EQ(ShownNumber(sharpness, 0, false), 0);
    for (const auto& on :
         {with("graphics.upscaler", "sgsr2"), with("graphics.upscaler", "fsr3"), with("graphics.anti_aliasing", "taa"),
          with("graphics.anti_aliasing", "smaa")}) {
        EXPECT_TRUE(IsRequired(sharpness, on));
    }
    EXPECT_EQ(ShownNumber(sharpness, 0, true), 80);
    EXPECT_EQ(ShownNumber(sharpness, 35, true), 35);
    EXPECT_EQ(ShownNumber(sharpness, 5, false), 20);
    EXPECT_EQ(NumberValue(sharpness, 0), 0) << "the Off choice";
    EXPECT_EQ(NumberValue(sharpness, 7), 20);
    EXPECT_EQ(NumberValue(sharpness, 100), 100);
    const config::KeyInfo* key = config::FindConfigKey("graphics.sharpness");
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(key->default_text, "0");
}

TEST(SchemaTest, TheGameSharpensWhatTheSettingsPageShows) {
    config::GraphicsSettings graphics;
    EXPECT_EQ(config::EffectiveSharpness(graphics), 0);
    graphics.sharpness = 5;
    EXPECT_EQ(config::EffectiveSharpness(graphics), 20);
    graphics.sharpness = 0;
    graphics.anti_aliasing = config::AntiAliasing::kSmaa;
    EXPECT_EQ(config::EffectiveSharpness(graphics), 80);
    graphics.anti_aliasing = config::AntiAliasing::kOff;
    graphics.upscaler = config::Upscaler::kSgsr2;
    graphics.sharpness = 45;
    EXPECT_EQ(config::EffectiveSharpness(graphics), 45);
}

TEST(SchemaTest, AntiAliasingOnlyCountsWithoutAnUpscaler) {
    const Setting& setting = *FindSetting("graphics.anti_aliasing");
    EXPECT_EQ(setting.control, Control::kChoice);
    EXPECT_EQ(CanonicalChoice(setting, "off"), "");
    const auto with = [](std::optional<std::string> upscaler, std::optional<std::string> mode) {
        return [upscaler, mode](std::string_view key) {
            if (key == "graphics.upscaler" && upscaler) return Value(*upscaler);
            if (key == "graphics.anti_aliasing" && mode) return Value(*mode);
            return Value();
        };
    };
    EXPECT_TRUE(IsActive(setting, with(std::nullopt, std::nullopt)));
    EXPECT_TRUE(IsActive(setting, with("off", std::nullopt)));
    EXPECT_FALSE(IsActive(setting, with("sgsr2", std::nullopt)));
    EXPECT_FALSE(IsActive(setting, with("fsr3", std::nullopt)));
    EXPECT_EQ(CanonicalChoice(setting, "smaa"), "smaa");
    EXPECT_FALSE(CanonicalChoice(setting, "fsr3").has_value()) << "an upscaler is not an anti-aliasing choice";
    const config::KeyInfo* key = config::FindConfigKey("graphics.anti_aliasing");
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(key->default_text, "off");
}

TEST(SchemaTest, EveryConfigKeyHasARowExceptThoseDeliberatelyLeftOut) {
    const std::set<std::string_view> without_row;
    const std::map<std::string_view, std::string_view> reached_through = {
        {"network.proxy_host", "network.proxy"}, {"network.proxy_port", "network.proxy"}};
    for (const config::KeyInfo& key : config::ConfigKeys()) {
        if (without_row.contains(key.path)) continue;
        const auto via = reached_through.find(key.path);
        EXPECT_NE(FindSetting(via == reached_through.end() ? key.path : via->second), nullptr) << key.path;
    }
    EXPECT_NE(FindSetting("updates.automatic"), nullptr);
    EXPECT_NE(FindSetting("updates.nightcap_automatic"), nullptr);
}

TEST(SchemaTest, ChoicesAreWhatTheLoaderAccepts) {
    for (const Setting& setting : Catalogue()) {
        const config::KeyInfo* key = config::FindConfigKey(setting.key);
        if (key == nullptr || key->kind != config::KeyKind::kNames) continue;
        for (const Choice& choice : setting.choices) {
            if (choice.value.empty()) continue;
            EXPECT_NE(std::ranges::find(key->names, choice.value), key->names.end())
                << setting.key << " " << choice.value;
        }
        for (const Alias& alias : setting.aliases)
            EXPECT_TRUE(CanonicalChoice(setting, alias.spelling)) << alias.spelling;
    }
}

TEST(SchemaTest, TheUpdateIntervalOffersTimesTheLoaderAccepts) {
    const Setting* interval = FindSetting("overlay.update_interval_ms");
    ASSERT_NE(interval, nullptr);
    EXPECT_EQ(interval->default_value, Value(std::string("500")));
    std::vector<std::string_view> labels;
    for (const Choice& choice : interval->choices) {
        EXPECT_FALSE(config::ConfigValueRefusal(interval->key, choice.value)) << choice.value;
        labels.push_back(choice.label);
    }
    EXPECT_EQ(labels, (std::vector<std::string_view>{"0.25 s", "0.5 s", "1 s", "2 s", "4 s"}));
}

TEST(SchemaTest, NumberRangesComeFromTheKeyTable) {
    for (const Setting& setting : Catalogue()) {
        if (setting.control != Control::kNumber && setting.control != Control::kSlider) continue;
        const config::KeyInfo* key = config::FindConfigKey(setting.key);
        ASSERT_NE(key, nullptr) << setting.key;
        EXPECT_EQ(setting.minimum, key->minimum) << setting.key;
        if (setting.key == "performance.cpu_cores") continue;
        EXPECT_EQ(setting.maximum, key->maximum) << setting.key;
    }
    // The slider stops at this computer's CPU threads; the file takes up to 1024.
    EXPECT_EQ(FindSetting("performance.cpu_cores")->maximum, sysconf(_SC_NPROCESSORS_ONLN));
    EXPECT_EQ(FindSetting("window.width")->maximum, 0x7fffffff);
    EXPECT_EQ(FindSetting("overlay.location_offset")->maximum, 200);
}

TEST(SchemaTest, TheseSettingsApplyWithoutARestart) {
    std::set<std::string_view> live;
    for (const Setting& setting : Catalogue()) {
        if (setting.applies == Applies::kLive) live.insert(setting.key);
    }
    EXPECT_EQ(live, (std::set<std::string_view>{
                        "overlay.location",
                        "overlay.location_flag",
                        "overlay.location_offset",
                        "overlay.fps",
                        "overlay.ping",
                        "overlay.position",
                        "overlay.update_interval_ms",
                        "overlay.edit_key",
                        "overlay.keys",
                        "overlay.keys_style",
                        "overlay.keys_preset",
                        "overlay.keys_mouse",
                        "overlay.keys_device",
                        "overlay.keys_controller",
                        "launcher.open_game_directly",
                        "launcher.after_play",
                        "launcher.server_history",
                        "launcher.check_servers",
                        "launcher.play_time",
                        "launcher.system_title_bar",
                        "launcher.corner_radius",
                        "launcher.window_opacity",
                        "launcher.text_size",
                        "launcher.desktop_colors",
                        "launcher.accent",
                        "launcher.background",
                        "launcher.background_file",
                        "launcher.background_fit",
                        "launcher.background_dim",
                        "launcher.background_blur",
                        "launcher.background_scene",
                        "launcher.renderer",
                        "launcher.blur_desktop",
                        "launcher.reopen_after_game",
                        "window.close_on_leave",
                        "input.system_cursor",
                        "input.controller_deadzone",
                        "input.anti_afk",
                        "performance.memory_limit_mb",
                        "graphics.sharpness",
                        "vr.frame_rate_limit",
                        "vr.hand_pose",
                        "vr.hand_pitch",
                        "vr.world_scale",
                        "window.title",
                        "integrations.discord_rpc.show_place_name",
                        "integrations.discord_rpc.show_elapsed_time",
                        "integrations.discord_rpc.game_status",
                        "integrations.discord_rpc.join.enabled",
                        "integrations.discord_rpc.join.public_servers_only",
                        "integrations.discord_rpc.join.button_label",
                        "integrations.discord_rpc.text.title",
                        "integrations.discord_rpc.text.playing",
                        "integrations.discord_rpc.text.state",
                        "integrations.discord_rpc.text.browsing",
                        "integrations.discord_rpc.text.joining",
                        "integrations.discord_rpc.text.unknown_place",
                        "integrations.discord_rpc.images.large",
                        "integrations.discord_rpc.images.large_text",
                        "integrations.discord_rpc.images.small",
                        "integrations.discord_rpc.images.small_text"}));
}

TEST(SchemaTest, ReopeningFollowsAfterPlay) {
    const Setting& reopen = *FindSetting("launcher.reopen_after_game");
    EXPECT_EQ(reopen.default_value, Value(false));
    ASSERT_EQ(reopen.active_when_any.size(), 1u);
    EXPECT_EQ(reopen.active_when_any.front().key, "launcher.after_play");
    EXPECT_EQ(reopen.active_when_any.front().test, settings::Test::kNotEqual);
    EXPECT_EQ(reopen.active_when_any.front().value, "keep");
    const auto with = [](std::optional<std::string> choice) {
        return [choice](std::string_view key) {
            return key == "launcher.after_play" && choice ? Value(*choice) : Value();
        };
    };
    EXPECT_FALSE(IsActive(reopen, with(std::nullopt))) << "unset is Stay open";
    EXPECT_FALSE(IsActive(reopen, with("keep")));
    EXPECT_TRUE(IsActive(reopen, with("minimize")));
    EXPECT_TRUE(IsActive(reopen, with("close")));
    const std::span<const Choice> after_play = FindSetting("launcher.after_play")->choices;
    ASSERT_EQ(after_play.size(), 3u);
    EXPECT_EQ(after_play[1].value, "minimize");
    EXPECT_EQ(after_play[1].label, "Minimize to tray");
}

TEST(SchemaTest, DefaultsAreTheDocumentedOnes) {
    EXPECT_EQ(FindSetting("overlay.location_offset")->default_value, Value(std::int64_t{12}));
    EXPECT_EQ(FindSetting("appearance.theme")->default_value, Value(std::string("roblox")));
    EXPECT_EQ(FindSetting("updates.automatic")->default_value, Value(true));
    EXPECT_EQ(FindSetting("launcher.text_size")->default_value, Value(std::int64_t{100}));
    EXPECT_EQ(FindSetting("launcher.text_size")->minimum, 80);
    EXPECT_EQ(FindSetting("launcher.text_size")->maximum, 160);
    EXPECT_EQ(FindSetting("updates.nightcap_automatic")->default_value, Value(true));
    EXPECT_EQ(FindSetting("assets.overlay")->default_value, Value(true));
    EXPECT_EQ(FindSetting("graphics.vsync")->default_value, Value(std::string("off")));
    EXPECT_EQ(EffectiveValue(*FindSetting("graphics.frame_rate_limit"), Value()), Value(FrameRate{}));
}

TEST(SchemaTest, ChoicesMapDefaultsAndOtherSpellings) {
    const Setting& scheme = *FindSetting("network.proxy_scheme");
    EXPECT_EQ(CanonicalChoice(scheme, ""), "http");
    EXPECT_EQ(CanonicalChoice(scheme, "https"), "http");
    EXPECT_EQ(CanonicalChoice(scheme, "socks5h"), "socks5");
    EXPECT_FALSE(CanonicalChoice(scheme, "ftp"));
    const Setting& vsync = *FindSetting("graphics.vsync");
    EXPECT_EQ(CanonicalChoice(vsync, "auto"), "off");
    EXPECT_TRUE(SameValue(scheme, Value(std::string("https")), Value()));
    EXPECT_FALSE(SameValue(scheme, Value(std::string("socks")), Value()));
}

TEST(SchemaTest, ValuesAreTypedAtTheFileBoundary) {
    const Setting& rate = *FindSetting("graphics.frame_rate_limit");
    EXPECT_EQ(ParseValue(rate, "display"), Value(FrameRate{FrameRate::Mode::kDisplay, 0}));
    EXPECT_EQ(ParseValue(rate, "144"), Value(FrameRate{FrameRate::Mode::kFixed, 144}));
    EXPECT_EQ(ParseValue(rate, "fast"), Value(std::string("fast")));
    EXPECT_EQ(FormatValue(rate, FrameRate{}), std::nullopt);
    EXPECT_EQ(FormatValue(rate, FrameRate{FrameRate::Mode::kUnlimited, 0}), "unlimited");
    const Setting& width = *FindSetting("window.width");
    EXPECT_EQ(ParseValue(width, "800"), Value(std::int64_t{800}));
    EXPECT_EQ(ParseValue(width, "wide"), Value(std::string("wide")));
    EXPECT_FALSE(SameValue(width, Value(std::string("wide")), Value(std::int64_t{0})));
    const Setting& toggle = *FindSetting("overlay.fps");
    EXPECT_EQ(ParseValue(toggle, "true"), Value(true));
    EXPECT_EQ(ParseValue(toggle, std::nullopt), Value());
    EXPECT_EQ(ParseValue(*FindSetting("network.ca_bundle"), "/a.pem"), Value(std::filesystem::path("/a.pem")));
}

TEST(SchemaTest, NumberValueRoundsAndClampsToTheRowRange) {
    const Setting& offset = *FindSetting("overlay.location_offset");
    EXPECT_EQ(NumberValue(offset, 12.4), 12);
    EXPECT_EQ(NumberValue(offset, 12.6), 13);
    EXPECT_EQ(NumberValue(offset, -5), 0);
    EXPECT_EQ(NumberValue(offset, 900), 200);
    EXPECT_EQ(NumberValue(*FindSetting("window.width"), 1e30), 0x7fffffff);
}

}
}
