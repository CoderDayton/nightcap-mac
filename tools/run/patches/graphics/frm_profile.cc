// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

constexpr std::string_view kProfileFlag = "FStringFRMLockstepProfileOverride";
constexpr std::string_view kExpectedObject = "[FLog::FRM] Profile override: expected JSON object";
constexpr std::string_view kSmallShadowCull = R"({"CullPixelsShadowMapLow":8.0,"CullPixelsShadowMapHigh":8.0})";

// The register holding the client and the string's stack slot vary between builds.
constexpr std::int16_t kProfileSetup[] = {
    0x8a, 0x05, X,    X,    X,    X,    0x80, 0x3d, X,    X,    X,    X,    0x01, 0x75, 0x18, 0x84, 0xc0, 0x74, 0x2b,
    0x0f, 0xb6, 0x05, X,    X,    X,    X,    0xa8, 0x01, 0x74, 0x0f, 0x48, 0x8b, 0x05, X,    X,    X,    X,    0xeb,
    0x08, 0x84, 0xc0, 0x75, 0x09, 0xeb, 0x41, 0xd1, 0xe8, 0x48, 0x85, 0xc0, 0x74, 0x0a, 0x4c, 0x89, X,    0xe8, X,
    X,    X,    X,    0xeb, 0x30, 0x48, 0x8d, 0x35, X,    X,    X,    X,    0x48, 0x8d, 0x7d, X,    0xe8, X,    X,
    X,    X,    0x48, 0x8d, 0x7d, X,    0x4c, 0x89, X,    0xba, 0x16, 0x00, 0x00, 0x00, 0xe8, X,    X,    X,    X};
constexpr std::size_t kModerateFlagAt = 6, kModerateBranchAt = 13, kOverrideStringAt = 19, kParseCallAt = 90;
constexpr std::int16_t kParsePrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56,
                                           0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x81, 0xec};
constexpr std::size_t kParseReplayed = 12;
constexpr std::size_t kParseReach = 0x1000;
constexpr unsigned char kAlwaysModerate[] = {0x90, 0x90};

struct GuestString {
    std::uint64_t capacity = 0;
    std::uint64_t size = 0;
    const char* data = nullptr;
};

using ProfileParse = std::uintptr_t (*)(const void* json, void* table, int levels);
ProfileParse g_parse = nullptr;
const unsigned char* g_moderate_flag = nullptr;
const unsigned char* g_override_string = nullptr;
std::string& g_profile = *new std::string;
std::size_t g_profile_keys = 0;
const char* g_profile_source = "";

const char* keys_word() { return g_profile_keys == 1 ? "key" : "keys"; }

std::uintptr_t parse_profile(const unsigned char* json, void* table, int levels) {
    const bool from_flag = json == g_override_string;
    const bool moderate = *g_moderate_flag == 1;
    const char* base = from_flag ? "flag" : moderate ? "moderate" : "default";
    const std::string merged = merge_frm_profile(
        from_flag || moderate ? guest_string(reinterpret_cast<std::uintptr_t>(json)) : "{}", g_profile);
    const GuestString guest{(merged.size() + 1) | 1, merged.size(), merged.c_str()};
    const std::uintptr_t accepted = g_parse(&guest, table, levels);
    std::fprintf(stderr, "[nightcap] FRM profile: %zu %s from %s over the %s profile, %s by the client\n",
                 g_profile_keys, keys_word(), g_profile_source, base, (accepted & 0xff) != 0 ? "taken" : "refused");
    return accepted;
}

}

std::optional<std::string> frm_profile_from_settings(std::string_view client_settings_json) {
    const auto settings = nlohmann::json::parse(client_settings_json, nullptr, false);
    if (!settings.is_object()) return std::nullopt;
    const auto flag = settings.find(kProfileFlag);
    if (flag == settings.end()) return std::nullopt;
    if (!flag->is_string()) return std::string();
    const auto profile = nlohmann::ordered_json::parse(flag->get_ref<const std::string&>(), nullptr, false);
    if (!profile.is_object() || profile.empty()) return std::string();
    return profile.dump();
}

