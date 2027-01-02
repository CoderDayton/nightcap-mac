// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/channel.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstring>
#include <limits>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Fd = UniqueFd;

constexpr std::size_t kMinimumPendingLinks = 1;
constexpr std::size_t kMaximumPendingLinks = 64;
constexpr std::size_t kLongestVerb = 9;
constexpr std::size_t kRequestBufferBytes = kChannelRequestPrefix.size() + kLongestVerb + kMaximumLaunchLinkBytes;
constexpr std::size_t kReplyHeaderBytes = kChannelReplyMagic.size() + 1;
constexpr std::size_t kLongestActivationToken = 512;
constexpr auto kPeerTimeout = std::chrono::seconds(2);
constexpr auto kAcceptBackoff = 50;
constexpr auto kConnectRetry = std::chrono::milliseconds(20);

thread_local const Channel* t_serving = nullptr;

std::string error_text(int error) { return std::error_code(error, std::generic_category()).message(); }

std::unexpected<Error> fail_errno(const fs::path& path, const char* what, int error) {
    return fail(path.string() + ": " + what + ": " + error_text(error));
}

bool absent_error(int error) { return error == ENOENT || error == ECONNREFUSED || error == EAGAIN; }

Result<sockaddr_un> socket_address(const fs::path& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::string text = path.string();
    if (text.size() >= sizeof address.sun_path) return fail(text + ": too long for a socket path");
    std::memcpy(address.sun_path, text.c_str(), text.size() + 1);
    return address;
}

std::optional<uid_t> peer_uid(int descriptor) {
    ucred credentials{};
    socklen_t size = sizeof credentials;
    if (::getsockopt(descriptor, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0) return std::nullopt;
    return credentials.uid;
}

void send_packet(int descriptor, std::string_view packet) {
    while (::send(descriptor, packet.data(), packet.size(), MSG_NOSIGNAL) < 0 && errno == EINTR) {
    }
}

void reply(int descriptor, ChannelStatus status, std::string_view payload = {}) {
    std::string packet(kChannelReplyMagic);
    packet.push_back(static_cast<char>(status));
    packet.append(payload);
    send_packet(descriptor, packet);
}

std::string description_json() { return nlohmann::json{{"pid", static_cast<std::int64_t>(::getpid())}}.dump(); }

void unlink_if_same(const fs::path& path, dev_t device, ino_t inode) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) return;
    if (info.st_dev == device && info.st_ino == inode) ::unlink(path.c_str());
}

int remaining_milliseconds(Clock::time_point deadline) {
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (left <= 0) return 0;
    return static_cast<int>(std::min<long long>(left, INT_MAX));
}

Result<void> wait_ready(int descriptor, short events, Clock::time_point deadline, const fs::path& path) {
    for (;;) {
        const int left = remaining_milliseconds(deadline);
        if (left == 0) return fail(path.string() + ": the running Nightcap did not answer in time");
        pollfd entry{descriptor, events, 0};
        const int ready = ::poll(&entry, 1, left);
        if (ready < 0) {
            if (errno == EINTR) continue;
            return fail_errno(path, "poll failed", errno);
        }
        if (ready > 0) return {};
    }
}

