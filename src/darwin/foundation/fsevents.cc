// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// FSEvents streams over inotify. A stream watches its directory trees on a
// worker thread, coalesces for `latency` seconds, and hands each batch to the
// dispatch queue the client set.

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fnd.h"
#include "nightcap/darwin/dispatch.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

constexpr std::uint32_t kUseCFTypes = 0x1;
constexpr std::uint32_t kFileEvents = 0x10;
constexpr std::uint32_t kMustScanSubDirs = 0x1;
constexpr std::uint32_t kItemCreated = 0x100;
constexpr std::uint32_t kItemRemoved = 0x200;
constexpr std::uint32_t kItemInodeMetaMod = 0x400;
constexpr std::uint32_t kItemRenamed = 0x800;
constexpr std::uint32_t kItemModified = 0x1000;
constexpr std::uint32_t kItemIsFile = 0x10000;
constexpr std::uint32_t kItemIsDir = 0x20000;
constexpr std::size_t kMaxWatches = 8192;
constexpr std::uint32_t kWatchMask =
    IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF;

using Callback = void (*)(void* stream, void* info, std::size_t count, void* paths, const std::uint32_t* flags,
                          const std::uint64_t* ids);

struct Context {
    std::intptr_t version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* describe;
};

struct Event {
    std::string path;
    std::uint32_t flags;
    std::uint64_t id;
};

std::atomic<std::uint64_t> g_next_event_id{1};

struct Stream {
    Callback callback = nullptr;
    Context context{};
    std::vector<std::string> roots;
    double latency = 0;
    std::uint32_t flags = 0;
    int inotify_fd = -1;
    int wake_fd = -1;
    std::map<int, std::string> watches;
    std::mutex mutex;
    std::vector<Event> pending;
    std::recursive_mutex deliver_lock;
    const void* queue = nullptr;
    std::thread worker;
    std::atomic<bool> running{false};
    std::atomic<bool> invalid{false};
    std::atomic<int> refs{1};

    void add_tree(const std::string& root);
    void drain();
    void stop();
    void deliver(std::vector<Event> events);
    void dispatch_pending();
    void work();
};

