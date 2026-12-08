// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/memory_watch.h"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace nightcap::perf {
namespace {

constexpr std::uint64_t kMebibyte = 1024 * 1024;
constexpr std::size_t kStatusBufferSize = 16 * 1024;

bool is_blank(char c) { return c == ' ' || c == '\t'; }

std::string_view skip_blanks(std::string_view text) {
    std::size_t at = 0;
    while (at < text.size() && is_blank(text[at])) ++at;
    return text.substr(at);
}

std::optional<std::uint64_t> take_number(std::string_view& text) {
    std::uint64_t value = 0;
    std::size_t at = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
        const auto digit = static_cast<std::uint64_t>(text[at] - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return std::nullopt;
        value = value * 10 + digit;
        ++at;
    }
    if (at == 0) return std::nullopt;
    text.remove_prefix(at);
    return value;
}

std::optional<std::uint64_t> parse_kilobytes(std::string_view value) {
    value = skip_blanks(value);
    const auto kilobytes = take_number(value);
    if (!kilobytes) return std::nullopt;
    value = skip_blanks(value);
    if (!value.starts_with("kB")) return std::nullopt;
    value.remove_prefix(2);
    if (!skip_blanks(value).empty()) return std::nullopt;
    if (*kilobytes > std::numeric_limits<std::uint64_t>::max() / 1024) return std::nullopt;
    return *kilobytes * 1024;
}

std::optional<std::uint64_t> parse_count(std::string_view value) {
    value = skip_blanks(value);
    const auto count = take_number(value);
    if (!count || !skip_blanks(value).empty()) return std::nullopt;
    return count;
}

std::optional<std::string_view> field(std::string_view text, std::string_view name) {
    std::size_t at = 0;
    while (at <= text.size()) {
        const std::size_t end = text.find('\n', at);
        const std::string_view line =
            text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        if (line.starts_with(name)) return line.substr(name.size());
        if (end == std::string_view::npos) break;
        at = end + 1;
    }
    return std::nullopt;
}

char* put_decimal(char* out, std::uint64_t value) {
    std::array<char, 20> digits{};
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    while (count > 0) *out++ = digits[--count];
    return out;
}

char* put_text(char* out, std::string_view text) {
    for (const char c : text) *out++ = c;
    return out;
}

[[noreturn]] void report_and_exit(const MemoryUsage& usage, std::uint64_t limit_bytes) {
    std::array<char, 256> message{};
    char* out = message.data();
    out = put_text(out, "[memory] limit exceeded: RSS+swap=");
    out = put_decimal(out, usage.committed_bytes() / kMebibyte);
    out = put_text(out, " MiB, limit=");
    out = put_decimal(out, limit_bytes / kMebibyte);
    out = put_text(out, " MiB; terminating Nightcap with exit 137\n");
    const char* at = message.data();
    while (at < out) {
        const ssize_t count = ::write(STDERR_FILENO, at, static_cast<std::size_t>(out - at));
        if (count < 0) {
            if (errno == EINTR) continue;
            break;
        }
        at += count;
    }
    std::_Exit(137);
}

}

std::optional<MemoryUsage> parse_status_memory(std::string_view proc_status_text) {
    MemoryUsage usage;
    const auto resident = field(proc_status_text, "VmRSS:");
    if (!resident) return std::nullopt;
    const auto resident_bytes = parse_kilobytes(*resident);
    if (!resident_bytes) return std::nullopt;
    usage.resident_bytes = *resident_bytes;
    if (const auto swap = field(proc_status_text, "VmSwap:")) {
        const auto swap_bytes = parse_kilobytes(*swap);
        if (!swap_bytes) return std::nullopt;
        usage.swap_bytes = *swap_bytes;
    }
    if (usage.swap_bytes > std::numeric_limits<std::uint64_t>::max() - usage.resident_bytes) return std::nullopt;
    if (const auto threads = field(proc_status_text, "Threads:")) usage.threads = parse_count(*threads).value_or(0);
    return usage;
}

std::optional<MemoryUsage> read_own_memory() {
    int descriptor;
    do {
        descriptor = ::open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) return std::nullopt;
    std::array<char, kStatusBufferSize> buffer;
    std::size_t used = 0;
    bool failed = false;
    while (used < buffer.size()) {
        const ssize_t count = ::read(descriptor, buffer.data() + used, buffer.size() - used);
        if (count < 0) {
            if (errno == EINTR) continue;
            failed = true;
            break;
        }
        if (count == 0) break;
        used += static_cast<std::size_t>(count);
    }
    ::close(descriptor);
    if (failed) return std::nullopt;
    return parse_status_memory(std::string_view(buffer.data(), used));
}

int count_open_descriptors() {
    DIR* folder = ::opendir("/proc/self/fd");
    if (folder == nullptr) return -1;
    int count = 0;
    for (;;) {
        errno = 0;
        const dirent* entry = ::readdir(folder);
        if (entry == nullptr) {
            if (errno != 0) count = -1;
            break;
        }
        const std::string_view name(entry->d_name);
        if (name != "." && name != "..") ++count;
    }
    ::closedir(folder);
    return count < 0 ? -1 : count - 1;
}

struct MemoryWatch::Shared {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop_requested = false;
    std::atomic<bool> running{false};
};

MemoryWatch::~MemoryWatch() { stop(); }

bool MemoryWatch::running() const { return shared_ && shared_->running.load(std::memory_order_acquire); }

Result<void> MemoryWatch::start(std::uint64_t limit_bytes, MemoryWatchOptions options) {
    if (limit_bytes == 0) return fail("memory watch needs a non-zero limit");
    if (options.interval <= std::chrono::milliseconds::zero()) return fail("memory watch needs a positive interval");
    if (running()) return fail("memory watch is already running");
    if (thread_.joinable()) thread_.join();
    auto shared = std::make_shared<Shared>();
    shared->running.store(true, std::memory_order_release);
    try {
        thread_ = std::thread(&MemoryWatch::watch, shared, limit_bytes, std::move(options));
    } catch (const std::system_error& error) {
        return fail(std::string("cannot start the memory watch: ") + error.what());
    }
    shared_ = std::move(shared);
    return {};
}

void MemoryWatch::stop() {
    if (shared_) {
        {
            const std::lock_guard lock(shared_->mutex);
            shared_->stop_requested = true;
        }
        shared_->wake.notify_all();
    }
    if (!thread_.joinable()) return;
    if (thread_.get_id() == std::this_thread::get_id()) {
        thread_.detach();
        return;
    }
    thread_.join();
}

void MemoryWatch::watch(std::shared_ptr<Shared> shared, std::uint64_t limit_bytes, MemoryWatchOptions options) {
    for (;;) {
        const std::optional<MemoryUsage> usage = options.read ? options.read() : std::nullopt;
        if (usage && usage->committed_bytes() >= limit_bytes) {
            if (!options.on_exceeded) report_and_exit(*usage, limit_bytes);
            options.on_exceeded(*usage, limit_bytes);
            break;
        }
        std::unique_lock lock(shared->mutex);
        if (shared->wake.wait_for(lock, options.interval, [&shared] { return shared->stop_requested; })) break;
    }
    shared->running.store(false, std::memory_order_release);
}

}
