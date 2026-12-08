// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {

PatchLog::PatchLog(const char* name) : name_(name), started_(std::chrono::steady_clock::now()) {}

double PatchLog::searched() {
    if (!search_ms_) {
        search_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count();
    }
    return *search_ms_;
}

double PatchLog::since_search() const {
    const double total = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count();
    return total - search_ms_.value_or(total);
}

void PatchLog::skipped(std::string_view consequence) {
    std::fprintf(stderr, "[nightcap] patch '%s' skipped: client code differs (%.1f ms)%.*s\n", name_, searched(),
                 static_cast<int>(consequence.size()), consequence.data());
}

bool PatchLog::jump(void* target, const void* hook, std::string_view detail) {
    const double ms = searched();
    const bool written = write_code(target, jump_to(hook));
    std::fprintf(stderr, "[nightcap] patch '%s' %s%.*s\n", name_, written ? "applied" : "failed",
                 static_cast<int>(detail.size()), detail.data());
    std::fprintf(stderr, "[nightcap] patch '%s' located at %p in %.1f ms\n", name_, target, ms);
    return written;
}

void PatchLog::say(const char* format, ...) {
    std::fprintf(stderr, "[nightcap] patch '%s'", name_);
    va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::fputc('\n', stderr);
}

void apply_client_patches(std::string_view executable, std::uintptr_t header_address) {
    const Patch* const patches[] = {&inert_crash_reporter(), &no_client_self_update()};
    std::span<unsigned char> text;
    for (const Patch* patch : patches) {
        if (executable != patch->executable) continue;
        if (text.empty()) text = text_section(header_address);
        PatchLog log(patch->name);
        const std::optional<std::size_t> match = find_unique(text, patch->pattern);
        log.searched();
        unsigned char* target = match ? text.data() + *match : nullptr;
        if (target == nullptr || (patch->prepare != nullptr && !patch->prepare(target))) {
            log.skipped();
            continue;
        }
        log.jump(target, patch->hook);
    }
}

}
