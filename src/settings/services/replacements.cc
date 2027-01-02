// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/replacements.h"

#include <fcntl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <system_error>

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kArrow[] = {"ArrowFarCursor.png"};
constexpr std::string_view kPointer[] = {"ArrowCursor.png"};
constexpr std::string_view kText[] = {"IBeamCursor.png"};
constexpr std::string_view kShiftLock[] = {"MouseLockedCursor.png"};
// Older clients die with uuhhh.mp3, newer ones with ouch.ogg or oof.ogg.
constexpr std::string_view kDeath[] = {"uuhhh.mp3", "ouch.ogg", "oof.ogg"};
constexpr std::string_view kJump[] = {"action_jump.mp3"};
constexpr std::string_view kLanding[] = {"action_jump_land.mp3"};
constexpr std::string_view kFootsteps[] = {"action_footsteps_plastic.mp3"};
constexpr std::string_view kFalling[] = {"action_falling.ogg", "action_falling.mp3"};
constexpr std::string_view kSwimming[] = {"action_swim.mp3"};
constexpr std::string_view kGettingUp[] = {"action_get_up.mp3"};
constexpr std::string_view kSplash[] = {"impact_water.mp3"};

constexpr ReplacementSlot kSlots[] = {
    {"arrow", "Arrow", ReplacementKind::kCursor, kArrow},
    {"pointer", "Pointer", ReplacementKind::kCursor, kPointer},
    {"text", "Text", ReplacementKind::kCursor, kText},
    {"shift_lock", "Shift lock", ReplacementKind::kCursor, kShiftLock},
    {"death", "Death", ReplacementKind::kSound, kDeath},
    {"jump", "Jump", ReplacementKind::kSound, kJump},
    {"landing", "Landing", ReplacementKind::kSound, kLanding},
    {"footsteps", "Footsteps", ReplacementKind::kSound, kFootsteps},
    {"falling", "Falling", ReplacementKind::kSound, kFalling},
    {"swimming", "Swimming", ReplacementKind::kSound, kSwimming},
    {"getting_up", "Getting up", ReplacementKind::kSound, kGettingUp},
    {"splash", "Splash", ReplacementKind::kSound, kSplash},
};

// The client reads cursors from any of these, depending on build and input.
constexpr std::string_view kCursorFolders[] = {
    "content/textures",
    "content/textures/Cursors/KeyboardMouse",
    "ExtraContent/textures",
    "ExtraContent/textures/Cursors/KeyboardMouse",
    "PlatformContent/pc/textures",
    "PlatformContent/pc/textures/Cursors/KeyboardMouse",
};
constexpr std::string_view kSoundFolders[] = {"content/sounds"};

constexpr std::uintmax_t kMaxCursorBytes = 4u << 20;
constexpr std::uintmax_t kMaxSoundBytes = 8u << 20;
constexpr std::uint32_t kMaxCursorSide = 256;
constexpr std::string_view kIncoming = ".incoming";

std::span<const std::string_view> FoldersFor(ReplacementKind kind) {
    if (kind == ReplacementKind::kCursor) return kCursorFolders;
    return kSoundFolders;
}

