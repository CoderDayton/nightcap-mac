// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/base/fd.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/launch_link.h"

namespace nightcap::instance {

inline constexpr std::string_view kChannelRequestPrefix = "NIGHTCAP-INSTANCE/1\n";
inline constexpr std::string_view kChannelReplyMagic = "NCI1";
inline constexpr std::size_t kMaximumChannelReplyBytes = 4096;

enum class ChannelStatus : unsigned char {
    kAccepted = 0,
    kInvalid = 1,
    kQueueFull = 2,
    kDenied = 3,
    kStopping = 4,
    kFailed = 5,
};

struct ChannelOptions {
    std::size_t maximum_pending_links = 8;
    std::function<void()> on_quit;
    std::function<Result<void>()> on_restart;
    // Brings its window to the front; false when it has none to show, or is quitting.
    std::function<bool(const std::string& activation_token)> on_raise;
    // Shows where the game's server is.
    std::function<void()> on_show_location;
    // What it takes to open: the Player's links, or Studio's place files.
    bool (*opens)(std::string_view) = is_roblox_launch_link;
    // Set to listen for the answer to this one sign-in (see studio_sign_in_key) and nothing else.
    std::string sign_in_key;
};

class Channel {
public:
    static Result<std::shared_ptr<Channel>> start(const InstanceDir& dir, ChannelOptions options,
                                                  std::optional<std::string> first_link = {});
    ~Channel();
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    std::vector<std::string> take_links();
    std::size_t pending_links() const;
    void stop();

private:
    Channel(ChannelOptions options, std::filesystem::path socket_path, UniqueFd listener, UniqueFd wake, dev_t device,
            ino_t inode);

    void run();
    void serve(int peer, std::vector<char>& buffer);
    ChannelStatus queue_link(std::string_view link);

    const ChannelOptions options_;
    const std::filesystem::path socket_path_;
    const dev_t device_;
    const ino_t inode_;
    UniqueFd listener_;
    UniqueFd wake_;
    std::thread worker_;

    mutable std::mutex mutex_;
    std::deque<std::string> links_;
    bool stopping_ = false;

    std::mutex stop_mutex_;
    bool stopped_ = false;
};

// Removes what Studios that ended without closing left behind. Only while no Studio is open.
void remove_old_sign_ins(const InstanceDir& dir);

// A sign-in's answer goes to the Studio that asked for it; to the one that answers for the others when that has closed.
Result<void> send_link(const InstanceDir& dir, std::string_view link,
                       std::chrono::milliseconds timeout = std::chrono::seconds(30));

Result<void> send_place(const InstanceDir& dir, std::string_view path,
                        std::chrono::milliseconds timeout = std::chrono::seconds(30));

struct RunningDescription {
    pid_t pid = 0;
};

Result<RunningDescription> describe(const InstanceDir& dir,
                                    std::chrono::milliseconds timeout = std::chrono::seconds(2));
Result<void> request_quit(const InstanceDir& dir, std::chrono::milliseconds timeout = std::chrono::seconds(2));
Result<void> request_raise(const InstanceDir& dir, std::string_view activation_token = {},
                           std::chrono::milliseconds timeout = std::chrono::seconds(2));
Result<void> request_show_location(const InstanceDir& dir, std::chrono::milliseconds timeout = std::chrono::seconds(2));
Result<void> request_restart(const InstanceDir& dir, std::chrono::milliseconds timeout = std::chrono::seconds(2));

}