void Stream::add_tree(const std::string& root) {
    std::vector<std::string> todo{root};
    while (!todo.empty() && watches.size() < kMaxWatches) {
        const std::string path = std::move(todo.back());
        todo.pop_back();
        const int wd = inotify_add_watch(inotify_fd, path.c_str(), kWatchMask);
        if (wd < 0) continue;
        watches[wd] = path;
        std::error_code ec;
        if (!std::filesystem::is_directory(path, ec)) continue;
        for (std::filesystem::directory_iterator
                 it(path, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             !ec && it != end; it.increment(ec)) {
            std::error_code type_error;
            if (it->is_directory(type_error) && !it->is_symlink(type_error)) todo.push_back(it->path().string());
        }
    }
}

std::uint32_t item_flags(std::uint32_t mask) {
    std::uint32_t flags = (mask & IN_ISDIR) != 0 ? kItemIsDir : kItemIsFile;
    if ((mask & IN_CREATE) != 0) flags |= kItemCreated;
    if ((mask & (IN_DELETE | IN_DELETE_SELF)) != 0) flags |= kItemRemoved;
    if ((mask & (IN_MOVED_FROM | IN_MOVED_TO | IN_MOVE_SELF)) != 0) flags |= kItemRenamed;
    if ((mask & IN_MODIFY) != 0) flags |= kItemModified;
    if ((mask & IN_ATTRIB) != 0) flags |= kItemInodeMetaMod;
    return flags;
}

void Stream::drain() {
    const std::lock_guard guard(mutex);
    alignas(inotify_event) char buffer[65536];
    for (;;) {
        const ssize_t got = read(inotify_fd, buffer, sizeof buffer);
        if (got <= 0) break;
        for (ssize_t at = 0; at < got;) {
            const auto* raw = reinterpret_cast<const inotify_event*>(buffer + at);
            at += static_cast<ssize_t>(sizeof(inotify_event) + raw->len);
            if ((raw->mask & IN_Q_OVERFLOW) != 0) {
                pending.push_back({roots.empty() ? std::string() : roots.front(), kMustScanSubDirs, g_next_event_id++});
                continue;
            }
            const auto watch = watches.find(raw->wd);
            if (watch == watches.end()) continue;
            const std::string dir = watch->second;
            if ((raw->mask & IN_IGNORED) != 0) {
                watches.erase(watch);
                continue;
            }
            const std::string path = raw->len > 0 ? dir + "/" + raw->name : dir;
            if ((raw->mask & IN_ISDIR) != 0 && (raw->mask & (IN_CREATE | IN_MOVED_TO)) != 0) add_tree(path);
            if ((flags & kFileEvents) != 0) {
                pending.push_back({path, item_flags(raw->mask), g_next_event_id++});
            } else if (pending.empty() || pending.back().path != dir) {
                pending.push_back({dir, 0, g_next_event_id++});
            }
        }
    }
}

void Stream::deliver(std::vector<Event> events) {
    if (events.empty()) return;
    std::vector<std::uint32_t> event_flags;
    std::vector<std::uint64_t> ids;
    std::vector<std::string> strings;
    for (const Event& event : events) {
        event_flags.push_back(event.flags);
        ids.push_back(event.id);
        strings.push_back(event.path);
    }
    const std::lock_guard guard(deliver_lock);
    if ((flags & kUseCFTypes) != 0) {
        std::vector<fnd::Id> items;
        for (const std::string& path : strings) items.push_back(fnd::string_utf8(path));
        callback(this, context.info, events.size(), fnd::array_from(items), event_flags.data(), ids.data());
        return;
    }
    std::vector<const char*> paths;
    for (const std::string& path : strings) paths.push_back(path.c_str());
    callback(this, context.info, events.size(), paths.data(), event_flags.data(), ids.data());
}

struct Batch {
    Stream* stream;
    std::vector<Event> events;
};

void release_stream(Stream* stream);

void run_batch(void* raw) {
    const std::unique_ptr<Batch> batch(static_cast<Batch*>(raw));
    if (batch->stream->running && !batch->stream->invalid) batch->stream->deliver(std::move(batch->events));
    release_stream(batch->stream);
}

void Stream::dispatch_pending() {
    std::vector<Event> events;
    {
        const std::lock_guard guard(mutex);
        if (queue == nullptr || pending.empty()) return;
        events.swap(pending);
    }
    refs++;
    queue_async_f(queue, new Batch{this, std::move(events)}, &run_batch);
}

void Stream::work() {
    pollfd fds[2] = {{inotify_fd, POLLIN, 0}, {wake_fd, POLLIN, 0}};
    while (running) {
        fds[0].revents = fds[1].revents = 0;
        if (poll(fds, 2, -1) < 0 || (fds[1].revents & POLLIN) != 0) break;
        pollfd wake{wake_fd, POLLIN, 0};
        if (poll(&wake, 1, static_cast<int>(latency * 1000)) > 0) break;
        drain();
        dispatch_pending();
    }
}

void Stream::stop() {
    if (!worker.joinable()) return;
    running = false;
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t wrote = write(wake_fd, &one, sizeof one);
    worker.join();
    std::uint64_t drained = 0;
    [[maybe_unused]] const ssize_t got = read(wake_fd, &drained, sizeof drained);
}

void release_stream(Stream* stream) {
    if (--stream->refs != 0) return;
    stream->stop();
    if (stream->queue != nullptr) release_object(stream->queue);
    if (stream->context.release != nullptr) stream->context.release(stream->context.info);
    if (stream->inotify_fd >= 0) close(stream->inotify_fd);
    if (stream->wake_fd >= 0) close(stream->wake_fd);
    delete stream;
}

Stream* stream_create(const void*, Callback callback, const Context* context, fnd::Id paths, std::uint64_t,
                      double latency, std::uint32_t flags) {
    if (callback == nullptr) return nullptr;
    auto stream = std::make_unique<Stream>();
    stream->callback = callback;
    if (context != nullptr) {
        stream->context = *context;
        if (context->retain != nullptr) context->retain(context->info);
    }
    stream->latency = latency < 0 ? 0 : latency;
    stream->flags = flags;
    if (const std::vector<fnd::Id>* items = fnd::array_items(paths)) {
        for (const fnd::Id item : *items) stream->roots.push_back(fnd::utf8_of(item));
    }
    stream->inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    stream->wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (stream->inotify_fd < 0 || stream->wake_fd < 0) {
        if (stream->context.release != nullptr) stream->context.release(stream->context.info);
        if (stream->inotify_fd >= 0) close(stream->inotify_fd);
        if (stream->wake_fd >= 0) close(stream->wake_fd);
        return nullptr;
    }
    for (const std::string& root : stream->roots) stream->add_tree(root);
    return stream.release();
}

void stream_set_dispatch_queue(Stream* stream, const void* queue) {
    const std::lock_guard guard(stream->mutex);
    if (queue != nullptr) retain_object(queue);
    if (stream->queue != nullptr) release_object(stream->queue);
    stream->queue = queue;
}

std::uint8_t stream_start(Stream* stream) {
    if (stream->worker.joinable() || stream->invalid) return 0;
    stream->running = true;
    stream->worker = std::thread([stream] { stream->work(); });
    return 1;
}

void stream_stop(Stream* stream) { stream->stop(); }

void stream_invalidate(Stream* stream) {
    stream->stop();
    stream->invalid = true;
    stream_set_dispatch_queue(stream, nullptr);
}

void stream_flush_sync(Stream* stream) {
    stream->drain();
    std::vector<Event> events;
    {
        const std::lock_guard guard(stream->mutex);
        events.swap(stream->pending);
    }
    stream->deliver(std::move(events));
}

void stream_release(Stream* stream) { release_stream(stream); }

}  // namespace

void register_fsevents(loader::HostLibrary& library) {
    define(
        library, "_FSEventsGetCurrentEventId",
        +[]() -> std::uint64_t { return g_next_event_id.load(std::memory_order_relaxed) - 1; });
    define(library, "_FSEventStreamCreate", &stream_create);
    define(library, "_FSEventStreamSetDispatchQueue", &stream_set_dispatch_queue);
    define(library, "_FSEventStreamStart", &stream_start);
    define(library, "_FSEventStreamStop", &stream_stop);
    define(library, "_FSEventStreamInvalidate", &stream_invalidate);
    define(library, "_FSEventStreamFlushSync", &stream_flush_sync);
    define(library, "_FSEventStreamRelease", &stream_release);
}

}  // namespace nightcap::darwin
