// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/single_instance.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <QCryptographicHash>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#include "nightcap/instance/instance_dir.h"
#include "nightcap/runtime/helper_program.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kRaise = "raise";
// Later lines, so a window from before them reads only the first and still raises.
constexpr std::string_view kPage = "page ";
constexpr std::string_view kJoin = "join ";
constexpr std::size_t kMessageLimit = 255;
// The join line carries a Roblox link, base64 encoded.
constexpr std::size_t kJoinLimit = 96 * 1024;
constexpr int kConnectTries = 40;
constexpr useconds_t kConnectPause = 50'000;

bool Private(const fs::path& folder) {
    struct stat info{};
    if (::lstat(folder.c_str(), &info) != 0) return false;
    return S_ISDIR(info.st_mode) && info.st_uid == ::getuid() && (info.st_mode & 077) == 0;
}

bool SameUser(int fd) {
    ucred peer{};
    socklen_t size = sizeof(peer);
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 && peer.uid == ::getuid();
}

void LimitWait(int fd, int milliseconds) {
    const timeval wait{milliseconds / 1000, (milliseconds % 1000) * 1000};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
}

sockaddr_un Address(const fs::path& socket) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, socket.c_str(), sizeof(address.sun_path) - 1);
    return address;
}

bool Ask(const fs::path& socket, std::string_view token, std::string_view page, std::string_view join) {
    const sockaddr_un address = Address(socket);
    constexpr std::size_t kPageMax = 16;
    token = token.substr(0, token.find('\n'));
    page = page.substr(0, std::min(page.find('\n'), kPageMax));
    std::string message(kRaise);
    const std::size_t room = kMessageLimit - kRaise.size() - 3 - kPage.size() - kPageMax;
    if (!token.empty()) message.append(" ").append(token.substr(0, room));
    message.push_back('\n');
    message.append(kPage).append(page).push_back('\n');
    const QByteArray encoded =
        QByteArray(join.data(), static_cast<qsizetype>(join.size())).toBase64(QByteArray::OmitTrailingEquals);
    if (static_cast<std::size_t>(encoded.size()) <= kJoinLimit) message.append(kJoin).append(encoded.toStdString());
    message.push_back('\n');
    for (int attempt = 0; attempt < kConnectTries; ++attempt) {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
            LimitWait(fd, 2000);
            char answer = 0;
            const bool heard =
                SameUser(fd) &&
                ::send(fd, message.data(), message.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(message.size()) &&
                ::recv(fd, &answer, 1, 0) == 1;
            ::close(fd);
            return heard;
        }
        ::close(fd);
        ::usleep(kConnectPause);
    }
    return false;
}

}

fs::path SingleInstance::SocketFor(const runtime::Environment& environment, const fs::path& config_root) {
    const std::string runtime = environment.GetOr("XDG_RUNTIME_DIR", "");
    if (runtime.empty() || runtime.front() != '/' || !Private(runtime)) return {};
    const fs::path base =
        instance::shared_base(fs::path(runtime).lexically_normal(), environment.GetOr("FLATPAK_ID", ""));
    fs::path root = config_root.lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    const QByteArray key =
        QCryptographicHash::hash(QByteArray::fromStdString(root.string()), QCryptographicHash::Sha1).toHex().left(12);
    return base / "nightcap" / ("settings-" + key.toStdString() + ".sock");
}

SingleInstance::SingleInstance(fs::path socket, QObject* parent) : QObject(parent), socket_(std::move(socket)) {}

SingleInstance::~SingleInstance() { Release(); }

void SingleInstance::Release() {
    delete notifier_;
    notifier_ = nullptr;
    if (server_ >= 0) {
        ::close(server_);
        ::unlink(socket_.c_str());
    }
    if (lock_ >= 0) ::close(lock_);
    server_ = -1;
    lock_ = -1;
}

