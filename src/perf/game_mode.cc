// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/game_mode.h"

#include <dirent.h>
#include <dlfcn.h>
#include <sched.h>
#include <sys/types.h>

#include <cerrno>
#include <charconv>
#include <cstring>
#include <utility>

namespace nightcap::perf {
namespace {

using IntCall = int (*)();
using TextCall = const char* (*)();

constexpr std::string_view kPinnedDetail = "GameMode changed which CPUs the process may use";

std::string loader_error(std::string_view fallback) {
    const char* message = ::dlerror();
    return message != nullptr ? std::string(message) : std::string(fallback);
}

void* find_symbol(void* library, const char* name, std::string& error) {
    ::dlerror();
    void* symbol = ::dlsym(library, name);
    if (symbol == nullptr && error.empty()) error = loader_error(std::string("missing ") + name);
    return symbol;
}

bool apply_to_thread(pid_t tid, const cpu_set_t& set) { return ::sched_setaffinity(tid, sizeof(set), &set) == 0; }

}

std::string_view game_mode_state_name(GameModeState state) {
    switch (state) {
    case GameModeState::kDisabled: return "disabled";
    case GameModeState::kUnavailable: return "unavailable";
    case GameModeState::kRequestFailed: return "request-failed";
    case GameModeState::kDeclinedCorePinning: return "declined-core-pinning";
    case GameModeState::kAlreadyActive: return "already-active";
    case GameModeState::kActive: return "active";
    case GameModeState::kStopped: return "stopped";
    case GameModeState::kStopFailed: return "stop-failed";
    }
    return "unknown";
}

CpuAffinity host_cpu_affinity() {
    CpuAffinity affinity;
    affinity.read = [](cpu_set_t& set) {
        CPU_ZERO(&set);
        return ::sched_getaffinity(0, sizeof(set), &set) == 0;
    };
    affinity.apply_to_all_threads = [](const cpu_set_t& set) {
        DIR* tasks = ::opendir("/proc/self/task");
        if (tasks == nullptr) return apply_to_thread(0, set);
        bool applied = true;
        for (;;) {
            errno = 0;
            const dirent* entry = ::readdir(tasks);
            if (entry == nullptr) {
                if (errno != 0) applied = false;
                break;
            }
            const std::string_view name(entry->d_name);
            pid_t tid = 0;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), tid);
            if (parsed.ec != std::errc() || parsed.ptr != name.data() + name.size() || tid <= 0) continue;
            if (!apply_to_thread(tid, set) && errno != ESRCH) applied = false;
        }
        ::closedir(tasks);
        return applied;
    };
    return affinity;
}

bool affinity_changed(const cpu_set_t& before, const cpu_set_t& after) { return !CPU_EQUAL(&before, &after); }

GameModeSession GameModeSession::start(GameModePolicy policy) {
    if (policy == GameModePolicy::kOff) return begin(policy, {}, {}, nullptr);
    ::dlerror();
    void* library = ::dlopen("libgamemode.so.0", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) library = ::dlopen("libgamemode.so", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        GameModeSession session;
        session.state_ = GameModeState::kUnavailable;
        session.detail_ = loader_error("libgamemode is not installed");
        return session;
    }
    std::string error;
    void* request_start = find_symbol(library, "real_gamemode_request_start", error);
    void* request_end = find_symbol(library, "real_gamemode_request_end", error);
    void* error_string = find_symbol(library, "real_gamemode_error_string", error);
    if (!error.empty()) {
        ::dlclose(library);
        GameModeSession session;
        session.state_ = GameModeState::kUnavailable;
        session.detail_ = std::move(error);
        return session;
    }
    ::dlerror();
    void* query_status = ::dlsym(library, "real_gamemode_query_status");
    GameModeClient client;
    client.request_start = [call = reinterpret_cast<IntCall>(request_start)] { return call(); };
    client.request_end = [call = reinterpret_cast<IntCall>(request_end)] { return call(); };
    if (query_status != nullptr) {
        client.query_status = [call = reinterpret_cast<IntCall>(query_status)] { return call(); };
    }
    client.last_error = [call = reinterpret_cast<TextCall>(error_string)] {
        const char* text = call();
        return text != nullptr ? std::string(text) : std::string();
    };
    return begin(policy, std::move(client), host_cpu_affinity(), library);
}

GameModeSession GameModeSession::start_with(GameModePolicy policy, GameModeClient client, CpuAffinity affinity) {
    return begin(policy, std::move(client), std::move(affinity), nullptr);
}

GameModeSession GameModeSession::begin(GameModePolicy policy, GameModeClient client, CpuAffinity affinity,
                                       void* library) {
    GameModeSession session;
    session.library_ = library;
    session.client_ = std::move(client);
    if (policy == GameModePolicy::kOff) {
        session.state_ = GameModeState::kDisabled;
        session.unload();
        return session;
    }
    if (!session.client_.request_start || !session.client_.request_end) {
        session.state_ = GameModeState::kUnavailable;
        session.detail_ = "libgamemode client entry points are unavailable";
        session.unload();
        return session;
    }
    if (session.client_.query_status && session.client_.query_status() == 2) {
        session.state_ = GameModeState::kAlreadyActive;
        session.unload();
        return session;
    }
    cpu_set_t before;
    CPU_ZERO(&before);
    const bool check_pinning = affinity.read && affinity.apply_to_all_threads && affinity.read(before);
    if (session.client_.request_start() != 0) {
        session.state_ = GameModeState::kRequestFailed;
        session.detail_ = session.error_or("GameMode request was rejected");
        session.unload();
        return session;
    }
    session.state_ = GameModeState::kActive;
    session.owns_request_ = true;
    if (check_pinning) {
        cpu_set_t after;
        CPU_ZERO(&after);
        if (affinity.read(after) && affinity_changed(before, after)) {
            session.state_ = GameModeState::kDeclinedCorePinning;
            session.detail_ = kPinnedDetail;
            if (session.client_.request_end() == 0) session.owns_request_ = false;
            if (!affinity.apply_to_all_threads(before)) {
                session.detail_ += "; the earlier CPU set could not be restored on every thread";
            }
        }
    }
    if (!session.owns_request_) session.unload();
    return session;
}

GameModeSession::GameModeSession(GameModeSession&& other) noexcept
    : state_(std::exchange(other.state_, GameModeState::kStopped)),
      detail_(std::exchange(other.detail_, std::string())),
      client_(std::exchange(other.client_, GameModeClient())),
      library_(std::exchange(other.library_, nullptr)),
      owns_request_(std::exchange(other.owns_request_, false)) {}

GameModeSession::~GameModeSession() { static_cast<void>(stop()); }

Result<void> GameModeSession::stop() {
    if (!owns_request_) {
        unload();
        return {};
    }
    const int result = client_.request_end();
    owns_request_ = false;
    if (result == 0) {
        state_ = GameModeState::kStopped;
        detail_.clear();
        unload();
        return {};
    }
    state_ = GameModeState::kStopFailed;
    detail_ = error_or("GameMode release request failed");
    unload();
    return fail(detail_);
}

void GameModeSession::unload() {
    client_ = GameModeClient();
    if (library_ != nullptr) {
        ::dlclose(library_);
        library_ = nullptr;
    }
}

std::string GameModeSession::error_or(std::string_view fallback) const {
    if (client_.last_error) {
        std::string text = client_.last_error();
        if (!text.empty()) return text;
    }
    return std::string(fallback);
}

}
