// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/usr_libs.h"

#include <zlib.h>

#include <cstdint>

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
    return library;
}

}  // namespace nightcap::darwin
