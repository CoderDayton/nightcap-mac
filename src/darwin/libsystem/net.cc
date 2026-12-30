// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Sockets. Darwin's sockaddr starts with a length byte and a one-byte family
// where Linux has a two-byte family; past that the common families agree.
// msghdr, cmsghdr, addrinfo and ifaddrs differ in field widths or order, and
// option numbers differ by level.

#include <arpa/inet.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netpacket/packet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>

#include "errno.h"
#include "generated/abi.h"
#include "nightcap/darwin/libsystem.h"
#include "generated/translate.h"
#include "local_proxy.h"
#include "registry.h"
#include "sockaddr.h"

namespace nightcap::darwin {
namespace {

static_assert(abi::DARWIN_IPPROTO_IP == IPPROTO_IP && abi::DARWIN_IPPROTO_TCP == IPPROTO_TCP &&
              abi::DARWIN_IPPROTO_UDP == IPPROTO_UDP && abi::DARWIN_IPPROTO_IPV6 == IPPROTO_IPV6);
static_assert(sizeof(abi::iovec) == sizeof(::iovec));
static_assert(sizeof(abi::sockaddr_un) <= sizeof(sockaddr_storage));

struct HostAddress {
    sockaddr_storage storage{};
    socklen_t length = 0;
    ::sockaddr* get() { return reinterpret_cast<::sockaddr*>(&storage); }
};

// The family moves from byte 1 to a two-byte field; the rest is copied as is.
bool to_host(const void* address, socklen_t length, HostAddress& out) {
    if (length < 2 || length > sizeof(sockaddr_storage)) return darwin_error(abi::DARWIN_EINVAL), false;
    const auto* bytes = static_cast<const std::uint8_t*>(address);
    const int family = generated::af_to_host(bytes[1], -1);
    if (family < 0) return darwin_error(abi::DARWIN_EAFNOSUPPORT), false;
    if ((family == AF_INET || family == AF_INET6) && network_denied()) return darwin_error(abi::DARWIN_EPERM), false;
    out.storage = {};
    std::memcpy(reinterpret_cast<std::uint8_t*>(&out.storage) + 2, bytes + 2, length - 2);
    out.storage.ss_family = static_cast<sa_family_t>(family);
    out.length = length;
    return true;
}

// Writes as much as fits in *out_length and sets it to the full length, as the kernel does.
void to_darwin(const ::sockaddr* host, socklen_t length, void* out, socklen_t* out_length) {
    if (out == nullptr || out_length == nullptr) return;
    std::uint8_t darwin[sizeof(sockaddr_storage)] = {};
    length = std::min<socklen_t>(length, sizeof darwin);
    // Linux allows 108-byte socket paths, Darwin 104.
    if (length >= 2 && host->sa_family == AF_UNIX) length = std::min<socklen_t>(length, sizeof(abi::sockaddr_un));
    std::memcpy(darwin, host, length);
    if (length >= 2) {
        darwin[0] = static_cast<std::uint8_t>(length);
        darwin[1] = static_cast<std::uint8_t>(generated::af_to_darwin(host->sa_family, host->sa_family));
    }
    std::memcpy(out, darwin, std::min(*out_length, length));
    *out_length = length;
}

int socket_cookie(int fd, std::uint64_t& cookie) {
    socklen_t length = sizeof cookie;
    return ::getsockopt(fd, SOL_SOCKET, SO_COOKIE, &cookie, &length);
}

// Darwin keeps SO_NOSIGPIPE on the socket, so every descriptor for it shares
// it. Linux has no such option. This holds the sockets' SO_COOKIEs, which the
// kernel never reuses, and their sends and writes add MSG_NOSIGNAL. While any
// socket has it, each send and write costs one extra getsockopt.
class SocketSet {
public:
    bool contains(int fd) const {
        if (size_.load(std::memory_order_acquire) == 0) return false;
        std::uint64_t cookie;
        if (socket_cookie(fd, cookie) != 0) return false;
        std::shared_lock lock(mutex_);
        return cookies_.contains(cookie);
    }

    // These fail with Darwin's errno set when fd is not a socket.
    int get(int fd, bool& on) const {
        std::uint64_t cookie;
        if (host_call([&] { return socket_cookie(fd, cookie); }) != 0) return -1;
        std::shared_lock lock(mutex_);
        on = cookies_.contains(cookie);
        return 0;
    }