std::string Head(const fs::path& file, std::size_t offset, std::size_t count) {
    std::ifstream in(file, std::ios::binary);
    std::string bytes(count, '\0');
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(bytes.data(), static_cast<std::streamsize>(count));
    bytes.resize(in ? count : static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    return bytes;
}

std::uint8_t Byte(std::string_view bytes, std::size_t at) { return static_cast<std::uint8_t>(bytes[at]); }

std::uint32_t BigEndian(std::string_view bytes, std::size_t at) {
    return std::uint32_t{Byte(bytes, at)} << 24 | std::uint32_t{Byte(bytes, at + 1)} << 16 |
           std::uint32_t{Byte(bytes, at + 2)} << 8 | Byte(bytes, at + 3);
}

Result<void> CheckCursor(const fs::path& file, const std::string& name) {
    const std::string head = Head(file, 0, 24);
    if (head.size() < 24 || !head.starts_with("\x89PNG\r\n\x1a\n") || head.substr(12, 4) != "IHDR") {
        return fail(name + " is not a PNG image.");
    }
    const std::uint32_t width = BigEndian(head, 16);
    const std::uint32_t height = BigEndian(head, 20);
    if (width == 0 || height == 0) return fail(name + " is not a PNG image.");
    if (width > kMaxCursorSide || height > kMaxCursorSide) {
        const std::string side = std::to_string(kMaxCursorSide);
        return fail(name + " is " + std::to_string(width) + "×" + std::to_string(height) +
                    ". A cursor can be at most " + side + "×" + side + ".");
    }
    // A cut-off download still has a good header; only a whole PNG ends with IEND.
    std::error_code error;
    const std::uintmax_t size = fs::file_size(file, error);
    static constexpr std::string_view kEnd{"\0\0\0\0IEND\xae\x42\x60\x82", 12};
    if (error || size < 24 + kEnd.size() || Head(file, size - kEnd.size(), kEnd.size()) != kEnd) {
        return fail(name + " is cut off or damaged.");
    }
    return {};
}

enum class Frame { kNone, kMpeg, kAdts };

// Both share the 11-bit sync; ADTS AAC is the one whose layer bits are 00.
Frame FirstFrame(std::string_view bytes) {
    if (bytes.size() < 2 || Byte(bytes, 0) != 0xff || (Byte(bytes, 1) & 0xe0) != 0xe0) return Frame::kNone;
    return (Byte(bytes, 1) & 0x06) == 0 ? Frame::kAdts : Frame::kMpeg;
}

// Synchsafe size: 7 bits a byte, plus a 10-byte footer when flag 0x10 is set.
std::size_t PastId3(std::string_view head) {
    std::size_t tag = 0;
    for (std::size_t i = 6; i < 10; ++i) tag = tag << 7 | (Byte(head, i) & 0x7f);
    return 10 + tag + ((Byte(head, 5) & 0x10) != 0 ? 10 : 0);
}

Result<void> CheckSound(const fs::path& file, const std::string& name) {
    const std::string unknown = name + " is not an OGG, MP3 or WAV sound.";
    const std::string aac = name + " is AAC, which Roblox can't play. Convert it to OGG or MP3.";
    const std::string head = Head(file, 0, 64);
    if (head.size() < 12) return fail(unknown);
    if (head.starts_with("OggS")) {
        if (head.size() >= 35 && head.substr(28, 7) == "\x01vorbis") return {};
        return fail(name + " is an Ogg file without Vorbis audio. Convert it to OGG Vorbis or MP3.");
    }
    if (head.starts_with("RIFF") && head.substr(8, 4) == "WAVE") return {};
    if (head.substr(4, 4) == "ftyp") return fail(aac);
    // Taggers can stack ID3v2 tags and leave junk before the first frame.
    std::size_t audio = 0;
    for (int tags = 0; tags < 4; ++tags) {
        const std::string tag = Head(file, audio, 10);
        if (tag.size() < 10 || !tag.starts_with("ID3")) break;
        audio += PastId3(tag);
    }
    Frame first = FirstFrame(head);
    if (audio > 0) {
        const std::string window = Head(file, audio, 4096);
        first = Frame::kNone;
        for (std::size_t i = 0; i + 1 < window.size() && first == Frame::kNone; ++i) {
            first = FirstFrame(std::string_view(window).substr(i, 2));
        }
    }
    switch (first) {
    case Frame::kMpeg: return {};
    case Frame::kAdts: return fail(aac);
    case Frame::kNone: break;
    }
    return fail(unknown);
}

Result<void> Check(const ReplacementSlot& slot, const fs::path& file) {
    const std::string name = file.filename().string();
    std::error_code error;
    if (!fs::is_regular_file(file, error)) return fail("Nightcap can't read " + name + ".");
    const std::uintmax_t size = fs::file_size(file, error);
    if (error) return fail("Nightcap can't read " + name + ": " + error.message() + ".");
    const bool cursor = slot.kind == ReplacementKind::kCursor;
    const std::uintmax_t limit = cursor ? kMaxCursorBytes : kMaxSoundBytes;
    if (size > limit) return fail(name + " is larger than " + std::to_string(limit >> 20) + " MiB.");
    return cursor ? CheckCursor(file, name) : CheckSound(file, name);
}

bool Picked(const fs::directory_entry& entry) {
    std::error_code error;
    return entry.is_regular_file(error) && !entry.path().filename().string().starts_with('.');
}

}

