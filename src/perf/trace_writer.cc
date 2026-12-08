// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/perf/trace.h"
#include "trace_json.h"

namespace nightcap::perf {
namespace {

constexpr std::size_t kWakeBytes = 256u << 10;
constexpr auto kWritePeriod = std::chrono::milliseconds(250);
constexpr char kTrailer[] = "\n]\n";
constexpr long kTrailerBytes = sizeof(kTrailer) - 1;

std::atomic<std::uint64_t> g_fork_generation{0};
std::atomic<std::uint64_t> g_next_serial{1};

std::uint64_t Clock(clockid_t id) {
    timespec now{};
    clock_gettime(id, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1'000'000'000ULL + static_cast<std::uint64_t>(now.tv_nsec);
}

std::int64_t ThreadId() {
    thread_local const std::int64_t id = static_cast<std::int64_t>(gettid());
    return id;
}

std::int64_t ProcessId() {
    static const std::int64_t id = static_cast<std::int64_t>(getpid());
    return id;
}

void InstallForkHandler() {
    static std::once_flag once;
    std::call_once(once, [] { pthread_atfork(nullptr, nullptr, [] { g_fork_generation.fetch_add(1); }); });
}

struct ThreadBuffer {
    std::mutex lock;
    std::string data;
    std::atomic<bool> exited{false};
};

struct LocalBuffer {
    std::uint64_t serial = 0;
    std::weak_ptr<void> owner;
    std::shared_ptr<ThreadBuffer> buffer;
};

struct LocalBuffers {
    std::vector<LocalBuffer> items;
    ~LocalBuffers() {
        for (LocalBuffer& item : items) item.buffer->exited.store(true, std::memory_order_release);
    }
};

thread_local LocalBuffers t_buffers;

void AppendHead(std::string& out, const char* name, const char* category, char phase, std::uint64_t ts_us) {
    out.append(",\n{\"name\":");
    json::AppendString(out, name != nullptr ? name : "");
    if (category != nullptr) {
        out.append(",\"cat\":");
        json::AppendString(out, category);
    }
    out.append(",\"ph\":\"");
    out.push_back(phase);
    out.append("\",\"ts\":");
    json::AppendUint(out, ts_us);
    out.append(",\"pid\":");
    json::AppendInt(out, ProcessId());
    out.append(",\"tid\":");
    json::AppendInt(out, ThreadId());
}

void AppendCounter(std::string& out, const char* name, std::uint64_t ts_ns, double value) {
    AppendHead(out, name, nullptr, 'C', ts_ns / 1000);
    out.append(",\"args\":{\"value\":");
    json::AppendDouble(out, value);
    out.append("}}");
}

std::string ThreadNameEvent() {
    std::array<char, 16> name{};
    if (pthread_getname_np(pthread_self(), name.data(), name.size()) != 0) name[0] = '\0';
    std::string out = ",\n{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":";
    json::AppendInt(out, ProcessId());
    out.append(",\"tid\":");
    json::AppendInt(out, ThreadId());
    out.append(",\"args\":{\"name\":");
    json::AppendString(out, name.data());
    out.append("}}");
    return out;
}

}

struct TraceWriter::Shared : std::enable_shared_from_this<TraceWriter::Shared> {
    TraceWriterOptions options;
    std::uint64_t serial = g_next_serial.fetch_add(1);
    std::uint64_t fork_generation = g_fork_generation.load();
    std::string path;
    std::FILE* file = nullptr;
    long committed = 1 + kTrailerBytes;
    bool wrote_any = false;

    std::mutex registry_lock;
    std::vector<std::shared_ptr<ThreadBuffer>> buffers;
    std::atomic<std::size_t> pending{0};
    std::atomic<std::uint64_t> dropped{0};
    std::atomic<bool> closed{false};

    std::mutex wake_lock;
    std::condition_variable wake;
    std::condition_variable flushed;
    bool wake_flag = false;
    bool stop = false;
    bool running = false;
    std::uint64_t flush_requested = 0;
    std::uint64_t flush_done = 0;
    std::thread thread;
    std::mutex close_lock;

    ~Shared() {
        if (thread.joinable()) thread.detach();
    }