Result<std::optional<Fd>> connect_channel(const fs::path& path, Clock::time_point deadline) {
    NIGHTCAP_TRY(address, socket_address(path));
    Fd descriptor(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (descriptor.get() < 0) return fail_errno(path, "cannot create a socket", errno);
    if (::connect(descriptor.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        const int error = errno;
        if (absent_error(error)) return std::optional<Fd>();
        if (error != EINPROGRESS && error != EINTR) return fail_errno(path, "cannot connect", error);
        NIGHTCAP_TRY_VOID(wait_ready(descriptor.get(), POLLOUT, deadline, path));
        int pending = 0;
        socklen_t size = sizeof pending;
        if (::getsockopt(descriptor.get(), SOL_SOCKET, SO_ERROR, &pending, &size) != 0) {
            return fail_errno(path, "cannot read the connection state", errno);
        }
        if (pending != 0) {
            if (absent_error(pending)) return std::optional<Fd>();
            return fail_errno(path, "cannot connect", pending);
        }
    }
    const std::optional<uid_t> owner = peer_uid(descriptor.get());
    if (!owner) return fail_errno(path, "cannot read the peer's credentials", errno);
    if (*owner != ::getuid()) return fail(path.string() + ": not our Nightcap: it belongs to another user");
    return std::optional<Fd>(std::move(descriptor));
}

struct Reply {
    ChannelStatus status;
    std::string payload;
};

Result<Reply> exchange(int descriptor, const fs::path& path, std::string_view verb, std::string_view payload,
                       Clock::time_point deadline) {
    std::string request(kChannelRequestPrefix);
    request.append(verb);
    request.push_back('\n');
    request.append(payload);
    for (;;) {
        NIGHTCAP_TRY_VOID(wait_ready(descriptor, POLLOUT, deadline, path));
        if (::send(descriptor, request.data(), request.size(), MSG_NOSIGNAL) >= 0) break;
        if (errno == EINTR || errno == EAGAIN) continue;
        return fail_errno(path, "cannot send the request", errno);
    }
    std::string buffer(kMaximumChannelReplyBytes + 1, '\0');
    ssize_t received;
    for (;;) {
        NIGHTCAP_TRY_VOID(wait_ready(descriptor, POLLIN, deadline, path));
        received = ::recv(descriptor, buffer.data(), buffer.size(), MSG_TRUNC);
        if (received >= 0) break;
        if (errno == EINTR || errno == EAGAIN) continue;
        return fail_errno(path, "cannot read the reply", errno);
    }
    if (received == 0) return fail(path.string() + ": the running Nightcap closed the connection without answering");
    const auto size = static_cast<std::size_t>(received);
    if (size > kMaximumChannelReplyBytes) return fail(path.string() + ": the reply is too large");
    const std::string_view packet(buffer.data(), size);
    if (size < kReplyHeaderBytes || !packet.starts_with(kChannelReplyMagic)) {
        return fail(path.string() + ": the reply is not from a Nightcap instance channel");
    }
    return Reply{
        static_cast<ChannelStatus>(static_cast<unsigned char>(packet[kChannelReplyMagic.size()])),
        std::string(packet.substr(kReplyHeaderBytes))};
}

std::unexpected<Error> status_error(const Reply& answer, std::string_view what) {
    const ChannelStatus status = answer.status;
    switch (status) {
    case ChannelStatus::kFailed:
        return fail("the running Nightcap could not do the " + std::string(what) +
                    (answer.payload.empty() ? std::string() : ": " + answer.payload));
    case ChannelStatus::kInvalid: return fail("the running Nightcap refused the " + std::string(what) + " as invalid");
    case ChannelStatus::kQueueFull:
        return fail("the running Nightcap has too many links waiting to open; try again in a moment");
    case ChannelStatus::kDenied: return fail("the running Nightcap denied the " + std::string(what));
    case ChannelStatus::kStopping: return fail("the running Nightcap is closing");
    case ChannelStatus::kAccepted: break;
    }
    return fail("the running Nightcap sent an unknown reply status " + std::to_string(static_cast<unsigned>(status)));
}

std::unexpected<Error> not_running(const fs::path& path) {
    return fail("not running: no Nightcap is listening at " + path.string());
}

Result<Reply> ask_once(const InstanceDir& dir, std::string_view verb, std::chrono::milliseconds timeout,
                       std::string_view payload = {}) {
    const fs::path path = dir.channel_path();
    const auto deadline = Clock::now() + timeout;
    NIGHTCAP_TRY(connection, connect_channel(path, deadline));
    if (!connection) return not_running(path);
    return exchange(connection->get(), path, verb, payload, deadline);
}

Result<void> send_open(const InstanceDir& dir, std::string_view what, std::string_view payload,
                       std::chrono::milliseconds timeout) {
    const fs::path path = dir.channel_path();
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        NIGHTCAP_TRY(connection, connect_channel(path, deadline));
        if (connection) {
            NIGHTCAP_TRY(answer, exchange(connection->get(), path, "open", payload, deadline));
            if (answer.status != ChannelStatus::kAccepted) return status_error(answer, what);
            return {};
        }
        const auto now = Clock::now();
        if (now >= deadline) return not_running(path);
        std::this_thread::sleep_for(std::min<Clock::duration>(kConnectRetry, deadline - now));
    }
}

Result<RunningDescription> parse_description(std::string_view text) {
    const nlohmann::json document = nlohmann::json::parse(text, nullptr, false);
    if (document.is_discarded() || !document.is_object())
        return fail("the running Nightcap sent a malformed description");
    const auto field = [&document](const char* name) -> const nlohmann::json* {
        const auto found = document.find(name);
        return found == document.end() ? nullptr : &*found;
    };
    const nlohmann::json* pid = field("pid");
    if (pid == nullptr) return fail("the running Nightcap's description is missing a field");
    if (!pid->is_number_integer()) return fail("the running Nightcap's description has a field of the wrong type");
    const std::int64_t pid_value = pid->get<std::int64_t>();
    if (pid_value <= 0 || pid_value > std::numeric_limits<pid_t>::max()) {
        return fail("the running Nightcap's description has an invalid pid");
    }
    return RunningDescription{static_cast<pid_t>(pid_value)};
}

}

