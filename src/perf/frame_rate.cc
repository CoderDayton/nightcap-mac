// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/frame_rate.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>

#include "nightcap/base/fd.h"

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSettingsFile = "GlobalBasicSettings_13.xml";
constexpr std::string_view kCapOpen = "<int name=\"FramerateCap\">";
constexpr std::string_view kCapClose = "</int>";
constexpr std::string_view kPropertiesOpen = "<Properties>";

std::string errno_text(int error) { return std::error_code(error, std::generic_category()).message(); }

int open_retrying(const char* path, int flags) {
    int descriptor;
    do {
        descriptor = ::open(path, flags);
    } while (descriptor < 0 && errno == EINTR);
    return descriptor;
}

struct ReadFile {
    std::string bytes;
    mode_t mode = 0;
    bool missing = false;
};

Result<ReadFile> read_settings(const fs::path& file) {
    ReadFile result;
    UniqueFd descriptor(open_retrying(file.c_str(), O_RDONLY | O_CLOEXEC));
    if (descriptor.get() < 0) {
        if (errno == ENOENT) {
            result.missing = true;
            return result;
        }
        return fail("cannot read " + file.string() + ": " + errno_text(errno));
    }
    struct stat info{};
    if (::fstat(descriptor.get(), &info) != 0) return fail("cannot read " + file.string() + ": " + errno_text(errno));
    if (!S_ISREG(info.st_mode)) return fail("cannot read " + file.string() + ": not a regular file");
    result.mode = info.st_mode & 07777;
    std::array<char, 8192> buffer{};
    for (;;) {
        const ssize_t count = ::read(descriptor.get(), buffer.data(), buffer.size());
        if (count < 0) {
            if (errno == EINTR) continue;
            return fail("cannot read " + file.string() + ": " + errno_text(errno));
        }
        if (count == 0) break;
        result.bytes.append(buffer.data(), static_cast<std::size_t>(count));
    }
    return result;
}

Result<void> write_settings(const fs::path& file, std::string_view bytes, mode_t mode, bool create) {
    std::string temp = (file.parent_path() / ("." + file.filename().string() + ".XXXXXX")).string();
    UniqueFd descriptor(::mkostemp(temp.data(), O_CLOEXEC));
    if (descriptor.get() < 0) return fail("cannot write " + file.string() + ": " + errno_text(errno));
    const auto give_up = [&](std::string_view verb, int error) {
        ::unlink(temp.c_str());
        return fail("cannot " + std::string(verb) + " " + file.string() + ": " + errno_text(error));
    };
    if (::fchmod(descriptor.get(), mode) != 0) return give_up("write", errno);
    std::size_t written = 0;
    while (written < bytes.size()) {
        const ssize_t count = ::write(descriptor.get(), bytes.data() + written, bytes.size() - written);
        if (count < 0) {
            if (errno == EINTR) continue;
            return give_up("write", errno);
        }
        written += static_cast<std::size_t>(count);
    }
    if (::fsync(descriptor.get()) != 0) return give_up("write", errno);
    if (::close(descriptor.release()) != 0) return give_up("write", errno);
    if (create) {
        if (::link(temp.c_str(), file.c_str()) != 0) return give_up("create", errno);
        ::unlink(temp.c_str());
    } else if (::rename(temp.c_str(), file.c_str()) != 0) {
        return give_up("replace", errno);
    }
    UniqueFd directory(open_retrying(file.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (directory.get() >= 0) ::fsync(directory.get());
    return {};
}

}

std::optional<int> saved_settings_cap(const FrameRate& rate, double display_hz) {
    if (rate.mode == FrameRate::Mode::kUnlimited) return kUnlimitedCap;
    if (rate.mode == FrameRate::Mode::kDisplay && display_hz >= 1) return static_cast<int>(std::lround(display_hz));
    if (rate.mode == FrameRate::Mode::kVrr && display_hz > kVrrHeadroom + 1)
        return static_cast<int>(std::lround(display_hz)) - kVrrHeadroom;
    if (rate.mode != FrameRate::Mode::kFixed || rate.fps <= 0) return std::nullopt;
    return rate.fps;
}

Result<void> write_saved_settings_cap(const fs::path& settings_directory, int fps) {
    const fs::path named = settings_directory / kSettingsFile;
    std::error_code resolve_error;
    const fs::path resolved = fs::canonical(named, resolve_error);
    fs::path file = resolve_error ? named : resolved;
    if (resolve_error && fs::is_symlink(named, resolve_error)) {
        const fs::path target = fs::read_symlink(named, resolve_error);
        if (!resolve_error) file = target.is_absolute() ? target : named.parent_path() / target;
    }
    NIGHTCAP_TRY(current, read_settings(file));
    const std::string value = std::to_string(fps);
    if (current.missing) {
        std::error_code error;
        fs::create_directories(file.parent_path(), error);
        if (error) return fail("cannot create " + file.parent_path().string() + ": " + error.message());
        const std::string initial =
            "<roblox version=\"4\">\n"
            "\t<Item class=\"UserGameSettings\" referent=\"RBX0\">\n"
            "\t\t<Properties>\n\t\t\t" +
            std::string(kCapOpen) + value + std::string(kCapClose) + "\n\t\t</Properties>\n\t</Item>\n</roblox>\n";
        return write_settings(file, initial, 0600, true);
    }
    const std::string& bytes = current.bytes;
    std::string updated;
    if (const std::size_t open = bytes.find(kCapOpen); open != std::string::npos) {
        const std::size_t start = open + kCapOpen.size();
        const std::size_t close = bytes.find(kCapClose, start);
        if (close == std::string::npos) return fail("FramerateCap in " + file.string() + " is not closed");
        if (std::string_view(bytes).substr(start, close - start) == value) return {};
        updated.reserve(bytes.size() + value.size());
        updated.append(bytes, 0, start).append(value).append(bytes, close);
    } else {
        const std::size_t properties = bytes.find(kPropertiesOpen);
        if (properties == std::string::npos) return fail(file.string() + " has no Properties section");
        std::size_t at = properties + kPropertiesOpen.size();
        std::string_view newline;
        if (bytes.compare(at, 2, "\r\n") == 0) {
            newline = "\r\n";
        } else if (bytes.compare(at, 1, "\n") == 0) {
            newline = "\n";
        }
        at += newline.size();
        std::size_t indent_end = at;
        if (!newline.empty()) {
            while (indent_end < bytes.size() && (bytes[indent_end] == ' ' || bytes[indent_end] == '\t')) ++indent_end;
        }
        const std::string element = std::string(kCapOpen) + value + std::string(kCapClose);
        updated.reserve(bytes.size() + element.size() + 32);
        updated.append(bytes, 0, at)
            .append(bytes, at, indent_end - at)
            .append(element)
            .append(newline)
            .append(bytes, at);
    }
    return write_settings(file, updated, current.mode, false);
}

}
