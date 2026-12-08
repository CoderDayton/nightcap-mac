// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "errno.h"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <utility>

#include "generated/abi.h"
#include "generated/translate.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

thread_local int darwin_errno = 0;

// Darwin errors with no host equivalent, so strerror needs its own text.
constexpr std::array<std::pair<int, const char*>, 19> kDarwinOnlyMessages = {{
    {67, "Too many processes"},
    {72, "RPC struct is bad"},
    {73, "RPC version wrong"},
    {74, "RPC prog. not avail"},
    {75, "Program version wrong"},
    {76, "Bad procedure for program"},
    {79, "Inappropriate file type or format"},
    {80, "Authentication error"},
    {81, "Need authenticator"},
    {82, "Device power is off"},
    {83, "Device error"},
    {85, "Bad executable (or shared library)"},
    {86, "Bad CPU type in executable"},
    {87, "Shared library version mismatch"},
    {88, "Malformed Mach-o file"},
    {93, "Attribute not found"},
    {102, "Operation not supported on socket"},
    {103, "Policy not found"},
    {106, "Interface output queue is full"},
}};

const char* known_message(int darwin) {
    for (const auto& [code, text] : kDarwinOnlyMessages) {
        if (code == darwin) return text;
    }
    if (const int host = to_host_errno(darwin); host != 0) return strerrordesc_np(host);
    return nullptr;
}

int* error_location() { return darwin_errno_location(); }

char* darwin_strerror(int darwin) {
    if (const char* text = known_message(darwin)) return const_cast<char*>(text);
    thread_local char unknown[32];
    std::snprintf(unknown, sizeof unknown, "Unknown error: %d", darwin);
    return unknown;
}

// Darwin's strerror_r is the XSI one: it returns an error, in Darwin numbering.
int darwin_strerror_r(int darwin, char* buffer, std::size_t size) {
    const char* text = known_message(darwin);
    char unknown[32];
    if (text == nullptr) {
        std::snprintf(unknown, sizeof unknown, "Unknown error: %d", darwin);
        text = unknown;
    }
    if (size == 0) return abi::DARWIN_ERANGE;
    const std::size_t length = std::strlen(text);
    const std::size_t copied = length < size ? length : size - 1;
    std::memcpy(buffer, text, copied);
    buffer[copied] = '\0';
    if (copied < length) return abi::DARWIN_ERANGE;
    return text == unknown ? abi::DARWIN_EINVAL : 0;
}

// Reports Darwin's errno, which the host perror can't see.
void darwin_perror(const char* prefix) {
    const char* text = darwin_strerror(darwin_errno);
    if (prefix != nullptr && *prefix != '\0') {
        std::fprintf(stderr, "%s: %s\n", prefix, text);
    } else {
        std::fprintf(stderr, "%s\n", text);
    }
}

}  // namespace

int* darwin_errno_location() { return &darwin_errno; }

// Linux has one number for ENOTSUP and EOPNOTSUPP; it maps to ENOTSUP (45),
// which comes first in Darwin's header.
int to_darwin_errno(int host) { return host == 0 ? 0 : generated::errno_to_darwin(host, 5); }
int to_host_errno(int darwin) { return darwin == 0 ? 0 : generated::errno_to_host(darwin, 0); }

void register_errno(loader::HostLibrary& library) {
    define(library, "___error", &error_location);
    define(library, "_strerror", &darwin_strerror);
    define(library, "_strerror_r", &darwin_strerror_r);
    define(library, "_perror", &darwin_perror);
}

}  // namespace nightcap::darwin