std::span<const ReplacementSlot> ReplacementSlots() { return kSlots; }

const ReplacementSlot* FindReplacementSlot(std::string_view id) {
    for (const ReplacementSlot& slot : kSlots) {
        if (slot.id == id) return &slot;
    }
    return nullptr;
}

std::optional<fs::path> CurrentReplacement(const fs::path& store, const ReplacementSlot& slot) {
    std::error_code error;
    for (fs::directory_iterator it(store / slot.id, error), end; !error && it != end; it.increment(error)) {
        if (Picked(*it)) return it->path();
    }
    return std::nullopt;
}

Result<fs::path> InstallReplacement(const fs::path& store, const ReplacementSlot& slot, const fs::path& file) {
    NIGHTCAP_TRY_VOID(Check(slot, file));
    const fs::path dir = store / slot.id;
    std::error_code error;
    fs::create_directories(dir, error);
    if (error) return fail("cannot create " + dir.string() + ": " + error.message());
    const fs::path incoming = dir / kIncoming;
    fs::copy_file(file, incoming, fs::copy_options::overwrite_existing, error);
    if (error) {
        const std::string message = error.message();
        fs::remove(incoming, error);
        return fail("cannot copy " + file.filename().string() + ": " + message);
    }
    // A leading dot would hide the pick from CurrentReplacement.
    std::string name = file.filename().string();
    name.erase(0, name.find_first_not_of('.'));
    if (name.empty()) name = "picked";
    const fs::path installed = dir / name;
    fs::rename(incoming, installed, error);
    if (error) {
        const std::string message = error.message();
        fs::remove(incoming, error);
        return fail("cannot keep " + installed.string() + ": " + message);
    }
    std::vector<fs::path> older;
    for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
        if (Picked(*it) && it->path() != installed) older.push_back(it->path());
    }
    if (error) return fail("cannot list " + dir.string() + ": " + error.message());
    // A leftover would leave two picks, and the scan could return either, so the new one goes instead.
    for (const fs::path& path : older) {
        if (fs::remove(path, error); error) {
            const std::string message = "cannot remove " + path.string() + ": " + error.message();
            fs::remove(installed, error);
            return fail(message);
        }
    }
    return installed;
}

Result<void> RemoveReplacement(const fs::path& store, const ReplacementSlot& slot) {
    const fs::path dir = store / slot.id;
    std::error_code error;
    fs::remove_all(dir, error);
    if (error) return fail("cannot remove " + dir.string() + ": " + error.message());
    return {};
}

std::vector<ReplacementOverlay> HoldReplacementOverlays(std::vector<ReplacementOverlay> plan) {
    std::map<fs::path, fs::path> held;
    for (ReplacementOverlay& overlay : plan) {
        auto [at, fresh] = held.try_emplace(overlay.host, overlay.host);
        if (fresh) {
            const int fd = ::open(overlay.host.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0) at->second = "/proc/self/fd/" + std::to_string(fd);
        }
        overlay.host = at->second;
    }
    return plan;
}

std::vector<ReplacementOverlay> PlanReplacementOverlays(const fs::path& store, const fs::path& resources) {
    std::vector<ReplacementOverlay> plan;
    for (const ReplacementSlot& slot : kSlots) {
        const std::optional<fs::path> host = CurrentReplacement(store, slot);
        if (!host) continue;
        for (std::string_view folder : FoldersFor(slot.kind)) {
            for (std::string_view name : slot.stock_names) plan.push_back({resources / folder / name, *host});
        }
    }
    return plan;
}

}
