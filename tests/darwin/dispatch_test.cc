// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/darwin/dispatch.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;
using Fn = void (*)(void*);
using Queue = void*;
using namespace std::chrono_literals;

constexpr std::uint64_t kForever = ~std::uint64_t{0};
constexpr std::int32_t kNeedsFree = 1 << 24;

struct BlockHeader {
    void* isa;
    std::int32_t flags;
    std::int32_t reserved;
    void (*invoke)(void*);
};

std::int32_t refcount(const void* block) { return static_cast<const BlockHeader*>(block)->flags & 0xfffe; }

std::int64_t uptime_ns() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC_RAW, &now);
    return static_cast<std::int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec;
}

struct HostCounter {
    int calls = 0;
    long last = 0;
    int freed = 0;
};

void count_call(void* block, long value) {
    auto* counter = static_cast<HostCounter*>(host_block_context(block));
    counter->calls++;
    counter->last = value;
}

TEST(HostBlock, CallsWithItsContextAndFreesItOnTheLastRelease) {
    HostCounter counter;
    void* block = make_host_block(reinterpret_cast<void*>(&count_call), &counter,
                                  [](void* context) { static_cast<HostCounter*>(context)->freed++; });
    ASSERT_NE(block, nullptr);
    EXPECT_TRUE(is_block_object(block));
    EXPECT_EQ(refcount(block), 2);
    void (*invoke)(void*, long) = nullptr;
    std::memcpy(&invoke, &static_cast<BlockHeader*>(block)->invoke, sizeof invoke);
    invoke(block, 7);
    EXPECT_EQ(counter.calls, 1);
    EXPECT_EQ(counter.last, 7);
    void* kept = block_copy(block);
    EXPECT_EQ(kept, block);
    EXPECT_EQ(refcount(block), 4);
    block_release(block);
    EXPECT_EQ(counter.freed, 0);
    block_release(kept);
    EXPECT_EQ(counter.freed, 1);
}

TEST(HostBlock, RefusesAMissingInvokeAndReadsNoContextFromOtherBlocks) {
    EXPECT_EQ(make_host_block(nullptr, nullptr, nullptr), nullptr);
    EXPECT_EQ(host_block_context(nullptr), nullptr);
    void* const isa[1] = {nullptr};
    struct {
        const void* isa;
        std::int32_t flags = 1 << 28, reserved = 0;
        void* invoke = nullptr;
        const void* descriptor = nullptr;
    } global{isa};
    EXPECT_EQ(host_block_context(&global), nullptr);
}

bool eventually(const std::function<bool()>& done, std::chrono::milliseconds limit = 5s) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

void count(void* counter) { static_cast<std::atomic<int>*>(counter)->fetch_add(1); }
void nothing(void*) {}

class DarwinDispatch : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("dispatch_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static Queue global(long id = 0) { return fn<Queue (*)(long, unsigned long)>("_probe_global_queue")(id, 0); }
    static Queue serial(const char* label) { return fn<Queue (*)(const char*)>("_probe_queue_create")(label); }
    static Queue main_queue() { return fn<Queue (*)()>("_probe_main_queue")(); }
    static const char* label(Queue q) { return fn<const char* (*)(Queue)>("_probe_label")(q); }
    static void async(Queue q, Fn f, void* ctx) { fn<void (*)(Queue, Fn, void*)>("_probe_async")(q, f, ctx); }
    static void async_f(Queue q, Fn f, void* ctx) { fn<void (*)(Queue, Fn, void*)>("_probe_async_f")(q, f, ctx); }
    static void sync(Queue q, Fn f, void* ctx) { fn<void (*)(Queue, Fn, void*)>("_probe_sync")(q, f, ctx); }
    static void sync_f(Queue q, Fn f, void* ctx) { fn<void (*)(Queue, Fn, void*)>("_probe_sync_f")(q, f, ctx); }
    static std::uint64_t time(std::uint64_t when, long long delta) {
        return fn<std::uint64_t (*)(std::uint64_t, long long)>("_probe_time")(when, delta);
    }
    static void release(void* object) { fn<void (*)(void*)>("_probe_release")(object); }
    static void* semaphore(long value) { return fn<void* (*)(long)>("_probe_semaphore_create")(value); }
    static long signal(void* s) { return fn<long (*)(void*)>("_probe_semaphore_signal")(s); }
    static long wait(void* s, std::uint64_t timeout) {
        return fn<long (*)(void*, std::uint64_t)>("_probe_semaphore_wait")(s, timeout);
    }

    static loader::Linker* linker_;
};

loader::Linker* DarwinDispatch::linker_ = nullptr;

