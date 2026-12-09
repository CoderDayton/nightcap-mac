// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// Stands for a byte that differs between client builds: a call target or a RIP-relative offset.
inline constexpr std::int16_t kAnyByte = -1;
inline constexpr std::int16_t X = kAnyByte;

// Runs every patch's search without patching and logs which found their code. A test launch of a
// Roblox build that isn't listed fails unless all of them do.
std::vector<std::string_view> missing_client_patterns(std::uintptr_t header_address);
void report_client_patterns(std::uintptr_t header_address);

// The wrapper every "Sky.Skybox.." name in `strings` is passed to, found from
// at least six of those loads in `text`. Null when they call more than one.
unsigned char* locate_sky_load(std::span<unsigned char> text, std::span<unsigned char> strings);

// Every sky, a game's included, draws rbxasset://textures/sky/sky512_<face>.tex,
// which the asset overlay holds. Before any client code runs.
void install_sky_hook(std::uintptr_t header_address);

unsigned char* locate_engine_feature(std::span<unsigned char> text, std::span<unsigned char> strings,
                                     std::string_view name);

unsigned char* locate_title_bar(std::span<unsigned char> text, std::span<unsigned char> strings);
void install_title_bar_patch(std::uintptr_t header_address);

// The renderer's scale lookup. Null unless it matches once.
unsigned char* locate_render_scale(std::span<unsigned char> text);
// Draws the 3D world at `percent` of the window's width and height; the GUI
// stays at full size. 100 leaves the client as it is. False when not installed.
bool install_render_scale(std::uintptr_t header_address, int percent);
// From any thread: the client draws the 3D world at full size from its next frame.
void restore_full_render_scale();

struct LegacyContentTable {
    unsigned char* insert = nullptr;
    std::vector<std::string_view> names;
};

std::optional<LegacyContentTable> locate_legacy_content_table(std::span<unsigned char> text,
                                                              std::span<unsigned char> strings);

void install_legacy_content_hook(std::uintptr_t header_address,
                                 const std::function<bool(std::string_view content_path)>& overlaid);

using QuicRttObserver = void (*)(std::uintptr_t connection, std::uint64_t smoothed_ns);
void set_quic_rtt_observer(QuicRttObserver observer);
unsigned char* locate_rtt_update(std::span<unsigned char> text);
void install_rtt_hook(std::uintptr_t header_address);

inline constexpr std::size_t kVrStateSize = 0x138;

// `update` fills the state in place; it keeps last frame's values.
struct VrDeviceCalls {
    bool (*active)() = nullptr;
    void (*eye_size)(std::uint32_t* width, std::uint32_t* height) = nullptr;
    void (*update)(void* state) = nullptr;
    void (*haptic)(int hand, float amplitude) = nullptr;
    void (*recenter)() = nullptr;
    // Each frame, before the client commits `command_buffer` (an id<MTLCommandBuffer>, or null).
    void (*end_frame)(void* command_buffer) = nullptr;
};

struct VrSites {
    unsigned char* get_device = nullptr;
    unsigned char* emulator_gate = nullptr;
};

std::optional<VrSites> locate_vr(std::span<unsigned char> text);
// Nothing is patched when an anchor is missing.
bool install_vr_patches(std::uintptr_t header_address, const VrDeviceCalls& calls);
// Byte offset of the emulator's eye-target slot (0xd0 or 0xe8 so far), or
// nothing unless exactly one slot matches.
std::optional<std::size_t> find_eye_target_slot(std::span<const std::uintptr_t> slots);
// The eyes' id<MTLTexture>, once the client's VR device is on.
bool vr_eye_textures(void* (&textures)[2]);
// VRService::IsVRAppBuild, a function that only returns false, found through
// the reflection call that registers it under `name` ("IsVRAppBuild" in
// __cstring). Null unless exactly one registration matches.
const unsigned char* locate_vr_app_build(std::span<unsigned char> text, const unsigned char* name);
// Makes it answer `in_headset()`, so the client's scripts run its VR app.
void install_vr_app_build(std::uintptr_t header_address, bool (*in_headset)());

// The client's Back (it fires GuiService.ShowLeaveConfirmation), unused on macOS, and what runs it as an engine
// task: Lua must only see the signal on the engine's thread.
struct BackButtonSites {
    const unsigned char* back = nullptr;
    const unsigned char* input_bridge = nullptr;
    const unsigned char* make_task = nullptr;
    const unsigned char* submit_task = nullptr;
    const unsigned char* free_task = nullptr;
    std::uint32_t data_model = 0;  // offset of the bridge's weak_ptr<DataModel>
};

std::optional<BackButtonSites> locate_back_button(std::span<unsigned char> text, std::span<unsigned char> strings);
bool install_back_button(std::uintptr_t header_address);
// Goes back as Android's Back does: closes the app's search or overlay, else the page. Any thread.
void press_back_button();

// Crashpad's start, which aborts the client when it can't reach a handler process.
unsigned char* locate_crash_init(std::span<unsigned char> text);
// Replaces it with a handle whose every method does nothing. `header_address` is RobloxPlayer's mapped header.
void install_inert_crash_reporter(std::uintptr_t header_address);

