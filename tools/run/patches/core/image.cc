// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Not a patch: what the patches share for finding the client's code and strings in memory and
// rewriting its instructions safely.

#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {

std::span<unsigned char> image_section(std::uintptr_t header_address, const char* segment, const char* name) {
    constexpr std::uint32_t kMagic64 = 0xfeedfacf;
    constexpr std::uint32_t kSegment64 = 0x19;
    constexpr std::size_t kHeaderSize = 32, kSegmentSize = 72, kSectionSize = 80;
    const auto* header = reinterpret_cast<const unsigned char*>(header_address);
    if (read_at<std::uint32_t>(header) != kMagic64) return {};
    const auto commands = read_at<std::uint32_t>(header + 16);
    // The header starts __TEXT, so section addresses are measured from there.
    std::optional<std::uint64_t> base, address;
    std::uint64_t size = 0;
    const unsigned char* command = header + kHeaderSize;
    for (std::uint32_t i = 0; i < commands; ++i, command += read_at<std::uint32_t>(command + 4)) {
        if (read_at<std::uint32_t>(command) != kSegment64) continue;
        const char* segment_name = reinterpret_cast<const char*>(command + 8);
        if (std::strncmp(segment_name, "__TEXT", 16) == 0) base = read_at<std::uint64_t>(command + 24);
        if (std::strncmp(segment_name, segment, 16) != 0) continue;
        const unsigned char* section = command + kSegmentSize;
        for (std::uint32_t s = 0; s < read_at<std::uint32_t>(command + 64); ++s, section += kSectionSize) {
            if (std::strncmp(reinterpret_cast<const char*>(section), name, 16) != 0) continue;
            address = read_at<std::uint64_t>(section + 32);
            size = read_at<std::uint64_t>(section + 40);
        }
    }
    if (!base || !address) return {};
    return {reinterpret_cast<unsigned char*>(header_address + (*address - *base)), size};
}

std::span<unsigned char> text_section(std::uintptr_t header_address, const char* name) {
    return image_section(header_address, "__TEXT", name);
}

std::string_view guest_string(std::uintptr_t string) {
    if (string == 0) return {};
    const auto* bytes = reinterpret_cast<const unsigned char*>(string);
    if ((bytes[0] & 1) == 0) return {reinterpret_cast<const char*>(bytes + 1), static_cast<std::size_t>(bytes[0] >> 1)};
    return {read_at<const char*>(bytes + 16), read_at<std::size_t>(bytes + 8)};
}

std::array<unsigned char, 12> jump_to(const void* hook) {
    std::array<unsigned char, 12> code = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    const auto address = reinterpret_cast<std::uintptr_t>(hook);
    std::memcpy(&code[2], &address, sizeof address);
    return code;
}

bool write_code(void* target, std::span<const unsigned char> bytes) {
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    const auto start = reinterpret_cast<std::uintptr_t>(target) & ~(page - 1);
    const auto end = (reinterpret_cast<std::uintptr_t>(target) + bytes.size() + page - 1) & ~(page - 1);
    if (mprotect(reinterpret_cast<void*>(start), end - start, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
    std::memcpy(target, bytes.data(), bytes.size());
    return mprotect(reinterpret_cast<void*>(start), end - start, PROT_READ | PROT_EXEC) == 0;
}

void* map_near(const void* address, std::size_t size) {
    constexpr std::uintptr_t kStep = std::uintptr_t{1} << 24;  // 16 MiB
    constexpr std::intptr_t kReach = (std::intptr_t{1} << 31) - (std::intptr_t{1} << 24);
    const auto from = reinterpret_cast<std::uintptr_t>(address) & ~(kStep - 1);
    for (std::uintptr_t step = 1; step < 120; ++step) {
        for (const bool below : {true, false}) {
            if (below && from < step * kStep) continue;
            const std::uintptr_t hint = below ? from - step * kStep : from + step * kStep;
            void* page = mmap(reinterpret_cast<void*>(hint), size, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
            if (page == MAP_FAILED) continue;
            const auto distance = reinterpret_cast<std::intptr_t>(page) - reinterpret_cast<std::intptr_t>(address);
            if (distance < kReach && distance > -kReach) return page;
            munmap(page, size);
        }
    }
    return nullptr;
}

const void* jump_near(const void* from, const void* hook) {
    const std::array<unsigned char, 12> jump = jump_to(hook);
    void* stub = map_near(from, jump.size());
    if (stub == nullptr) return nullptr;
    std::memcpy(stub, jump.data(), jump.size());
    if (mprotect(stub, jump.size(), PROT_READ | PROT_EXEC) != 0) {
        munmap(stub, jump.size());
        return nullptr;
    }
    return stub;
}

bool write_rel32(unsigned char* at, unsigned char opcode, const void* target) {
    std::array<unsigned char, kRel32Length> instruction = {opcode};
    const auto offset = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(target) -
                                                  reinterpret_cast<std::intptr_t>(at + instruction.size()));
    std::memcpy(&instruction[1], &offset, sizeof offset);
    return write_code(at, instruction);
}

void* replay_prologue(const unsigned char* function, std::size_t length) {
    std::array<unsigned char, 14> resume = {0xff, 0x25, 0, 0, 0, 0};
    const auto rest = reinterpret_cast<std::uintptr_t>(function + length);
    std::memcpy(&resume[6], &rest, sizeof rest);
    const std::size_t size = length + resume.size();
    void* code = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED) return nullptr;
    std::memcpy(code, function, length);
    std::memcpy(static_cast<unsigned char*>(code) + length, resume.data(), resume.size());
    if (mprotect(code, size, PROT_READ | PROT_EXEC) != 0) {
        munmap(code, size);
        return nullptr;
    }
    return code;
}

}