SingleInstance::Role SingleInstance::Claim(std::string_view activation_token, std::string_view page,
                                           std::string_view join) {
    if (server_ >= 0) return Role::kFirst;
    if (socket_.empty() || socket_.native().size() >= sizeof(sockaddr_un{}.sun_path)) return Role::kUnavailable;
    const fs::path folder = socket_.parent_path();
    if (::mkdir(folder.c_str(), 0700) != 0 && errno != EEXIST) return Role::kUnavailable;
    if (!Private(folder)) return Role::kUnavailable;
    const std::string lock = socket_.native() + ".lock";
    lock_ = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock_ < 0) return Role::kUnavailable;
    if (::flock(lock_, LOCK_EX | LOCK_NB) != 0) {
        ::close(lock_);
        lock_ = -1;
        if (!Ask(socket_, activation_token, page, join)) {
            std::fprintf(stderr, "[launcher] the open launcher window did not answer\n");
        }
        return Role::kSecond;
    }
    ::unlink(socket_.c_str());
    server_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    const sockaddr_un address = Address(socket_);
    if (server_ < 0 || ::bind(server_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        ::chmod(socket_.c_str(), 0600) != 0 || ::listen(server_, 4) != 0) {
        Release();
        return Role::kUnavailable;
    }
    return Role::kFirst;
}

void SingleInstance::Watch() {
    if (server_ < 0 || notifier_ != nullptr) return;
    notifier_ = new QSocketNotifier(server_, QSocketNotifier::Read, this);
    connect(notifier_, &QSocketNotifier::activated, this, &SingleInstance::OnPeer);
}

void SingleInstance::OnPeer() {
    const int peer = ::accept4(server_, nullptr, nullptr, SOCK_CLOEXEC);
    if (peer < 0) return;
    std::string message;
    if (SameUser(peer)) {
        LimitWait(peer, 250);
        constexpr std::size_t kLimit = kMessageLimit + kJoin.size() + kJoinLimit + 1;
        char buffer[4096];
        while (message.size() < kLimit && std::ranges::count(message, '\n') < 3) {
            const ssize_t got = ::recv(peer, buffer, std::min(sizeof(buffer), kLimit - message.size()), 0);
            if (got <= 0) break;
            message.append(buffer, static_cast<std::size_t>(got));
        }
    }
    const std::size_t end = message.find('\n');
    const bool raise = end != std::string::npos && message.starts_with(kRaise) &&
                       (end == kRaise.size() || message[kRaise.size()] == ' ');
    if (raise) (void)::send(peer, "k", 1, MSG_NOSIGNAL);
    ::close(peer);
    if (!raise) return;
    const std::string token = end > kRaise.size() ? message.substr(kRaise.size() + 1, end - kRaise.size() - 1) : "";
    std::string_view rest = std::string_view(message).substr(end + 1);
    const std::size_t page_end = rest.find('\n');
    std::string_view join_line = page_end == std::string_view::npos ? std::string_view() : rest.substr(page_end + 1);
    join_line = join_line.substr(0, join_line.find('\n'));
    rest = rest.substr(0, page_end);
    if (join_line.starts_with(kJoin) && join_line.size() > kJoin.size()) {
        const std::string_view text = join_line.substr(kJoin.size());
        const QByteArray decoded = QByteArray::fromBase64(QByteArray(text.data(), static_cast<qsizetype>(text.size())));
        const std::vector<std::string> arguments =
            runtime::DecodePendingJoin(std::string_view(decoded.constData(), static_cast<std::size_t>(decoded.size())));
        QStringList list;
        for (const std::string& argument : arguments) list.append(QString::fromStdString(argument));
        if (!list.isEmpty()) emit joinRequested(list);
    }
    QString page;
    if (rest.starts_with(kPage)) {
        const std::string_view named = rest.substr(kPage.size());
        if (named == "home" || named == "settings")
            page = QString::fromLatin1(named.data(), static_cast<qsizetype>(named.size()));
    }
    emit raiseRequested(QString::fromStdString(token), page);
}

}
