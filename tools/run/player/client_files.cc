// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/client_files.h"

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "launch/launch_flags.h"
#include "launch/screen.h"
#include "launch/trust.h"
#include "nightcap/config/client_settings.h"
#include "nightcap/config/theme_sync.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/texture_overrides.h"
#include "nightcap/desktop/dialog.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/appearance.h"
#endif
#include "nightcap/graphics/custom_font.h"
#ifdef NIGHTCAP_HAS_TEXTURE_OVERRIDES
#include "nightcap/graphics/texture_override.h"
#endif
#include "nightcap/perf/frame_rate.h"
#include "nightcap/perf/saved_graphics.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/runtime/text_file.h"
#include "nightcap/settings/replacements.h"
#ifdef NIGHTCAP_HAS_VR
#include "player/vr_flags.h"
#endif

namespace nightcap::run {
namespace {

// The files "System cursor" stands in for; call after every overlay so each is read as the client will read it.
void know_stock_cursors(const std::filesystem::path& bundle) {
    const std::filesystem::path resources = bundle / "Contents/Resources";
    using nightcap::darwin::appkit::StockCursor;
    // The arrow first, so one picture picked for every cursor stays an arrow.
    constexpr std::pair<const char*, StockCursor> kFiles[] = {
        {"ArrowFarCursor.png", StockCursor::kArrow},
        {"ArrowCursor.png", StockCursor::kPointer},
        {"IBeamCursor.png", StockCursor::kText}};
    int known = 0;
    for (const char* root : {"content/textures", "ExtraContent/textures", "PlatformContent/pc/textures"}) {
        for (const char* folder : {"", "Cursors/KeyboardMouse/"}) {
            const std::filesystem::path stock = resources / root / folder;
            for (const auto& [name, cursor] : kFiles) {
                known += nightcap::darwin::appkit::add_stock_cursor(stock / name, cursor) ? 1 : 0;
            }
        }
    }
    std::fprintf(stderr, "[nightcap] system cursor: %d standard cursor files known\n", known);
}

bool desktop_prefers_dark() {
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    return nightcap::desktop::ReadDesktopColorScheme() == nightcap::desktop::ColorScheme::kDark;
#else
    return false;
#endif
}

}

bool prepare_client_files(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                          const Session& session, const std::filesystem::path& bundle, bool headless) {
    const nightcap::config::Settings& settings = session.settings;
    const std::filesystem::path fflags = paths.config_root() / "fflags.json";
    const nightcap::config::ClientSettingsJson built = nightcap::config::BuildClientSettings(fflags);
    std::string error = built.error;
    const bool high_dpi = settings.window.high_dpi && !headless && !session.vr;
    std::string json = nightcap::run::AddLaunchFlags(built.json, high_dpi);
#ifdef NIGHTCAP_HAS_VR
    if (session.vr) {
        json = nightcap::run::AddVrFlags(json, settings.vr.spatial_toolbar);
    }
#endif
    const bool dark = nightcap::config::SyncTheme(
        {.config = paths.config_file(),
         .app_storage = nightcap::runtime::RobloxDataRoot(paths) / "LocalStorage/appStorage.json",
         .synced = paths.state_root() / "theme-sync"},
        settings.appearance.theme, desktop_prefers_dark());
    nightcap::darwin::set_appearance(dark ? nightcap::darwin::appkit::Appearance::kDark
                                          : nightcap::darwin::appkit::Appearance::kLight);
    const std::filesystem::path file = paths.state_root() / "ClientAppSettings.json";
    if (built && !nightcap::config::WriteClientSettingsFile(file, json, &error)) error = "FFlags: " + error;
    if (!error.empty()) {
        std::fprintf(stderr, "nightcap: %s\n", error.c_str());
        (void)nightcap::desktop::ShowFailureDialog(environment, "Nightcap could not apply your FFlags.\n\n" + error);
        return false;
    }
    nightcap::darwin::overlay_file(bundle / "Contents/MacOS/ClientSettings/ClientAppSettings.json", file);
    if (const auto ca_bundle = roblox_ca_bundle(settings, paths)) {
        nightcap::darwin::overlay_file(bundle / "Contents/Resources/ssl/cacert.pem", *ca_bundle);
    }
    if (built.from_file > 0) std::fprintf(stderr, "[nightcap] %zu FFlags from %s\n", built.from_file, fflags.c_str());

    const nightcap::perf::FrameRate rate = nightcap::config::ToFrameRate(settings.graphics.frame_rate_limit);
    double display_hz = 0;
#ifdef NIGHTCAP_HAS_SDL
    const bool vrr = rate.mode == nightcap::perf::FrameRate::Mode::kVrr;
    const bool vrr_screen = vrr && any_screen_can_do_vrr();
    if (vrr && !vrr_screen)
        std::fprintf(stderr, "[nightcap] frame-rate cap: VRR is set, but no connected screen supports it\n");
    // The client reads its cap before it opens a window, so SDL has to start here.
    if ((rate.mode == nightcap::perf::FrameRate::Mode::kDisplay || vrr_screen) && !headless)
        display_hz = primary_screen_hz();
#endif
    if (const std::optional<int> cap = nightcap::perf::saved_settings_cap(rate, display_hz)) {
        if (const auto written =
                nightcap::perf::write_saved_settings_cap(nightcap::runtime::RobloxDataRoot(paths), *cap);
            !written) {
            std::fprintf(stderr, "[nightcap] frame-rate cap: %s\n", written.error().message.c_str());
        }
    }
    const nightcap::runtime::TextRead saved_settings = nightcap::runtime::ReadTextFile(
        nightcap::runtime::RobloxDataRoot(paths) / "GlobalBasicSettings_13.xml", true, 1 << 20);
    if (saved_settings && !saved_settings.missing) {
        const std::string quality = nightcap::perf::DescribeSavedGraphics(
            nightcap::perf::ParseSavedGraphics(saved_settings.text),
            nightcap::perf::FlagNumber(json, nightcap::perf::kQualityOverrideFlag));
        std::fprintf(stderr, "%s\n", quality.c_str());
    }
    // An empty folder would only add a failed lookup to every file the client opens.
    if (std::error_code empty_error;
        settings.assets.overlay && !std::filesystem::is_empty(paths.asset_overlay_dir(), empty_error) && !empty_error) {
        nightcap::darwin::overlay_directory(bundle / "Contents/Resources", paths.asset_overlay_dir());
    }
    const auto font = nightcap::graphics::PrepareCustomFontOverlay(
        paths.custom_font_dir(), bundle / "Contents/Resources/content/fonts", paths.custom_font_overlay_dir());
    if (!font) {
        std::fprintf(stderr, "[nightcap] custom font: %s\n", font.error().message.c_str());
    } else if (const std::optional<nightcap::graphics::CustomFontOverlay>& overlay = *font) {
        nightcap::darwin::overlay_directory(bundle / "Contents/Resources", overlay->root);
        std::fprintf(stderr, "[nightcap] custom font: %zu fonts and %zu families use it\n", overlay->fonts_linked,
                     overlay->families_rewritten);
    }
    const std::vector<nightcap::settings::ReplacementOverlay> replaced = nightcap::settings::HoldReplacementOverlays(
        nightcap::settings::PlanReplacementOverlays(paths.replacements_dir(), bundle / "Contents/Resources"));
    for (const auto& [guest, host] : replaced) nightcap::darwin::overlay_file(guest, host);
    if (!replaced.empty()) std::fprintf(stderr, "[nightcap] your cursors and sounds: %zu files\n", replaced.size());
    know_stock_cursors(bundle);
    nightcap::darwin::appkit::set_system_cursors(settings.input.system_cursor);
    nightcap::darwin::appkit::set_anti_afk(settings.input.anti_afk);
    nightcap::darwin::set_inert_ads(settings.runtime.do_not_disturb);
#ifdef NIGHTCAP_HAS_TEXTURE_OVERRIDES
    const std::optional<std::string> dump = environment.Get("NIGHTCAP_TEXTURE_DUMP_DIR");
    nightcap::graphics::TextureOverrideOptions override_options;
    override_options.watch = true;
    auto overrides = std::make_shared<nightcap::graphics::TextureOverrides>(
        settings.assets.texture_overrides ? paths.texture_override_dir().string() : std::string(),
        dump.value_or(std::string()), override_options);
    if (overrides->enabled()) {
        if (overrides->overriding()) {
            std::fprintf(stderr, "[nightcap] texture overrides from %s\n", paths.texture_override_dir().c_str());
        }
        if (overrides->dumping()) std::fprintf(stderr, "[nightcap] dumping textures to %s\n", dump->c_str());
        nightcap::darwin::set_texture_overrides(std::move(overrides));
    }
#endif
    return true;
}

}