struct Handoff {
    void* copy = nullptr;
    int seen_refcount[3] = {};
    bool stack_was_heap = true;
};

TEST_F(DarwinDispatch, BlockCopiesShareTheirByref) {
    Handoff handoff;
    const auto host = +[](void* block, void* raw) {
        auto& h = *static_cast<Handoff*>(raw);
        h.stack_was_heap = (static_cast<BlockHeader*>(block)->flags & kNeedsFree) != 0;
        h.copy = block_copy(block);
        h.seen_refcount[0] = refcount(h.copy);
        EXPECT_EQ(block_copy(h.copy), h.copy) << "a heap block gains a reference";
        h.seen_refcount[1] = refcount(h.copy);
        block_release(h.copy);
        h.seen_refcount[2] = refcount(h.copy);
        // Both the stack block and its copy reach the variable through the heap byref.
        auto* heap = static_cast<BlockHeader*>(h.copy);
        heap->invoke(heap);
        static_cast<BlockHeader*>(block)->invoke(block);
    };
    const int value = fn<int (*)(void (*)(void*, void*), void*)>("_probe_byref_handoff")(host, &handoff);
    EXPECT_FALSE(handoff.stack_was_heap);
    ASSERT_NE(handoff.copy, nullptr);
    EXPECT_EQ(handoff.seen_refcount[0], 2);
    EXPECT_EQ(handoff.seen_refcount[1], 4);
    EXPECT_EQ(handoff.seen_refcount[2], 2);
    EXPECT_EQ(value, 100);
    block_release(handoff.copy);  // frees the block and, with it, the byref; ASan checks both
    EXPECT_EQ(block_copy(nullptr), nullptr);

    const Queue q = serial("test.byref");
    EXPECT_EQ(fn<int (*)(Queue, int)>("_probe_byref_counter")(q, 100), 100);
    release(q);
}

struct Ordered {
    std::mutex mutex;
    std::vector<int> order;
    std::atomic<int> running = 0;
    bool overlapped = false;
};

struct Step {
    Ordered* record;
    int index;
};

void record_step(void* raw) {
    auto* step = static_cast<Step*>(raw);
    if (step->record->running.fetch_add(1) != 0) step->record->overlapped = true;
    std::this_thread::yield();
    {
        std::lock_guard lock(step->record->mutex);
        step->record->order.push_back(step->index);
    }
    step->record->running.fetch_sub(1);
}

TEST_F(DarwinDispatch, SerialQueueRunsInOrder) {
    const Queue q = serial("test.serial");
    EXPECT_STREQ(label(q), "test.serial");
    Ordered record;
    std::vector<Step> steps;
    for (int i = 0; i < 300; ++i) steps.push_back({&record, i});
    for (Step& step : steps) (step.index % 2 == 0 ? async : async_f)(q, record_step, &step);
    sync_f(q, nothing, nullptr);
    std::vector<int> expected(300);
    for (int i = 0; i < 300; ++i) expected[static_cast<std::size_t>(i)] = i;
    EXPECT_EQ(record.order, expected);
    EXPECT_FALSE(record.overlapped);

    // A serial queue targeting another runs inside it.
    const Queue inner = fn<Queue (*)(const char*, Queue)>("_probe_queue_create_with_target")("test.inner", q);
    Ordered nested;
    std::vector<Step> more;
    for (int i = 0; i < 50; ++i) more.push_back({&nested, i});
    for (Step& step : more) async_f(step.index % 2 == 0 ? inner : q, record_step, &step);
    sync(inner, nothing, nullptr);
    sync(q, nothing, nullptr);
    EXPECT_EQ(nested.order.size(), 50u);
    EXPECT_FALSE(nested.overlapped) << "the inner queue's items are serialized with the outer queue's";
    release(inner);
    release(q);
}

struct Rendezvous {
    std::mutex mutex;
    std::condition_variable cv;
    int arrived = 0;
    int target = 0;
    std::atomic<int> met = 0;
};

void meet(void* raw) {
    auto& r = *static_cast<Rendezvous*>(raw);
    std::unique_lock lock(r.mutex);
    ++r.arrived;
    r.cv.notify_all();
    if (r.cv.wait_for(lock, 5s, [&] { return r.arrived >= r.target; })) ++r.met;
}

