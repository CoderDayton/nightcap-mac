// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/usr_libs.h"

#include <arpa/inet.h>
#include <iconv.h>
#include <zlib.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "errno.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// audit_token_t is passed by value; the sender's pid is its sixth word.
struct AuditToken {
    std::uint32_t val[8];
};

int audit_token_to_pid(AuditToken token) { return static_cast<int>(token.val[5]); }

int resolver_init() { return 0; }
void resolver_close() {}

// glibc's iconv takes the same arguments and GNU encoding names as macOS's libiconv; only errno differs.
iconv_t iconv_open_darwin(const char* to, const char* from) {
    return host_call([&] { return ::iconv_open(to, from); },
                     [](iconv_t c) { return c == reinterpret_cast<iconv_t>(-1); });
}
std::size_t iconv_darwin(iconv_t cd, char** in, std::size_t* in_left, char** out, std::size_t* out_left) {
    return host_call([&] { return ::iconv(cd, in, in_left, out, out_left); },
                     [](std::size_t n) { return n == static_cast<std::size_t>(-1); });
}
int iconv_close_darwin(iconv_t cd) {
    return host_call([&] { return ::iconv_close(cd); });
}

// Darwin's union res_sockaddr_union: a sockaddr_in or sockaddr_in6 (with sin_len) padded to 128 bytes.
constexpr std::size_t kServerSlot = 128;
constexpr std::uint8_t kDarwinInet = 2;
constexpr std::uint8_t kDarwinInet6 = 30;
constexpr std::size_t kNsCount = 0x10;  // struct __res_state: nscount, then nsaddr_list[3] (sockaddr_in).
constexpr std::size_t kNsAddrList = 0x14;
constexpr int kMaxNs = 3;

struct Server {
    bool v6;
    std::uint8_t address[16];
};

std::vector<Server> name_servers() {
    std::vector<Server> servers;
    std::ifstream conf("/etc/resolv.conf");
    std::string line;
    while (std::getline(conf, line)) {
        std::istringstream words(line);
        std::string key, value;
        if (!(words >> key >> value) || key != "nameserver") continue;
        value = value.substr(0, value.find('%'));
        Server server{};
        if (::inet_pton(AF_INET, value.c_str(), server.address) == 1) {
            servers.push_back(server);
        } else if (::inet_pton(AF_INET6, value.c_str(), server.address) == 1) {
            server.v6 = true;
            servers.push_back(server);
        }
    }
    return servers;
}

// Returns the sockaddr's size.
std::size_t write_server(std::uint8_t* out, const Server& server) {
    const std::uint16_t port = htons(53);
    const std::size_t size = server.v6 ? 28 : 16;
    std::memset(out, 0, size);
    out[0] = static_cast<std::uint8_t>(size);
    out[1] = server.v6 ? kDarwinInet6 : kDarwinInet;
    std::memcpy(out + 2, &port, 2);
    std::memcpy(out + (server.v6 ? 8 : 4), server.address, server.v6 ? 16 : 4);
    return size;
}

int resolver_ninit(std::uint8_t* state) {
    if (state == nullptr) return -1;
    std::int32_t count = 0;
    for (const Server& server : name_servers()) {
        if (server.v6 || count == kMaxNs) continue;
        write_server(state + kNsAddrList + 16 * count++, server);
    }
    std::memcpy(state + kNsCount, &count, sizeof count);
    return 0;
}
void resolver_ndestroy(void*) {}

int resolver_getservers(void*, std::uint8_t* out, int capacity) {
    if (out == nullptr || capacity <= 0) return 0;
    std::size_t count = 0;
    for (const Server& server : name_servers()) {
        if (count == static_cast<std::size_t>(capacity)) break;
        std::memset(out + kServerSlot * count, 0, kServerSlot);
        write_server(out + kServerSlot * count++, server);
    }
    return static_cast<int>(count);
}

}  // namespace

loader::HostLibrary make_libbsm() {
    loader::HostLibrary library{"/usr/lib/libbsm.0.dylib"};
    define(library, "_audit_token_to_pid", &audit_token_to_pid);
    return library;
}

// On x86_64 macOS zlib's z_stream, uLong and calling convention match Linux's, so the calls pass straight
// through. inflateInit_ and deflateInit_ compare only the major version and the stream size.
loader::HostLibrary make_libz() {
    loader::HostLibrary library{"/usr/lib/libz.1.dylib"};
    define(library, "_adler32", &::adler32);
    define(library, "_crc32", &::crc32);
    define(library, "_get_crc_table", &::get_crc_table);
    define(library, "_compress", &::compress);
    define(library, "_compress2", &::compress2);
    define(library, "_uncompress", &::uncompress);
    define(library, "_deflateInit_", &::deflateInit_);
    define(library, "_deflateInit2_", &::deflateInit2_);
    define(library, "_deflate", &::deflate);
    define(library, "_deflateReset", &::deflateReset);
    define(library, "_deflateEnd", &::deflateEnd);
    define(library, "_inflateInit_", &::inflateInit_);
    define(library, "_inflateInit2_", &::inflateInit2_);
    define(library, "_inflate", &::inflate);
    define(library, "_inflateSetDictionary", &::inflateSetDictionary);
    define(library, "_inflateReset", &::inflateReset);
    define(library, "_inflateReset2", &::inflateReset2);
    define(library, "_inflateEnd", &::inflateEnd);
    return library;
}

loader::HostLibrary make_libresolv() {
    loader::HostLibrary library{"/usr/lib/libresolv.9.dylib"};
    define(library, "_res_9_init", &resolver_init);
    define(library, "_res_9_close", &resolver_close);
    define(library, "_res_9_ninit", &resolver_ninit);
    define(library, "_res_9_ndestroy", &resolver_ndestroy);
    define(library, "_res_9_getservers", &resolver_getservers);
    return library;
}

loader::HostLibrary make_libiconv() {
    loader::HostLibrary library{"/usr/lib/libiconv.2.dylib"};
    define(library, "_iconv_open", &iconv_open_darwin);
    define(library, "_iconv", &iconv_darwin);
    define(library, "_iconv_close", &iconv_close_darwin);
    define(library, "_libiconv_open", &iconv_open_darwin);
    define(library, "_libiconv", &iconv_darwin);
    define(library, "_libiconv_close", &iconv_close_darwin);
    return library;
}

}  // namespace nightcap::darwin