    ThreadBuffer* BufferForThisThread();
    void Run();
    bool Drain();
    bool Write(std::string& chunk);
};

ThreadBuffer* TraceWriter::Shared::BufferForThisThread() {
    for (LocalBuffer& item : t_buffers.items) {
        if (item.serial == serial) return item.buffer.get();
    }
    std::erase_if(t_buffers.items, [](const LocalBuffer& item) { return item.owner.expired(); });
    auto buffer = std::make_shared<ThreadBuffer>();
    if (options.thread_names) {
        buffer->data = ThreadNameEvent();
        pending.fetch_add(buffer->data.size(), std::memory_order_relaxed);
    }
    {
        const std::lock_guard guard(registry_lock);
        buffers.push_back(buffer);
    }
    t_buffers.items.push_back({serial, std::weak_ptr<void>(weak_from_this()), buffer});
    return buffer.get();
}

bool TraceWriter::Shared::Write(std::string& chunk) {
    if (chunk.empty() || file == nullptr) return true;
    std::string_view body = chunk;
    if (!wrote_any) body.remove_prefix(1);
    const bool ok = std::fseek(file, -kTrailerBytes, SEEK_END) == 0 &&
                    std::fwrite(body.data(), 1, body.size(), file) == body.size() &&
                    std::fwrite(kTrailer, 1, kTrailerBytes, file) == static_cast<std::size_t>(kTrailerBytes) &&
                    std::fflush(file) == 0;
    if (!ok) {
        std::fprintf(stderr, "  [profile] trace write failed: %s\n", std::strerror(errno));
        std::fclose(file);
        file = nullptr;
        std::FILE* repair =
            truncate(path.c_str(), committed - kTrailerBytes) == 0 ? std::fopen(path.c_str(), "ab") : nullptr;
        bool repaired = repair != nullptr &&
                        std::fwrite(kTrailer, 1, kTrailerBytes, repair) == static_cast<std::size_t>(kTrailerBytes);
        if (repair != nullptr) repaired = std::fclose(repair) == 0 && repaired;
        if (!repaired) std::fprintf(stderr, "  [profile] trace left unfinished: %s\n", path.c_str());
        closed.store(true, std::memory_order_release);
        return false;
    }
    committed = std::ftell(file);
    wrote_any = true;
    return true;
}

bool TraceWriter::Shared::Drain() {
    std::vector<std::shared_ptr<ThreadBuffer>> current;
    {
        const std::lock_guard guard(registry_lock);
        current = buffers;
    }
    std::string chunk;
    std::string taken;
    for (const std::shared_ptr<ThreadBuffer>& buffer : current) {
        {
            const std::lock_guard guard(buffer->lock);
            taken.swap(buffer->data);
        }
        pending.fetch_sub(taken.size(), std::memory_order_relaxed);
        chunk.append(taken);
        taken.clear();
    }
    {
        const std::lock_guard guard(registry_lock);
        std::erase_if(buffers, [](const std::shared_ptr<ThreadBuffer>& buffer) {
            if (!buffer->exited.load(std::memory_order_acquire)) return false;
            const std::lock_guard inner(buffer->lock);
            return buffer->data.empty();
        });
    }
    return Write(chunk);
}

void TraceWriter::Shared::Run() {
    pthread_setname_np(pthread_self(), "nightcap-trace");
    for (;;) {
        std::unique_lock lock(wake_lock);
        wake.wait_for(lock, kWritePeriod, [&] { return wake_flag || stop || flush_requested != flush_done; });
        wake_flag = false;
        const bool stopping = stop;
        const std::uint64_t target = flush_requested;
        lock.unlock();
        bool ok = Drain();
        if (ok && stopping && dropped.load() > 0) {
            std::string counter;
            AppendCounter(counter, "dropped trace events", TraceClockNanos(), static_cast<double>(dropped.load()));
            ok = Write(counter);
        }
        lock.lock();
        flush_done = target;
        if (!ok || stopping) running = false;
        flushed.notify_all();
        if (!running) return;
    }
}

std::uint64_t TraceClockNanos() { return Clock(CLOCK_MONOTONIC); }
std::uint64_t TraceThreadCpuNanos() { return Clock(CLOCK_THREAD_CPUTIME_ID); }
std::uint64_t TraceProcessCpuNanos() { return Clock(CLOCK_PROCESS_CPUTIME_ID); }

std::unique_ptr<TraceWriter> TraceWriter::Open(const std::string& path, std::string* error,
                                               TraceWriterOptions options) {
    InstallForkHandler();
    std::FILE* file = std::fopen(path.c_str(), "wb");
    const bool ok = file != nullptr && std::fputc('[', file) != EOF &&
                    std::fwrite(kTrailer, 1, kTrailerBytes, file) == static_cast<std::size_t>(kTrailerBytes) &&
                    std::fflush(file) == 0;
    if (!ok) {
        const int code = errno;
        if (file != nullptr) std::fclose(file);
        if (error != nullptr) *error = "could not open profile trace " + path + ": " + std::strerror(code);
        return nullptr;
    }
    auto shared = std::make_shared<Shared>();
    shared->options = options;
    shared->path = path;
    shared->file = file;
    shared->running = true;
    shared->thread = std::thread([raw = shared.get()] { raw->Run(); });
    return std::unique_ptr<TraceWriter>(new TraceWriter(std::move(shared)));
}

TraceWriter::TraceWriter(std::shared_ptr<Shared> shared) : shared_(std::move(shared)) {}

TraceWriter::~TraceWriter() { Close(); }

void TraceWriter::Append(std::string_view event) {
    Shared& shared = *shared_;
    if (g_fork_generation.load(std::memory_order_relaxed) != shared.fork_generation ||
        shared.closed.load(std::memory_order_relaxed)) {
        return;
    }
    const std::size_t before = shared.pending.fetch_add(event.size(), std::memory_order_relaxed);
    if (before + event.size() > shared.options.max_pending_bytes) {
        shared.pending.fetch_sub(event.size(), std::memory_order_relaxed);
        shared.dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    ThreadBuffer* buffer = shared.BufferForThisThread();
    {
        const std::lock_guard guard(buffer->lock);
        if (shared.closed.load(std::memory_order_acquire)) {
            shared.pending.fetch_sub(event.size(), std::memory_order_relaxed);
            return;
        }
        buffer->data.append(event);
    }
    if (before < kWakeBytes && before + event.size() >= kWakeBytes) {
        {
            const std::lock_guard guard(shared.wake_lock);
            shared.wake_flag = true;
        }
        shared.wake.notify_one();
    }
}

void TraceWriter::Slice(const char* name, const char* category, std::uint64_t start_ns, std::uint64_t end_ns,
                        std::initializer_list<TraceArg> args) {
    Slice(name, category, start_ns, end_ns, args.begin(), args.size());
}

void TraceWriter::Slice(const char* name, const char* category, std::uint64_t start_ns, std::uint64_t end_ns,
                        const TraceArg* args, std::size_t count) {
    thread_local std::string scratch;
    scratch.clear();
    const std::uint64_t start_us = start_ns / 1000;
    const std::uint64_t end_us = end_ns / 1000;
    AppendHead(scratch, name, category, 'X', start_us);
    scratch.append(",\"dur\":");
    json::AppendUint(scratch, end_us > start_us ? end_us - start_us : 0);
    if (args != nullptr && count > 0) {
        scratch.append(",\"args\":{");
        for (std::size_t i = 0; i < count; ++i) {
            if (i > 0) scratch.push_back(',');
            json::AppendString(scratch, args[i].key != nullptr ? args[i].key : "");
            scratch.push_back(':');
            json::AppendInt(scratch, args[i].value);
        }
        scratch.push_back('}');
    }
    scratch.push_back('}');
    Append(scratch);
}

void TraceWriter::Counter(const char* name, std::uint64_t ts_ns, double value) {
    thread_local std::string scratch;
    scratch.clear();
    AppendCounter(scratch, name, ts_ns, value);
    Append(scratch);
}

void TraceWriter::Flush() {
    Shared& shared = *shared_;
    std::unique_lock lock(shared.wake_lock);
    if (!shared.running) return;
    const std::uint64_t ticket = ++shared.flush_requested;
    shared.wake.notify_one();
    shared.flushed.wait(lock, [&] { return shared.flush_done >= ticket || !shared.running; });
}

void TraceWriter::Close() {
    Shared& shared = *shared_;
    if (g_fork_generation.load() != shared.fork_generation) return;
    const std::lock_guard close_guard(shared.close_lock);
    shared.closed.store(true, std::memory_order_release);
    {
        const std::lock_guard guard(shared.wake_lock);
        shared.stop = true;
    }
    shared.wake.notify_one();
    if (shared.thread.joinable() && shared.thread.get_id() != std::this_thread::get_id()) shared.thread.join();
    if (shared.file != nullptr) {
        std::fclose(shared.file);
        shared.file = nullptr;
    }
}

std::uint64_t TraceWriter::dropped() const { return shared_->dropped.load(std::memory_order_relaxed); }

TraceWriter* ActiveProfileTrace() {
    static TraceWriter* const writer = []() -> TraceWriter* {
        const char* path = std::getenv(kProfileTraceEnvironment);
        if (path == nullptr || *path == '\0') return nullptr;
        std::string error;
        std::unique_ptr<TraceWriter> opened = TraceWriter::Open(path, &error, {.thread_names = true});
        if (opened == nullptr) {
            std::fprintf(stderr, "  [profile] %s\n", error.c_str());
            return nullptr;
        }
        std::fprintf(stderr, "  [profile] writing Chrome trace to %s\n", path);
        return opened.release();
    }();
    static const struct Closer {
        ~Closer() {
            if (writer != nullptr) writer->Close();
        }
    } closer;
    return writer;
}

void TraceScope::Arg(const char* key, std::int64_t value) {
    assert(count_ < args_.size());
    if (count_ < args_.size()) args_[count_++] = {key, value};
}

}
