// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Not a patch: logs what each patch did at launch (applied, not found, failed) and how long its
// search took.

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <optional>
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
    std::fprintf(stderr, "[nightcap] patch '%s' skipped: client code differs (%.1f ms)%s%.*s\n", name_, searched(),
                 consequence.empty() ? "" : "; ", static_cast<int>(consequence.size()), consequence.data());
}

void PatchLog::failed(std::string_view why) {
    std::fprintf(stderr, "[nightcap] patch '%s' failed: %.*s\n", name_, static_cast<int>(why.size()), why.data());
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

}