// The client applies a flag from ClientAppSettings.json only when Roblox's signed
// allowlist (the AllowedPublicFlags flag) names it. The function that reads that
// list looks each listed name up in a map and marks the entry it finds.
struct SettingsLookups {
    std::vector<unsigned char*> calls;
    const unsigned char* find = nullptr;
    std::uint8_t allowed_offset = 0;
};

// `flag_table` is the client's flag registry, entries of {name, length, value,
// kind}. Nothing unless one function reads the allowlist and every lookup in it
// calls the same function and marks the same field.
std::optional<SettingsLookups> locate_client_settings(std::span<unsigned char> text, std::span<unsigned char> strings,
                                                      std::span<unsigned char> flag_table);
// Those lookups also mark `names` (full flag names, kept for the process), so
// the client applies the ones Nightcap writes. False when they aren't found.
bool apply_client_settings(std::uintptr_t header_address, std::span<const std::string_view> names);

template <typename T>
T read_at(const void* at) {
    T value{};
    std::memcpy(&value, at, sizeof value);
    return value;
}

// Where `pattern` matches in `code`. Empty when it matches nowhere, and when
// it matches twice, since a patch must not land on a guess.
std::optional<std::size_t> find_unique(std::span<const unsigned char> code, std::span<const std::int16_t> pattern);
bool matches(std::span<const std::int16_t> pattern, const unsigned char* code);

const unsigned char* rel32_target(const unsigned char* instruction, std::size_t operand, std::size_t length);

unsigned char* inside(std::span<unsigned char> text, const unsigned char* address, std::size_t size);

bool names_string(std::span<const unsigned char> strings, const unsigned char* at, std::string_view text);

const unsigned char* unique_string(std::span<unsigned char> strings, std::string_view text);

// lea <register>, [rip + disp32]: these three bytes, then the offset.
inline constexpr std::size_t kLeaLength = 7;
inline constexpr unsigned char kLeaRax[] = {0x48, 0x8d, 0x05}, kLeaRcx[] = {0x48, 0x8d, 0x0d},
                               kLeaRdx[] = {0x48, 0x8d, 0x15}, kLeaRsi[] = {0x48, 0x8d, 0x35},
                               kLeaRdi[] = {0x48, 0x8d, 0x3d};

template <typename Visit>
void for_each_rip_lea(std::span<unsigned char> text, Visit&& visit) {
    for (std::size_t at = 1; at + kLeaLength <= text.size() + 1; ++at) {
        const auto* opcode =
            static_cast<const unsigned char*>(std::memchr(text.data() + at, 0x8d, text.size() + 2 - kLeaLength - at));
        if (opcode == nullptr) return;
        at = static_cast<std::size_t>(opcode - text.data());
        if ((opcode[-1] & 0xfb) != 0x48 || (opcode[1] & 0xc7) != 0x05) continue;
        if (!visit(at - 1, rel32_target(opcode - 1, 3, kLeaLength))) return;
    }
}

// What `match(at, target)` gives for the one lea it accepts: a pointer or an optional. Empty when it accepts
// none, and when it accepts two, since a patch must not land on a guess.
template <typename Match>
auto unique_lea(std::span<unsigned char> text, Match&& match) {
    decltype(match(std::size_t{}, nullptr)) found{};
    bool twice = false;
    for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
        auto hit = match(at, target);
        if (!hit) return true;
        twice = static_cast<bool>(found);
        found = hit;
        return !twice;
    });
    return twice ? decltype(found){} : found;
}

std::span<unsigned char> image_section(std::uintptr_t header_address, const char* segment, const char* name);
std::span<unsigned char> text_section(std::uintptr_t header_address, const char* name = "__text");
std::string_view guest_string(std::uintptr_t string);

std::array<unsigned char, 12> jump_to(const void* hook);
bool write_code(void* target, std::span<const unsigned char> bytes);

void* replay_prologue(const unsigned char* function, std::size_t length);
// Read-write memory within a rel32 jump of `address`, or null.
void* map_near(const void* address, std::size_t size);
// An absolute jump to `hook`, executable and within rel32 reach of `from`, or null.
const void* jump_near(const void* from, const void* hook);

inline constexpr unsigned char kCallRel32 = 0xe8, kJmpRel32 = 0xe9;
inline constexpr std::size_t kRel32Length = 5;
bool write_rel32(unsigned char* at, unsigned char opcode, const void* target);

class PatchLog {
public:
    explicit PatchLog(const char* name);

    double searched();
    double since_search() const;

    // Not found in the client's code. `consequence` says what the user loses.
    void skipped(std::string_view consequence = {});
    void failed(std::string_view why);
    bool jump(void* target, const void* hook, std::string_view detail = "");
    void say(const char* format, ...) __attribute__((format(printf, 2, 3)));

private:
    const char* name_;
    std::chrono::steady_clock::time_point started_;
    std::optional<double> search_ms_;
};

}