TEST_F(DarwinDispatch, GlobalQueuesRunConcurrently) {
    EXPECT_STREQ(label(global(0)), "com.apple.root.default-qos");
    EXPECT_EQ(global(0x15), global(0));
    EXPECT_NE(global(0x11), nullptr);
    EXPECT_NE(global(-0x8000), nullptr);
    EXPECT_NE(global(2), nullptr);
    EXPECT_EQ(global(12345), nullptr);
    EXPECT_EQ(fn<Queue (*)(long, unsigned long)>("_probe_global_queue")(0, 1), nullptr);

    Rendezvous r;
    r.target = 2;
    async(global(0x11), meet, &r);
    async_f(global(0), meet, &r);
    ASSERT_TRUE(eventually([&] { return r.met.load() == 2; }));
}

TEST_F(DarwinDispatch, SyncRunsInlineOnAnIdleQueue) {
    const Queue q = serial("test.inline");
    pid_t ran_on = 0;
    sync(q, +[](void* out) { *static_cast<pid_t*>(out) = gettid(); }, &ran_on);
    EXPECT_EQ(ran_on, gettid());
    const char* inside = nullptr;
    fn<void (*)(Queue, const char**)>("_probe_label_inside")(q, &inside);
    EXPECT_STREQ(inside, "test.inline");
    fn<void (*)(Queue, const char**)>("_probe_label_inside")(global(0x11), &inside);
    EXPECT_STREQ(inside, "com.apple.root.utility-qos");
    EXPECT_STREQ(label(nullptr), "com.apple.main-thread") << "the main thread outside any queue";

    // Behind queued work, sync waits its turn.
    struct Gate {
        std::atomic<bool> open = false;
        std::atomic<int> order = 0;
        int blocker_saw = -1, sync_saw = -1;
    } gate;
    async(
        q,
        +[](void* raw) {
            auto& g = *static_cast<Gate*>(raw);
            while (!g.open) std::this_thread::sleep_for(1ms);
            g.blocker_saw = g.order++;
        },
        &gate);
    std::thread opener([&] {
        std::this_thread::sleep_for(30ms);
        gate.open = true;
    });
    sync_f(
        q,
        +[](void* raw) {
            auto& g = *static_cast<Gate*>(raw);
            g.sync_saw = g.order++;
        },
        &gate);
    opener.join();
    EXPECT_EQ(gate.blocker_saw, 0);
    EXPECT_EQ(gate.sync_saw, 1);
    release(q);
}

TEST_F(DarwinDispatch, GroupNotifiesAfterTheLastLeave) {
    const auto create = fn<void* (*)()>("_probe_group_create");
    const auto enter = fn<void (*)(void*)>("_probe_group_enter");
    const auto leave = fn<void (*)(void*)>("_probe_group_leave");
    const auto notify = fn<void (*)(void*, Queue, Fn, void*)>("_probe_group_notify");
    void* group = create();
    ASSERT_TRUE(is_dispatch_object(group));
    enter(group);
    enter(group);
    std::atomic<int> notified = 0;
    notify(group, global(0), count, &notified);
    notify(group, global(0), count, &notified);
    release(group);  // the members keep it alive
    leave(group);
    std::this_thread::sleep_for(20ms);
    EXPECT_EQ(notified, 0);
    leave(group);
    EXPECT_TRUE(eventually([&] { return notified == 2; }));

    void* empty = create();
    notify(empty, global(0), count, &notified);
    EXPECT_TRUE(eventually([&] { return notified == 3; })) << "an empty group notifies at once";
    release(empty);
}

struct Timed {
    std::atomic<std::int64_t> ran_at = 0;
};

TEST_F(DarwinDispatch, AfterWaitsForItsDeadline) {
    const std::int64_t before = uptime_ns();
    const auto now = static_cast<std::int64_t>(time(0, 0));
    EXPECT_GE(now, before);
    EXPECT_LT(now - before, 50'000'000);
    EXPECT_EQ(time(kForever, 5), kForever);
    EXPECT_EQ(time(0, INT64_MAX), kForever);
    EXPECT_EQ(time(1000, -5000), 1u) << "the past clamps to the earliest time";

    const auto stamp = +[](void* raw) { static_cast<Timed*>(raw)->ran_at = uptime_ns(); };
    Timed block, function, never;
    const std::int64_t start = uptime_ns();
    fn<void (*)(std::uint64_t, Queue, Fn, void*)>("_probe_after")(time(0, 50'000'000), global(0), stamp, &block);
    const Queue q = serial("test.after");
    fn<void (*)(std::uint64_t, Queue, Fn, void*)>("_probe_after_f")(time(0, 30'000'000), q, stamp, &function);
    release(q);  // the timer keeps the queue alive
    fn<void (*)(std::uint64_t, Queue, Fn, void*)>("_probe_after")(kForever, global(0), stamp, &never);
    ASSERT_TRUE(eventually([&] { return block.ran_at != 0 && function.ran_at != 0; }));
    EXPECT_GE(block.ran_at - start, 50'000'000);
    EXPECT_GE(function.ran_at - start, 30'000'000);
    std::this_thread::sleep_for(20ms);
    EXPECT_EQ(never.ran_at, 0);
}