    int set(int fd, bool on) {
        std::uint64_t cookie;
        if (host_call([&] { return socket_cookie(fd, cookie); }) != 0) return -1;
        std::unique_lock lock(mutex_);
        if (!on) {
            cookies_.erase(cookie);
        } else if (cookies_.insert(cookie).second && cookies_.size() >= prune_at_) {
            prune();
        }
        size_.store(cookies_.size(), std::memory_order_release);
        return 0;
    }

private:
    // Drops the cookies of closed sockets: those no open descriptor refers to.
    void prune() {
        std::unordered_set<std::uint64_t> open;
        if (DIR* fds = ::opendir("/proc/self/fd")) {
            while (const dirent* entry = ::readdir(fds)) {
                std::uint64_t cookie;
                if (socket_cookie(std::atoi(entry->d_name), cookie) == 0) open.insert(cookie);
            }
            ::closedir(fds);
            std::erase_if(cookies_, [&](std::uint64_t cookie) { return !open.contains(cookie); });
        }
        prune_at_ = std::max<std::size_t>(64, cookies_.size() * 2);
    }

    mutable std::shared_mutex mutex_;
    std::unordered_set<std::uint64_t> cookies_;
    std::size_t prune_at_ = 64;
    std::atomic<std::size_t> size_{0};
};

SocketSet no_sigpipe;
SocketSet connected_datagrams;

int send_flags(int fd, int darwin) {
    return generated::msg_to_host(darwin) | (no_sigpipe.contains(fd) ? MSG_NOSIGNAL : 0);
}

ssize_t darwin_write(int fd, const void* buffer, std::size_t length) {
    if (no_sigpipe.contains(fd)) return host_call([&] { return ::send(fd, buffer, length, MSG_NOSIGNAL); });
    return host_call([&] { return ::write(fd, buffer, length); });
}

ssize_t darwin_writev(int fd, const ::iovec* iov, int count) {
    if (!no_sigpipe.contains(fd)) return host_call([&] { return ::writev(fd, iov, count); });
    if (count < 0) return darwin_error(abi::DARWIN_EINVAL);
    ::msghdr message{};
    message.msg_iov = const_cast<::iovec*>(iov);
    message.msg_iovlen = static_cast<std::size_t>(count);
    return host_call([&] { return ::sendmsg(fd, &message, MSG_NOSIGNAL); });
}

template <int (*Call)(int, const ::sockaddr*, socklen_t)>
int with_address(int fd, const void* address, socklen_t length) {
    HostAddress host;
    if (!to_host(address, length, host)) return -1;
    return host_call([&] { return Call(fd, host.get(), host.length); });
}

template <int (*Call)(int, ::sockaddr*, socklen_t*)>
int returning_address(int fd, void* address, socklen_t* length) {
    HostAddress host;
    host.length = sizeof host.storage;
    const bool wanted = address != nullptr && length != nullptr;
    const int result =
        host_call([&] { return Call(fd, wanted ? host.get() : nullptr, wanted ? &host.length : nullptr); });
    if (result >= 0 && wanted) to_darwin(host.get(), host.length, address, length);
    return result;
}

int host_accept(int fd, ::sockaddr* address, socklen_t* length) { return ::accept(fd, address, length); }

int darwin_accept(int fd, void* address, socklen_t* length) {
    const int client = returning_address<host_accept>(fd, address, length);
    // Darwin's accepted sockets inherit the listener's options.
    if (client >= 0 && no_sigpipe.contains(fd)) no_sigpipe.set(client, true);
    return client;
}

std::atomic<DatagramObserver> datagram_observer{nullptr};

void observe(bool outgoing, HostAddress& peer, ssize_t bytes) {
    if (bytes < 0 || peer.length == 0) return;
    if (DatagramObserver observer = datagram_observer.load(std::memory_order_acquire)) {
        observer(outgoing, peer.get(), peer.length, bytes);
    }
}

void observe_connected(bool outgoing, int fd, ssize_t bytes) {
    if (bytes < 0 || datagram_observer.load(std::memory_order_relaxed) == nullptr ||
        !connected_datagrams.contains(fd)) {
        return;
    }
    HostAddress peer;
    peer.length = sizeof peer.storage;
    if (::getpeername(fd, peer.get(), &peer.length) != 0) return;
    observe(outgoing, peer, bytes);
}

int host_connect(int fd, const ::sockaddr* address, socklen_t length) {
    if (address->sa_family == AF_INET && length >= sizeof(sockaddr_in)) {
        allow_local_proxy(*reinterpret_cast<const sockaddr_in*>(address));
    }
    return ::connect(fd, address, length);
}

int darwin_connect(int fd, const void* address, socklen_t length) {
    const int result = with_address<host_connect>(fd, address, length);
    if (result == 0 && datagram_observer.load(std::memory_order_relaxed) != nullptr) {
        int type = 0;
        socklen_t size = sizeof type;
        if (::getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0 && type == SOCK_DGRAM) {
            (void)connected_datagrams.set(fd, true);
        }
    }
    return result;
}

ssize_t darwin_send(int fd, const void* buffer, std::size_t length, int flags) {
    const ssize_t result = host_call([&] { return ::send(fd, buffer, length, send_flags(fd, flags)); });
    observe_connected(true, fd, result);
    return result;
}

ssize_t darwin_recv(int fd, void* buffer, std::size_t length, int flags) {
    const ssize_t result = host_call([&] { return ::recv(fd, buffer, length, generated::msg_to_host(flags)); });
    observe_connected(false, fd, result);
    return result;
}

ssize_t darwin_sendto(int fd, const void* buffer, std::size_t length, int flags, const void* address,
                      socklen_t address_length) {
    HostAddress host;
    if (address != nullptr && !to_host(address, address_length, host)) return -1;
    const ssize_t result = host_call([&] {
        return ::sendto(fd, buffer, length, send_flags(fd, flags), address ? host.get() : nullptr, host.length);
    });
    observe(true, host, result);
    return result;
}

ssize_t darwin_recvfrom(int fd, void* buffer, std::size_t length, int flags, void* address, socklen_t* address_length) {
    HostAddress host;
    host.length = sizeof host.storage;
    const bool wanted = address != nullptr && address_length != nullptr;
    const bool observed = datagram_observer.load(std::memory_order_relaxed) != nullptr;
    const ssize_t result = host_call([&] {
        return ::recvfrom(fd, buffer, length, generated::msg_to_host(flags), wanted || observed ? host.get() : nullptr,
                          wanted || observed ? &host.length : nullptr);
    });
    if (result >= 0 && wanted) to_darwin(host.get(), host.length, address, address_length);
    if (observed) observe(false, host, result);
    return result;
}

// Darwin pads control messages to 4 bytes behind a 12-byte header; Linux to 8 behind 16.
constexpr std::size_t darwin_align(std::size_t n) { return (n + 3) & ~std::size_t{3}; }
constexpr std::size_t kDarwinHeader = darwin_align(sizeof(abi::cmsghdr));

bool cmsg_to_host(int level, int type, int& host_level, int& host_type) {
    host_level = level;
    switch (level) {
    case abi::DARWIN_SOL_SOCKET:
        host_level = SOL_SOCKET;
        host_type = generated::scm_to_host(type, -1);
        break;
    case IPPROTO_IP: host_type = generated::ip_to_host(type, -1); break;
    case IPPROTO_IPV6: host_type = generated::ipv6_to_host(type, -1); break;
    default: host_type = -1;
    }
    return host_type >= 0;
}

bool cmsg_to_darwin(int host_level, int host_type, int& level, int& type) {
    level = host_level;
    switch (host_level) {
    case SOL_SOCKET:
        level = abi::DARWIN_SOL_SOCKET;
        type = generated::scm_to_darwin(host_type, -1);
        break;
    // Linux delivers a received TOS as IP_TOS; Darwin as IP_RECVTOS.
    case IPPROTO_IP:
        type = host_type == IP_TOS ? abi::DARWIN_IP_RECVTOS : generated::ip_to_darwin(host_type, -1);
        break;
    case IPPROTO_IPV6: type = generated::ipv6_to_darwin(host_type, -1); break;
    default: type = -1;
    }
    return type >= 0;
}

// Received descriptors that can't be passed on are already installed; close them.
void close_rights(const ::cmsghdr* header, std::size_t length) {
    if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) return;
    for (std::size_t i = 0; i + sizeof(int) <= length; i += sizeof(int)) {
        int fd;
        std::memcpy(&fd, CMSG_DATA(header) + i, sizeof fd);
        ::close(fd);
    }
}

// Host control data for one call, on the stack unless it is large.
class ControlBuffer {
public:
    std::uint8_t* get(std::size_t size) {
        if (size <= sizeof local_) {
            std::memset(local_, 0, size);
            return local_;
        }
        heap_ = std::make_unique<std::uint64_t[]>((size + 7) / 8);
        return reinterpret_cast<std::uint8_t*>(heap_.get());
    }

private:
    alignas(::cmsghdr) std::uint8_t local_[256];
    std::unique_ptr<std::uint64_t[]> heap_;
};

// Calls visit(data, length, host_level, host_type) for each Darwin control
// message; false, with Darwin's errno set, if one is malformed or unknown.
template <typename Visit>
bool each_darwin_cmsg(const abi::msghdr& message, Visit visit) {
    const auto* base = static_cast<const std::uint8_t*>(message.msg_control);
    for (std::size_t offset = 0; offset + kDarwinHeader <= message.msg_controllen;) {
        abi::cmsghdr header;
        std::memcpy(&header, base + offset, sizeof header);
        int level, type;
        if (header.cmsg_len < kDarwinHeader || offset + header.cmsg_len > message.msg_controllen ||
            !cmsg_to_host(header.cmsg_level, header.cmsg_type, level, type))
            return darwin_error(abi::DARWIN_EINVAL), false;
        visit(base + offset + kDarwinHeader, header.cmsg_len - kDarwinHeader, level, type);
        offset += darwin_align(header.cmsg_len);
    }
    return true;
}

bool control_to_host(const abi::msghdr& message, ControlBuffer& buffer, ::msghdr& host) {
    if (message.msg_control == nullptr || message.msg_controllen == 0) return true;
    std::size_t size = 0;
    if (!each_darwin_cmsg(message,
                          [&](const std::uint8_t*, std::size_t length, int, int) { size += CMSG_SPACE(length); }))
        return false;
    std::uint8_t* out = buffer.get(size);
    host.msg_control = out;
    host.msg_controllen = size;
    each_darwin_cmsg(message, [&](const std::uint8_t* data, std::size_t length, int level, int type) {
        auto* header = reinterpret_cast<::cmsghdr*>(out);
        header->cmsg_len = CMSG_LEN(length);
        header->cmsg_level = level;
        header->cmsg_type = type;
        std::memcpy(CMSG_DATA(header), data, length);
        out += CMSG_SPACE(length);
    });
    return true;
}

// Returns the Darwin flags to add: MSG_CTRUNC when something didn't fit or has no Darwin form.
int control_to_darwin(::msghdr& host, abi::msghdr& message) {
    int flags = 0;
    auto* out = static_cast<std::uint8_t*>(message.msg_control);
    std::size_t used = 0;
    if (host.msg_controllen > 0) {
        for (::cmsghdr* header = CMSG_FIRSTHDR(&host); header != nullptr; header = CMSG_NXTHDR(&host, header)) {
            const std::size_t length = header->cmsg_len - CMSG_LEN(0);
            int level, type;
            if (!cmsg_to_darwin(header->cmsg_level, header->cmsg_type, level, type) ||
                used + kDarwinHeader + length > message.msg_controllen) {
                flags |= generated::msg_to_darwin(MSG_CTRUNC);
                close_rights(header, length);
                continue;
            }
            const abi::cmsghdr darwin{static_cast<std::uint32_t>(kDarwinHeader + length), level, type};
            std::memcpy(out + used, &darwin, sizeof darwin);
            std::memcpy(out + used + kDarwinHeader, CMSG_DATA(header), length);
            used = std::min<std::size_t>(used + darwin_align(darwin.cmsg_len), message.msg_controllen);
        }
    }
    message.msg_controllen = static_cast<std::uint32_t>(used);
    return flags;
}

bool iov_to_host(const abi::msghdr& message, ::msghdr& host) {
    if (message.msg_iovlen < 0) return darwin_error(abi::DARWIN_EINVAL), false;
    host.msg_iov = static_cast<::iovec*>(message.msg_iov);
    host.msg_iovlen = static_cast<std::size_t>(message.msg_iovlen);
    return true;
}

// Darwin's kernel copies the header in before it looks at the socket.
ssize_t darwin_sendmsg(int fd, const abi::msghdr* message, int flags) {
    if (message == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    ::msghdr host{};
    HostAddress name;
    if (message->msg_name != nullptr) {
        if (!to_host(message->msg_name, message->msg_namelen, name)) return -1;
        host.msg_name = name.get();
        host.msg_namelen = name.length;
    }
    ControlBuffer control;
    if (!iov_to_host(*message, host) || !control_to_host(*message, control, host)) return -1;
    const ssize_t result = host_call([&] { return ::sendmsg(fd, &host, send_flags(fd, flags)); });
    if (message->msg_name != nullptr) {
        observe(true, name, result);
    } else {
        observe_connected(true, fd, result);
    }
    return result;
}

ssize_t darwin_recvmsg(int fd, abi::msghdr* message, int flags) {
    if (message == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    ::msghdr host{};
    HostAddress name;
    if (message->msg_name != nullptr) {
        host.msg_name = name.get();
        host.msg_namelen = sizeof name.storage;
    }
    if (!iov_to_host(*message, host)) return -1;
    // Host headers are 4 bytes longer and padding up to 4 bytes more per message.
    ControlBuffer control;
    if (message->msg_control != nullptr && message->msg_controllen > 0) {
        host.msg_controllen = std::size_t{message->msg_controllen} * 2 + 64;
        host.msg_control = control.get(host.msg_controllen);
    }
    const ssize_t result = host_call([&] { return ::recvmsg(fd, &host, generated::msg_to_host(flags)); });
    if (result < 0) return result;
    if (message->msg_name != nullptr) {
        to_darwin(name.get(), host.msg_namelen, message->msg_name, &message->msg_namelen);
        name.length = host.msg_namelen;
        observe(false, name, result);
    } else {
        observe_connected(false, fd, result);
    }
    int out_flags = generated::msg_to_darwin(host.msg_flags);
    if (message->msg_control != nullptr) out_flags |= control_to_darwin(host, *message);
    message->msg_flags = out_flags;
    return result;
}

bool option_to_host(int level, int option, int& host_level, int& host_option) {
    host_level = level;
    switch (level) {
    case abi::DARWIN_SOL_SOCKET:
        host_level = SOL_SOCKET;
        host_option = generated::so_to_host(option, -1);
        break;
    case IPPROTO_TCP: host_option = generated::tcp_to_host(option, -1); break;
    case IPPROTO_IP: host_option = generated::ip_to_host(option, -1); break;
    case IPPROTO_IPV6: host_option = generated::ipv6_to_host(option, -1); break;
    default: host_option = -1;
    }
    return host_option >= 0;
}

// Darwin's SO_LINGER counts 1/100 s ticks; SO_LINGER_SEC and Linux count seconds.
bool is_linger_ticks(int level, int option) {
    return level == abi::DARWIN_SOL_SOCKET && option == abi::DARWIN_SO_LINGER;
}

bool is_timeout(int host_level, int host_option) {
    return host_level == SOL_SOCKET && (host_option == SO_RCVTIMEO || host_option == SO_SNDTIMEO);
}

int darwin_setsockopt(int fd, int level, int option, const void* value, socklen_t length) {
    if (level == abi::DARWIN_SOL_SOCKET && option == abi::DARWIN_SO_NOSIGPIPE) {
        if (value == nullptr || length < sizeof(int)) return darwin_error(abi::DARWIN_EINVAL);
        int on;
        std::memcpy(&on, value, sizeof on);
        return no_sigpipe.set(fd, on != 0);
    }
    int host_level, host_option;
    if (!option_to_host(level, option, host_level, host_option)) return darwin_error(abi::DARWIN_ENOPROTOOPT);
    if (is_linger_ticks(level, option)) {
        if (value == nullptr || length < sizeof(::linger)) return darwin_error(abi::DARWIN_EINVAL);
        ::linger host;
        std::memcpy(&host, value, sizeof host);
        if (host.l_linger > 0) host.l_linger = host.l_linger / 100 + (host.l_linger % 100 != 0);
        return host_call([&] { return ::setsockopt(fd, host_level, host_option, &host, sizeof host); });
    }
    if (is_timeout(host_level, host_option)) {
        // Darwin's tv_usec is 4 bytes; the 4 after it are padding.
        if (value == nullptr || length < sizeof(abi::timeval)) return darwin_error(abi::DARWIN_EINVAL);
        abi::timeval darwin;
        std::memcpy(&darwin, value, sizeof darwin);
        const ::timeval host{darwin.tv_sec, darwin.tv_usec};
        return host_call([&] { return ::setsockopt(fd, host_level, host_option, &host, sizeof host); });
    }
    return host_call([&] { return ::setsockopt(fd, host_level, host_option, value, length); });
}

int darwin_getsockopt(int fd, int level, int option, void* value, socklen_t* length) {
    if (value == nullptr || length == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    if (level == abi::DARWIN_SOL_SOCKET && option == abi::DARWIN_SO_NOSIGPIPE) {
        if (*length < sizeof(int)) return darwin_error(abi::DARWIN_EINVAL);
        bool set;
        if (no_sigpipe.get(fd, set) != 0) return -1;
        const int on = set;
        std::memcpy(value, &on, sizeof on);
        *length = sizeof on;
        return 0;
    }
    int host_level, host_option;
    if (!option_to_host(level, option, host_level, host_option)) return darwin_error(abi::DARWIN_ENOPROTOOPT);
    if (is_timeout(host_level, host_option)) {
        if (*length < sizeof(abi::timeval)) return darwin_error(abi::DARWIN_EINVAL);
        ::timeval host{};
        socklen_t host_length = sizeof host;
        if (host_call([&] { return ::getsockopt(fd, host_level, host_option, &host, &host_length); }) != 0) return -1;
        const abi::timeval darwin{host.tv_sec, static_cast<std::int32_t>(host.tv_usec)};
        std::memcpy(value, &darwin, sizeof darwin);
        *length = sizeof darwin;
        return 0;
    }
    if (host_call([&] { return ::getsockopt(fd, host_level, host_option, value, length); }) != 0) return -1;
    if (is_linger_ticks(level, option) && *length >= sizeof(::linger)) {
        ::linger host;
        std::memcpy(&host, value, sizeof host);
        host.l_linger = std::min(host.l_linger, std::numeric_limits<int>::max() / 100) * 100;
        std::memcpy(value, &host, sizeof host);
    }
    if (host_level == SOL_SOCKET && *length == sizeof(int) && (host_option == SO_ERROR || host_option == SO_TYPE)) {
        int number;
        std::memcpy(&number, value, sizeof number);
        number = host_option == SO_ERROR ? to_darwin_errno(number) : generated::sock_to_darwin(number, number);
        std::memcpy(value, &number, sizeof number);
    }
    return 0;
}

int lookup_error(int host) {
    if (host == EAI_SYSTEM) store_host_errno();
    return generated::eai_to_darwin(host, abi::DARWIN_EAI_FAIL);
}

void darwin_freeaddrinfo(abi::addrinfo* list) {
    while (list != nullptr) {
        auto* next = static_cast<abi::addrinfo*>(list->ai_next);
        std::free(list);
        list = next;
    }
}

// Each node is one allocation: the addrinfo, its address, then its canonical name.
int darwin_getaddrinfo(const char* node, const char* service, const abi::addrinfo* hints, abi::addrinfo** result) {
    ::addrinfo host_hints{};
    if (hints != nullptr) {
        host_hints.ai_flags = generated::ai_to_host(hints->ai_flags);
        host_hints.ai_family = generated::af_to_host(hints->ai_family, -1);
        if (host_hints.ai_family < 0) return abi::DARWIN_EAI_FAMILY;
        // Zero means any socket type.
        host_hints.ai_socktype = hints->ai_socktype == 0 ? 0 : generated::sock_to_host(hints->ai_socktype, -1);
        if (host_hints.ai_socktype < 0) return abi::DARWIN_EAI_SOCKTYPE;
        host_hints.ai_protocol = hints->ai_protocol;
    }
    const ::addrinfo* used = hints != nullptr ? &host_hints : nullptr;
    // No name lookups without network; literal addresses still parse.
    if (network_denied()) {
        if (hints == nullptr) host_hints.ai_flags = AI_V4MAPPED | AI_ADDRCONFIG;
        host_hints.ai_flags |= AI_NUMERICHOST;
        used = &host_hints;
    }
    ::addrinfo* list = nullptr;
    errno = 0;
    const int status = ::getaddrinfo(node, service, used, &list);
    if (status != 0) return lookup_error(status);
    abi::addrinfo* head = nullptr;
    void** tail = reinterpret_cast<void**>(&head);
    for (const ::addrinfo* entry = list; entry != nullptr; entry = entry->ai_next) {
        const int family = generated::af_to_darwin(entry->ai_family, -1);
        if (family < 0) continue;
        const std::size_t name = entry->ai_canonname != nullptr ? std::strlen(entry->ai_canonname) + 1 : 0;
        auto* darwin =
            static_cast<abi::addrinfo*>(std::calloc(1, sizeof(abi::addrinfo) + sizeof(sockaddr_storage) + name));
        if (darwin == nullptr) {
            darwin_freeaddrinfo(head);
            ::freeaddrinfo(list);
            return abi::DARWIN_EAI_MEMORY;
        }
        auto* address = reinterpret_cast<std::uint8_t*>(darwin + 1);
        socklen_t length = sizeof(sockaddr_storage);
        to_darwin(entry->ai_addr, entry->ai_addrlen, address, &length);
        darwin->ai_flags = generated::ai_to_darwin(entry->ai_flags);
        darwin->ai_family = family;
        darwin->ai_socktype = generated::sock_to_darwin(entry->ai_socktype, entry->ai_socktype);
        darwin->ai_protocol = entry->ai_protocol;
        darwin->ai_addrlen = length;
        darwin->ai_addr = address;
        if (name != 0) {
            darwin->ai_canonname = reinterpret_cast<char*>(address + sizeof(sockaddr_storage));
            std::memcpy(darwin->ai_canonname, entry->ai_canonname, name);
        }
        *tail = darwin;
        tail = &darwin->ai_next;
    }
    ::freeaddrinfo(list);
    if (head == nullptr) return abi::DARWIN_EAI_NONAME;
    *result = head;
    return 0;
}

// Darwin's hostent has the same layout. Only literal addresses resolve without network.
::hostent* darwin_gethostbyname(const char* name) {
    in_addr literal{};
    if (network_denied() && (name == nullptr || ::inet_pton(AF_INET, name, &literal) != 1)) return nullptr;
    return host_call([&] { return ::gethostbyname(name); }, [](const ::hostent* result) { return result == nullptr; });
}

int darwin_getnameinfo(const void* address, socklen_t length, char* host, socklen_t host_length, char* service,
                       socklen_t service_length, int flags) {
    HostAddress converted;
    if (!to_host(address, length, converted)) return abi::DARWIN_EAI_FAMILY;
    errno = 0;
    const int status = ::getnameinfo(converted.get(), converted.length, host, host_length, service, service_length,
                                     generated::ni_to_host(flags));
    return status == 0 ? 0 : lookup_error(status);
}

constexpr std::size_t kSlot = sizeof(sockaddr_storage);

void* interface_address(const ::sockaddr* host, std::uint8_t* slot) {
    if (host == nullptr || generated::af_to_darwin(host->sa_family, -1) < 0) return nullptr;
    socklen_t length = host->sa_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
    socklen_t out = kSlot;
    to_darwin(host, length, slot, &out);
    return slot;
}

// Linux reports an interface's link layer as AF_PACKET; Darwin as AF_LINK.
// The address is null for a link without one, such as a WireGuard tunnel.
void* link_address(const ::ifaddrs& host, std::uint8_t* slot) {
    sockaddr_ll packet{};
    if (host.ifa_addr != nullptr) {
        std::memcpy(&packet, host.ifa_addr, sizeof packet);
    } else {
        packet.sll_ifindex = static_cast<int>(::if_nametoindex(host.ifa_name));
        packet.sll_hatype = ARPHRD_NONE;
    }
    const std::size_t name = std::min<std::size_t>(std::strlen(host.ifa_name), 32);
    const std::size_t hardware = std::min<std::size_t>(packet.sll_halen, sizeof packet.sll_addr);
    auto& link = *reinterpret_cast<abi::sockaddr_dl*>(slot);
    link.sdl_len = static_cast<std::uint8_t>(
        std::max(sizeof(abi::sockaddr_dl), offsetof(abi::sockaddr_dl, sdl_data) + name + hardware));
    link.sdl_family = abi::DARWIN_AF_LINK;
    link.sdl_index = static_cast<std::uint16_t>(packet.sll_ifindex);
    link.sdl_type = packet.sll_hatype == ARPHRD_ETHER      ? abi::DARWIN_IFT_ETHER
                    : packet.sll_hatype == ARPHRD_LOOPBACK ? abi::DARWIN_IFT_LOOP
                                                           : abi::DARWIN_IFT_OTHER;
    link.sdl_nlen = static_cast<std::uint8_t>(name);
    link.sdl_alen = static_cast<std::uint8_t>(hardware);
    // The name and address may run past sdl_data's 12 bytes, as on Darwin; the slot has room.
    std::uint8_t* data = slot + offsetof(abi::sockaddr_dl, sdl_data);
    std::memcpy(data, host.ifa_name, name);
    std::memcpy(data + name, packet.sll_addr, hardware);
    return slot;
}

void darwin_freeifaddrs(abi::ifaddrs* list) {
    while (list != nullptr) {
        auto* next = static_cast<abi::ifaddrs*>(list->ifa_next);
        std::free(list);
        list = next;
    }
}

// Each node is one allocation: the ifaddrs, three address slots, then the name.
// ifa_data is null; Darwin's if_data statistics have no source here.
int darwin_getifaddrs(abi::ifaddrs** result) {
    ::ifaddrs* list = nullptr;
    if (host_call([&] { return ::getifaddrs(&list); }) != 0) return -1;
    abi::ifaddrs* head = nullptr;
    void** tail = reinterpret_cast<void**>(&head);
    for (const ::ifaddrs* entry = list; entry != nullptr; entry = entry->ifa_next) {
        const std::size_t name = std::strlen(entry->ifa_name) + 1;
        auto* darwin = static_cast<abi::ifaddrs*>(std::calloc(1, sizeof(abi::ifaddrs) + 3 * kSlot + name));
        if (darwin == nullptr) {
            darwin_freeifaddrs(head);
            ::freeifaddrs(list);
            return darwin_error(abi::DARWIN_ENOMEM);
        }
        auto* slots = reinterpret_cast<std::uint8_t*>(darwin + 1);
        darwin->ifa_name = reinterpret_cast<char*>(slots + 3 * kSlot);
        std::memcpy(darwin->ifa_name, entry->ifa_name, name);
        darwin->ifa_flags = static_cast<std::uint32_t>(generated::iff_to_darwin(static_cast<int>(entry->ifa_flags)));
        // The client reads ifa_addr unchecked, so it is never null.
        if (entry->ifa_addr == nullptr || entry->ifa_addr->sa_family == AF_PACKET) {
            darwin->ifa_addr = link_address(*entry, slots);
        } else {
            darwin->ifa_addr = interface_address(entry->ifa_addr, slots);
            darwin->ifa_netmask = interface_address(entry->ifa_netmask, slots + kSlot);
            darwin->ifa_dstaddr_ = interface_address(entry->ifa_ifu.ifu_dstaddr, slots + 2 * kSlot);
            if (darwin->ifa_addr == nullptr) {
                std::free(darwin);
                continue;
            }
        }
        *tail = darwin;
        tail = &darwin->ifa_next;
    }
    ::freeifaddrs(list);
    *result = head;
    return 0;
}

}  // namespace

void sockaddr_to_darwin(const ::sockaddr* host, socklen_t length, void* out, socklen_t* out_length) {
    to_darwin(host, length, out, out_length);
}

void set_datagram_observer(DatagramObserver observer) { datagram_observer.store(observer, std::memory_order_release); }

namespace {
std::atomic<bool> denied_network{false};
}

void set_network_denied(bool denied) { denied_network.store(denied, std::memory_order_relaxed); }

bool network_denied() { return denied_network.load(std::memory_order_relaxed); }

void register_net(loader::HostLibrary& library) {
    define(library, "_bind", &with_address<::bind>);
    define(library, "_connect", &darwin_connect);
    define(library, "_accept", &darwin_accept);
    define(library, "_getsockname", &returning_address<::getsockname>);
    define(library, "_getpeername", &returning_address<::getpeername>);
    define(library, "_send", &darwin_send);
    define(library, "_recv", &darwin_recv);
    define(library, "_write", &darwin_write);
    define(library, "_writev", &darwin_writev);
    define(library, "_sendto", &darwin_sendto);
    define(library, "_recvfrom", &darwin_recvfrom);
    define(library, "_sendmsg", &darwin_sendmsg);
    define(library, "_recvmsg", &darwin_recvmsg);
    define(library, "_setsockopt", &darwin_setsockopt);
    define(library, "_getsockopt", &darwin_getsockopt);
    define(library, "_getaddrinfo", &darwin_getaddrinfo);
    define(library, "_gethostbyname", &darwin_gethostbyname);
    define(library, "_freeaddrinfo", &darwin_freeaddrinfo);
    define(library, "_getnameinfo", &darwin_getnameinfo);
    define(library, "_getifaddrs", &darwin_getifaddrs);
    define(library, "_freeifaddrs", &darwin_freeifaddrs);
}

}  // namespace nightcap::darwin
