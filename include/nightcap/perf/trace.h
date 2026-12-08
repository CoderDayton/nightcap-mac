// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace nightcap::perf {

inline constexpr char kProfileTraceEnvironment[] = "NIGHTCAP_PROFILE_TRACE";

std::uint64_t TraceClockNanos();
std::uint64_t TraceThreadCpuNanos();
std::uint64_t TraceProcessCpuNanos();

struct TraceArg {
    const char* key;
    std::int64_t value;
};

struct TraceWriterOptions {
    std::size_t max_pending_bytes = 64u << 20;
    bool thread_names = false;
};

class TraceWriter {
public:
    static std::unique_ptr<TraceWriter> Open(const std::string& path, std::string* error = nullptr,
                                             TraceWriterOptions options = {});

    TraceWriter(const TraceWriter&) = delete;
    TraceWriter& operator=(const TraceWriter&) = delete;
    ~TraceWriter();

    void Slice(const char* name, const char* category, std::uint64_t start_ns, std::uint64_t end_ns,
               std::initializer_list<TraceArg> args = {});
    void Slice(const char* name, const char* category, std::uint64_t start_ns, std::uint64_t end_ns,
               const TraceArg* args, std::size_t count);
    void Counter(const char* name, std::uint64_t ts_ns, double value);

    void Flush();
    void Close();

    std::uint64_t dropped() const;

    struct Shared;

private:
    explicit TraceWriter(std::shared_ptr<Shared> shared);
    void Append(std::string_view event);

    std::shared_ptr<Shared> shared_;
};

TraceWriter* ActiveProfileTrace();

class TraceScope {
public:
    TraceScope(TraceWriter* writer, const char* name, const char* category)
        : writer_(writer), name_(name), category_(category), start_ns_(writer != nullptr ? TraceClockNanos() : 0) {}
    TraceScope(const TraceScope&) = delete;
    TraceScope& operator=(const TraceScope&) = delete;
    ~TraceScope() {
        if (writer_ != nullptr) writer_->Slice(name_, category_, start_ns_, TraceClockNanos(), args_.data(), count_);
    }

    void Arg(const char* key, std::int64_t value);

private:
    TraceWriter* writer_;
    const char* name_;
    const char* category_;
    std::uint64_t start_ns_;
    std::array<TraceArg, 4> args_{};
    std::size_t count_ = 0;
};

struct FrameCpuSample {
    double process_ms = 0;
    double thread_ms = 0;
    bool has_thread = false;
};

class FrameCpuSampler {
public:
    bool Sample(std::uint64_t thread_id, std::uint64_t thread_cpu_ns, std::uint64_t process_cpu_ns,
                FrameCpuSample* out);

private:
    std::mutex lock_;
    bool primed_ = false;
    std::uint64_t process_ns_ = 0;
    std::uint64_t thread_id_ = 0;
    std::uint64_t thread_ns_ = 0;
};

}