TEST_F(DarwinDispatch, OnceRunsOnce) {
    long predicate = 0;
    std::atomic<int> runs = 0;
    const auto slow = +[](void* raw) {
        std::this_thread::sleep_for(20ms);
        count(raw);
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < 6; ++i) {
        threads.emplace_back([&] {
            attach_thread();
            fn<void (*)(long*, Fn, void*)>("_probe_once")(&predicate, slow, &runs);
            EXPECT_EQ(runs, 1) << "every caller returns after the one run";
        });
    }
    for (std::thread& t : threads) t.join();
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(predicate, ~0L);
}

TEST_F(DarwinDispatch, SemaphoresWaitAndTimeOut) {
    EXPECT_EQ(semaphore(-1), nullptr);
    void* s = semaphore(1);
    EXPECT_EQ(wait(s, 0), 0) << "takes the initial count";
    const std::int64_t start = uptime_ns();
    EXPECT_NE(wait(s, time(0, 50'000'000)), 0);
    EXPECT_GE(uptime_ns() - start, 45'000'000);
    EXPECT_EQ(signal(s), 0) << "no waiter woken";
    EXPECT_EQ(wait(s, kForever), 0);

    std::atomic<long> result = -1;
    std::thread waiter([&] {
        attach_thread();
        result = wait(s, kForever);
    });
    std::this_thread::sleep_for(20ms);
    EXPECT_EQ(signal(s), 1) << "wakes the waiter";
    waiter.join();
    EXPECT_EQ(result, 0);
    EXPECT_NE(wait(s, 0), 0) << "the count went to the waiter";
    release(s);
}

struct Finalized {
    std::atomic<int> items = 0;
    std::atomic<int> items_at_finalize = -1;
};

TEST_F(DarwinDispatch, FinalizerRunsAfterTheLastItem) {
    const Queue q = fn<Queue (*)(const char*, Queue)>("_probe_queue_create_with_target")("test.final", global(0));
    Finalized state;
    fn<void (*)(void*, void*)>("_probe_set_context")(q, &state);
    fn<void (*)(void*, Fn)>("_probe_set_finalizer")(
        q, +[](void* raw) {
            auto& s = *static_cast<Finalized*>(raw);
            s.items_at_finalize = s.items.load();
        });
    for (int i = 0; i < 10; ++i) {
        async(
            q,
            +[](void* raw) {
                std::this_thread::sleep_for(1ms);
                static_cast<Finalized*>(raw)->items++;
            },
            &state);
    }
    release(q);
    ASSERT_TRUE(eventually([&] { return state.items_at_finalize >= 0; }));
    EXPECT_EQ(state.items_at_finalize, 10);
}

TEST_F(DarwinDispatch, BlocksKeepWhatTheyCapture) {
    const Queue q = serial("test.capture");
    std::atomic<int> ran = 0;
    fn<void (*)(Queue, Fn, void*)>("_probe_capture_object")(
        q,
        +[](void* raw) {
            std::this_thread::sleep_for(20ms);
            count(raw);
        },
        &ran);
    fn<void (*)(Queue, Fn, void*)>("_probe_nested")(q, count, &ran);
    EXPECT_TRUE(eventually([&] { return ran == 2; }));
    sync(q, nothing, nullptr);
    release(q);
}

TEST_F(DarwinDispatch, WorkersGrowWhenBlocksBlock) {
    const int n = static_cast<int>(std::thread::hardware_concurrency()) + 4;
    void* s = semaphore(0);
    std::atomic<int> started = 0;
    fn<void (*)(Queue, void*, int, Fn, void*)>("_probe_blocking_fanout")(global(0), s, n, count, &started);
    EXPECT_TRUE(eventually([&] { return started == n; })) << started << " of " << n;
    for (int i = 0; i < n; ++i) signal(s);
    EXPECT_TRUE(eventually([&] { return started == 2 * n; })) << "each block counts again once woken";
    release(s);
}

// Blocked where dispatch cannot see: past the core count, only the
// starvation check adds workers.
TEST_F(DarwinDispatch, WorkersGrowWhenBlockedElsewhere) {
    Rendezvous r;
    r.target = static_cast<int>(std::thread::hardware_concurrency()) + 4;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < r.target; ++i) async(global(0), meet, &r);
    EXPECT_TRUE(eventually([&] { return r.met == r.target; }, 10s)) << r.met << " of " << r.target;
    RecordProperty("grow_ms", static_cast<int>((std::chrono::steady_clock::now() - start) / 1ms));
}