std::string frm_profile_for(std::string_view client_settings_json, bool cull_small_shadows) {
    const std::optional<std::string> flag = frm_profile_from_settings(client_settings_json);
    const bool from_flag = flag && !flag->empty();
    if (!cull_small_shadows) return from_flag ? *flag : std::string();
    return from_flag ? merge_frm_profile(kSmallShadowCull, *flag) : std::string(kSmallShadowCull);
}

std::string merge_frm_profile(std::string_view client, std::string_view ours) {
    const auto mine = nlohmann::ordered_json::parse(ours, nullptr, false);
    if (!mine.is_object()) return {};
    auto merged = nlohmann::ordered_json::parse(client, nullptr, false);
    if (!merged.is_object()) merged = nlohmann::ordered_json::object();
    for (const auto& [key, value] : mine.items()) merged[key] = value;
    return merged.dump();
}

std::optional<FrmProfileSite> locate_frm_profile(std::span<unsigned char> text, std::span<unsigned char> strings) {
    const std::optional<std::size_t> match = find_unique(text, kProfileSetup);
    if (!match) return std::nullopt;
    unsigned char* site = text.data() + *match;
    unsigned char* parse = inside(text, rel32_target(site + kParseCallAt, 1, 5), kParseReach);
    if (parse == nullptr || !matches(kParsePrologue, parse)) return std::nullopt;
    bool reports_objects = false;
    for_each_rip_lea(std::span<unsigned char>(parse, kParseReach), [&](std::size_t, const unsigned char* target) {
        reports_objects = names_string(strings, target, kExpectedObject);
        return !reports_objects;
    });
    if (!reports_objects) return std::nullopt;
    return FrmProfileSite{
        parse, site + kModerateBranchAt, rel32_target(site + kModerateFlagAt, 2, 7),
        rel32_target(site + kOverrideStringAt, 3, 7)};
}

void install_frm_profile(std::uintptr_t header_address, std::string_view client_settings_json,
                         bool cull_small_shadows) {
    const std::optional<std::string> flag = frm_profile_from_settings(client_settings_json);
    const bool from_flag = flag && !flag->empty();
    if (flag && !from_flag) {
        std::fprintf(stderr, "[nightcap] FRM profile: %.*s is not a JSON object of feature keys; it is ignored\n",
                     static_cast<int>(kProfileFlag.size()), kProfileFlag.data());
    }
    const std::string profile = frm_profile_for(client_settings_json, cull_small_shadows);
    if (profile.empty()) return;
    g_profile_source = !from_flag ? "Nightcap" : cull_small_shadows ? "Nightcap and FFlags" : "FFlags";
    PatchLog log("frm profile");
    const std::optional<FrmProfileSite> site =
        locate_frm_profile(text_section(header_address), text_section(header_address, "__cstring"));
    log.searched();
    if (!site) return log.skipped("; small shadows stay and the FRM profile from FFlags does nothing");
    g_profile = profile;
    g_profile_keys = nlohmann::ordered_json::parse(g_profile).size();
    g_moderate_flag = site->moderate_flag;
    g_override_string = site->override_string;
    g_parse = reinterpret_cast<ProfileParse>(replay_prologue(site->parse, kParseReplayed));
    if (g_parse == nullptr) return log.say(" failed: no memory for its trampoline");
    const std::string detail = ": " + std::to_string(g_profile_keys) + " " + keys_word() + " from " + g_profile_source;
    if (!log.jump(site->parse, reinterpret_cast<const void*>(&parse_profile), detail)) return;
    if (!write_code(site->moderate_branch, kAlwaysModerate)) {
        log.say(": its profile applies only when the client's flags apply one");
    }
}

}