Channel::Channel(ChannelOptions options, fs::path socket_path, Fd listener, Fd wake, dev_t device, ino_t inode)
    : options_(std::move(options)),
      socket_path_(std::move(socket_path)),
      device_(device),
      inode_(inode),
      listener_(std::move(listener)),
      wake_(std::move(wake)) {}

Result<std::shared_ptr<Channel>> Channel::start(const InstanceDir& dir, ChannelOptions options,
                                                std::optional<std::string> first_link) {
    if (options.maximum_pending_links < kMinimumPendingLinks || options.maximum_pending_links > kMaximumPendingLinks) {
        return fail("the instance channel holds 1 to 64 pending links");
    }
    if (first_link && !options.opens(*first_link)) {
        return fail("the first link is not one this Nightcap opens");
    }
    const fs::path path = options.sign_in_key.empty() ? dir.channel_path() : dir.sign_in_path(options.sign_in_key);
    NIGHTCAP_TRY(address, socket_address(path));

    struct stat existing{};
    if (::lstat(path.c_str(), &existing) == 0) {
        if (!S_ISSOCK(existing.st_mode) || existing.st_uid != ::getuid()) {
            return fail(path.string() + ": exists and is not this user's socket");
        }
        if (::unlink(path.c_str()) != 0 && errno != ENOENT)
            return fail_errno(path, "cannot remove the old socket", errno);
    } else if (errno != ENOENT) {
        return fail_errno(path, "cannot stat", errno);
    }

    Fd listener(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (listener.get() < 0) return fail_errno(path, "cannot create a socket", errno);
    if (::bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        return fail_errno(path, "cannot bind", errno);
    }
    struct stat bound{};
    const bool stat_ok = ::lstat(path.c_str(), &bound) == 0;
    const auto abandon = [&](std::unexpected<Error> error) -> Result<std::shared_ptr<Channel>> {
        if (stat_ok) unlink_if_same(path, bound.st_dev, bound.st_ino);
        return error;
    };
    if (!stat_ok) return fail_errno(path, "cannot stat the new socket", errno);
    if (::chmod(path.c_str(), 0600) != 0) return abandon(fail_errno(path, "cannot make the socket private", errno));
    if (::listen(listener.get(), static_cast<int>(options.maximum_pending_links)) != 0) {
        return abandon(fail_errno(path, "cannot listen", errno));
    }
    struct stat listening{};
    if (::lstat(path.c_str(), &listening) != 0) return abandon(fail_errno(path, "cannot stat the new socket", errno));
    if (!S_ISSOCK(listening.st_mode) || listening.st_uid != ::getuid() || (listening.st_mode & 077) != 0 ||
        listening.st_dev != bound.st_dev || listening.st_ino != bound.st_ino) {
        return abandon(fail(path.string() + ": the socket is not private to this user"));
    }
    Fd wake(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (wake.get() < 0) return abandon(fail_errno(path, "cannot create the stop event", errno));

    std::shared_ptr<Channel> channel(
        new Channel(std::move(options), path, std::move(listener), std::move(wake), bound.st_dev, bound.st_ino));
    if (first_link) channel->links_.push_back(std::move(*first_link));
    try {
        channel->worker_ = std::thread(&Channel::run, channel.get());
    } catch (const std::system_error& error) {
        return fail(path.string() + ": cannot start the channel thread: " + error.what());
    }
    return channel;
}

Channel::~Channel() { stop(); }

std::vector<std::string> Channel::take_links() {
    std::lock_guard<std::mutex> hold(mutex_);
    std::vector<std::string> links(std::make_move_iterator(links_.begin()), std::make_move_iterator(links_.end()));
    links_.clear();
    return links;
}

std::size_t Channel::pending_links() const {
    std::lock_guard<std::mutex> hold(mutex_);
    return links_.size();
}

void Channel::stop() {
    const auto wake_worker = [this] {
        const std::uint64_t one = 1;
        while (::write(wake_.get(), &one, sizeof one) < 0 && errno == EINTR) {
        }
    };
    if (t_serving == this) {
        {
            std::lock_guard<std::mutex> hold(mutex_);
            stopping_ = true;
        }
        wake_worker();
        return;
    }
    std::lock_guard<std::mutex> stopping(stop_mutex_);
    if (stopped_) return;
    {
        std::lock_guard<std::mutex> hold(mutex_);
        stopping_ = true;
    }
    if (worker_.joinable()) {
        wake_worker();
        worker_.join();
    }
    listener_ = Fd();
    wake_ = Fd();
    unlink_if_same(socket_path_, device_, inode_);
    {
        std::lock_guard<std::mutex> hold(mutex_);
        links_.clear();
    }
    stopped_ = true;
}

ChannelStatus Channel::queue_link(std::string_view link) {
    if (!options_.opens(link)) return ChannelStatus::kInvalid;
    std::lock_guard<std::mutex> hold(mutex_);
    if (stopping_) return ChannelStatus::kStopping;
    if (links_.size() >= options_.maximum_pending_links) return ChannelStatus::kQueueFull;
    links_.emplace_back(link);
    return ChannelStatus::kAccepted;
}

void Channel::run() {
    t_serving = this;
    std::vector<char> buffer(kRequestBufferBytes);
    for (;;) {
        pollfd entries[2] = {{listener_.get(), POLLIN, 0}, {wake_.get(), POLLIN, 0}};
        if (::poll(entries, 2, -1) < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (entries[1].revents != 0) return;
        if ((entries[0].revents & (POLLERR | POLLNVAL)) != 0) return;
        if ((entries[0].revents & POLLIN) == 0) continue;
        Fd peer(::accept4(listener_.get(), nullptr, nullptr, SOCK_CLOEXEC));
        if (peer.get() < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED) continue;
            pollfd wake_entry{wake_.get(), POLLIN, 0};
            if (::poll(&wake_entry, 1, kAcceptBackoff) > 0) return;
            continue;
        }
        serve(peer.get(), buffer);
    }
}

void Channel::serve(int peer, std::vector<char>& buffer) {
    timeval timeout{};
    timeout.tv_sec = std::chrono::duration_cast<std::chrono::seconds>(kPeerTimeout).count();
    ::setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    ::setsockopt(peer, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    const std::optional<uid_t> uid = peer_uid(peer);
    if (!uid || *uid != ::getuid()) {
        reply(peer, ChannelStatus::kDenied);
        return;
    }
    ssize_t received;
    do {
        received = ::recv(peer, buffer.data(), buffer.size(), MSG_TRUNC);
    } while (received < 0 && errno == EINTR);
    if (received <= 0) return;
    const auto size = static_cast<std::size_t>(received);
    if (size > buffer.size()) {
        reply(peer, ChannelStatus::kInvalid);
        return;
    }
    std::string_view request(buffer.data(), size);
    if (!request.starts_with(kChannelRequestPrefix)) {
        reply(peer, ChannelStatus::kInvalid);
        return;
    }
    request.remove_prefix(kChannelRequestPrefix.size());
    const std::size_t newline = request.find('\n');
    if (newline == std::string_view::npos) {
        reply(peer, ChannelStatus::kInvalid);
        return;
    }
    const std::string_view verb = request.substr(0, newline);
    const std::string_view payload = request.substr(newline + 1);
    if (verb == "open") {
        reply(peer, queue_link(payload));
        return;
    }
    if (verb == "describe" && payload.empty()) {
        reply(peer, ChannelStatus::kAccepted, description_json());
        return;
    }
    if (verb == "quit" && payload.empty()) {
        reply(peer, ChannelStatus::kAccepted);
        if (options_.on_quit) options_.on_quit();
        return;
    }
    if (verb == "raise" && payload.size() <= kLongestActivationToken && options_.on_raise) {
        reply(peer, options_.on_raise(std::string(payload)) ? ChannelStatus::kAccepted : ChannelStatus::kFailed);
        return;
    }
    if (verb == "location" && payload.empty() && options_.on_show_location) {
        reply(peer, ChannelStatus::kAccepted);
        options_.on_show_location();
        return;
    }
    if (verb == "restart" && payload.empty() && options_.on_restart) {
        const Result<void> restarting = options_.on_restart();
        if (restarting) {
            reply(peer, ChannelStatus::kAccepted);
        } else {
            const std::string& message = restarting.error().message;
            reply(peer, ChannelStatus::kFailed,
                  std::string_view(message).substr(0, kMaximumChannelReplyBytes - kReplyHeaderBytes));
        }
        return;
    }
    reply(peer, ChannelStatus::kInvalid);
}

void remove_old_sign_ins(const InstanceDir& dir) {
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(dir.sockets(), error)) {
        if (!entry.path().filename().string().starts_with("in-") || !entry.is_socket(error)) continue;
        ::unlink(entry.path().c_str());
    }
}

Result<void> send_link(const InstanceDir& dir, std::string_view link, std::chrono::milliseconds timeout) {
    if (!is_roblox_launch_link(link) && !is_studio_sign_in_link(link) && !studio_edit_place(link))
        return fail("not a Roblox link");
    if (const std::string key = is_studio_sign_in_link(link) ? studio_sign_in_key(link) : ""; !key.empty()) {
        const fs::path path = dir.sign_in_path(key);
        const auto deadline = Clock::now() + std::min<std::chrono::milliseconds>(timeout, kPeerTimeout);
        auto asker = connect_channel(path, deadline);
        if (asker && *asker) {
            const auto answer = exchange((*asker)->get(), path, "open", link, deadline);
            if (answer && answer->status == ChannelStatus::kAccepted) return {};
        }
    }
    return send_open(dir, "link", link, timeout);
}

Result<void> send_place(const InstanceDir& dir, std::string_view path, std::chrono::milliseconds timeout) {
    if (!is_roblox_place_path(path)) return fail("not a .rbxl or .rbxlx file");
    return send_open(dir, "place", path, timeout);
}

Result<RunningDescription> describe(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY(answer, ask_once(dir, "describe", timeout));
    if (answer.status != ChannelStatus::kAccepted) return status_error(answer, "description request");
    return parse_description(answer.payload);
}

Result<void> request_quit(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY(answer, ask_once(dir, "quit", timeout));
    if (answer.status != ChannelStatus::kAccepted) return status_error(answer, "quit request");
    return {};
}

Result<void> request_raise(const InstanceDir& dir, std::string_view activation_token,
                           std::chrono::milliseconds timeout) {
    // The desktop still raises or flags the window without it.
    if (activation_token.size() > kLongestActivationToken) activation_token = {};
    NIGHTCAP_TRY(answer, ask_once(dir, "raise", timeout, activation_token));
    if (answer.status != ChannelStatus::kAccepted) return status_error(answer, "raise request");
    return {};
}

Result<void> request_show_location(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY(answer, ask_once(dir, "location", timeout));
    if (answer.status != ChannelStatus::kAccepted) return status_error(answer, "location request");
    return {};
}

Result<void> request_restart(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY(answer, ask_once(dir, "restart", timeout));
    if (answer.status != ChannelStatus::kAccepted) return status_error(answer, "restart");
    return {};
}

}