TEST_F(DarwinDispatch, DataSourceHandlerNeverOverlapsItself) {
    struct Merges {
        std::atomic<void*> source = nullptr;
        std::atomic<int> running = 0, overlaps = 0;
        std::atomic<unsigned long> sum = 0;
        std::atomic<int> runs = 0;
    } m;
    const auto merge = fn<void (*)(void*, unsigned long)>("_probe_source_merge");
    m.source = fn<void* (*)(Queue, Fn, void*)>("_probe_data_source")(
        global(0),
        +[](void* raw) {
            auto& s = *static_cast<Merges*>(raw);
            if (s.running++ != 0) ++s.overlaps;
            std::this_thread::sleep_for(100ms);
            s.sum += fn<unsigned long (*)(void*)>("_probe_source_data")(s.source);
            --s.running;
            ++s.runs;
        },
        &m);
    ASSERT_NE(m.source, nullptr);
    merge(m.source, 1);
    ASSERT_TRUE(eventually([&] { return m.running == 1; }));
    merge(m.source, 10);
    merge(m.source, 100);
    EXPECT_TRUE(eventually([&] { return m.runs == 2 && m.running == 0; }));
    EXPECT_EQ(m.overlaps, 0);
    EXPECT_EQ(m.sum, 111u) << "each run reads its own data";
    release(m.source);
}

TEST_F(DarwinDispatch, MainQueueRunsWhenDrained) {
    EXPECT_FALSE(drain_main_queue(5ms));
    std::atomic<int> wakeups = 0;
    set_main_queue_wakeup(count, &wakeups);
    struct Seen {
        pid_t thread = 0;
        std::string label;
    } seen;
    std::thread([&] {
        attach_thread();
        async(
            main_queue(),
            +[](void* raw) {
                auto& s = *static_cast<Seen*>(raw);
                s.thread = gettid();
                s.label = label(nullptr);
            },
            &seen);
    }).join();
    EXPECT_EQ(wakeups, 1);
    EXPECT_EQ(seen.thread, 0) << "nothing runs it until the host drains";
    EXPECT_TRUE(drain_main_queue(1s));
    EXPECT_EQ(seen.thread, getpid());
    EXPECT_EQ(seen.label, "com.apple.main-thread");

    std::atomic<bool> returned = false;
    std::atomic<int> ran = 0;
    std::thread syncer([&] {
        attach_thread();
        sync_f(main_queue(), count, &ran);
        returned = true;
    });
    EXPECT_TRUE(drain_main_queue(5s));
    syncer.join();
    EXPECT_TRUE(returned);
    EXPECT_EQ(ran, 1);
    set_main_queue_wakeup(nullptr, nullptr);
}

TEST_F(DarwinDispatch, DataCopiesOrWrapsItsBytes) {
    char text[] = "nightcap";
    void* copied = fn<void* (*)(const void*, std::size_t)>("_probe_data_copy")(text, 8);
    ASSERT_TRUE(is_dispatch_object(copied));
    text[0] = 'N';
    const auto bytes = data_bytes(copied);
    ASSERT_EQ(bytes.size(), 8u);
    EXPECT_EQ(std::memcmp(bytes.data(), "nightcap", 8), 0) << "the default destructor copies";
    release(copied);

    const auto wrap = fn<void* (*)(const void*, std::size_t, Queue, Fn, void*)>("_probe_data_wrap");
    const Queue q = serial("test.data");
    std::atomic<int> destroyed = 0;
    void* wrapped = wrap(text, 8, q, count, &destroyed);
    EXPECT_EQ(static_cast<const void*>(data_bytes(wrapped).data()), static_cast<void*>(text));
    std::this_thread::sleep_for(10ms);
    EXPECT_EQ(destroyed, 0);
    release(wrapped);
    sync(q, nothing, nullptr);
    EXPECT_EQ(destroyed, 1) << "the destructor ran on its queue";

    void* empty = wrap(text, 0, nullptr, count, &destroyed);
    EXPECT_TRUE(data_bytes(empty).empty());
    EXPECT_TRUE(eventually([&] { return destroyed == 2; }));
    release(empty);
    release(q);
    void* not_dispatch[2] = {};
    EXPECT_FALSE(is_dispatch_object(not_dispatch));
}

}  // namespace
}  // namespace nightcap::darwin

#endif
