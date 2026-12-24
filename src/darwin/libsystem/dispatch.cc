// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// libdispatch: queues, groups, semaphores, once, timers, data and process
// sources. One worker
// pool runs every root queue. A serial queue runs on its target by putting
// its own drain item there, so items of a queue run one at a time in FIFO
// order and pending items keep the queue alive.

#include "nightcap/darwin/dispatch.h"

#include <fcntl.h>
#include <pthread.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <new>
#include <thread>
#include <utility>
#include <vector>

extern "C" int __cxa_atexit(void (*)(void*), void*, void*);

#include "clock.h"
#include "futex.h"
#include "generated/abi.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

namespace nightcap::darwin {
namespace objc {
void* pool_push();
void pool_pop(void* token);
}
namespace {

[[noreturn]] void fatal(const char* message) {
    std::fprintf(stderr, "nightcap: dispatch: %s\n", message);
    std::abort();
}

template <typename T>
union NoDestroy {
    template <typename... A>
    explicit NoDestroy(A&&... args) : value(std::forward<A>(args)...) {}
    ~NoDestroy() {}
    T value;
};

// ---- Time: dispatch_time_t counts mach_absolute_time nanoseconds; wall
// times are stored negated, and DISPATCH_WALLTIME_NOW is ~1.

constexpr std::uint64_t kTimeNow = 0;
constexpr std::uint64_t kTimeForever = ~std::uint64_t{0};
constexpr std::uint64_t kWalltimeNow = ~std::uint64_t{1};

std::int64_t clock_ns(clockid_t clock) {
    timespec now{};
    clock_gettime(clock, &now);
    return static_cast<std::int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec;
}

std::int64_t uptime_ns() { return clock_ns(kUptimeClock); }

bool is_walltime(std::uint64_t when) { return when != kTimeForever && static_cast<std::int64_t>(when) < 0; }

std::int64_t wall_ns(std::uint64_t when) {
    return when == kWalltimeNow ? clock_ns(CLOCK_REALTIME) : -static_cast<std::int64_t>(when);
}

std::uint64_t dispatch_time(std::uint64_t when, std::int64_t delta) {
    if (when == kTimeForever) return kTimeForever;
    const bool wall = is_walltime(when);
    const std::int64_t base = wall ? wall_ns(when) : (when == kTimeNow ? uptime_ns() : static_cast<std::int64_t>(when));
    std::int64_t result = 0;
    if (__builtin_add_overflow(base, delta, &result)) return delta < 0 ? 1 : kTimeForever;
    if (result <= 0) return wall ? kWalltimeNow : 1;
    return wall ? static_cast<std::uint64_t>(-result) : static_cast<std::uint64_t>(result);
}

// A deadline on the uptime clock, or kTimeForever.
std::uint64_t deadline_of(std::uint64_t when) {
    if (when == kTimeForever) return kTimeForever;
    if (when == kTimeNow) return static_cast<std::uint64_t>(uptime_ns());
    if (!is_walltime(when)) return when;
    const std::int64_t ahead = wall_ns(when) - clock_ns(CLOCK_REALTIME);
    return static_cast<std::uint64_t>(uptime_ns() + std::max<std::int64_t>(ahead, 0));
}

// ---- Objects. Every one starts with an isa word, as on Darwin.

struct Class {
    const char* name;
};
constexpr Class kQueueClass{"OS_dispatch_queue"};
constexpr Class kGroupClass{"OS_dispatch_group"};
constexpr Class kSemaphoreClass{"OS_dispatch_semaphore"};
constexpr Class kDataClass{"OS_dispatch_data"};
constexpr Class kSourceClass{"OS_dispatch_source"};

// Statically allocated objects (the main and root queues, the empty data)
// ignore retain, release, context and finalizer, as Darwin's do.
constexpr std::int64_t kImmortal = std::int64_t{1} << 62;

struct Object {
    explicit Object(const Class* cls, std::int64_t references = 1) : isa(cls), refs(references) {}
    const Class* isa;
    std::atomic<std::int64_t> refs;
    void* context = nullptr;
    void (*finalizer)(void*) = nullptr;
    bool immortal() const { return refs.load(std::memory_order_relaxed) >= kImmortal / 2; }
};

void dispose(Object* object);

void retain(Object* object) {
    if (object == nullptr || object->immortal()) return;
    object->refs.fetch_add(1, std::memory_order_relaxed);
}

void release(Object* object) {
    if (object == nullptr || object->immortal()) return;
    const std::int64_t old = object->refs.fetch_sub(1, std::memory_order_acq_rel);
    if (old == 1) dispose(object);
    if (old <= 0) fatal("object over-released");
}

// ---- Work items and the calling thread's queue stack.

struct Queue;

enum class WorkKind : std::uint8_t { Function, Block, Sync, Drain };

struct Work {
    Work* next = nullptr;
    WorkKind kind = WorkKind::Function;
    Queue* origin = nullptr;  // the queue it was submitted to
    void (*function)(void*) = nullptr;
    void* context = nullptr;  // the heap block, or the queue to drain
    std::atomic<std::uint32_t> done{0};
};

struct WorkList {
    Work* head = nullptr;
    Work* tail = nullptr;
    bool empty() const { return head == nullptr; }
    void push(Work* work) {
        work->next = nullptr;
        (tail != nullptr ? tail->next : head) = work;
        tail = work;
    }
    void push_front(Work* work) {
        work->next = head;
        head = work;
        if (tail == nullptr) tail = work;
    }
    Work* pop() {
        Work* work = head;
        if (work != nullptr) {
            head = work->next;
            if (head == nullptr) tail = nullptr;
        }
        return work;
    }
};

// The header of a Darwin block: isa, flags, reserved, invoke.
struct BlockHeader {
    void* isa;
    std::int32_t flags;
    std::int32_t reserved;
    void (*invoke)(void*);
};

void invoke_block(void* block) { static_cast<BlockHeader*>(block)->invoke(block); }

Work* new_work(WorkKind kind, void (*function)(void*), void* context) {
    auto* work = new (std::nothrow) Work;
    if (work == nullptr) fatal("out of memory");
    work->kind = kind;
    work->function = function;
    work->context = context;
    return work;
}

Work* block_work(void* block) {
    void* copy = block_copy(block);
    if (copy == nullptr) fatal("cannot copy a block");
    return new_work(WorkKind::Block, invoke_block, copy);
}

enum class QueueKind : std::uint8_t { Root, Main, Serial };

struct Queue : Object {
    Queue(QueueKind k, const char* name, Queue* to, std::int64_t references = 1)
        : Object(&kQueueClass, references), kind(k), label(name), target(to) {
        drain.kind = WorkKind::Drain;
        drain.context = this;
    }
    QueueKind kind;
    const char* label;
    bool owns_label = false;
    Queue* target;
    std::mutex mutex;
    WorkList items;
    bool scheduled = false;  // a drain is queued or running, or a sync runs inline
    Work drain;
};

struct Frame {
    explicit Frame(Queue* q);
    ~Frame();
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    Queue* queue;
    Frame* prev;
};

thread_local Frame* t_frame = nullptr;
thread_local bool t_worker = false;

Frame::Frame(Queue* q) : queue(q), prev(t_frame) { t_frame = this; }
Frame::~Frame() { t_frame = prev; }

bool is_main_thread() { return gettid() == getpid(); }

// ---- The worker pool.

constexpr int kMaxThreads = 64;
constexpr std::size_t kWorkerStack = 1 << 20;
constexpr auto kIdleExit = std::chrono::seconds(10);
constexpr std::int64_t kStarvationCheckNs = 20'000'000;

int concurrency() {
    // Read once: performance.cpu_cores is set before the client is loaded.
    static const int value = std::max(2, ReportedCpus(static_cast<int>(std::thread::hardware_concurrency())));
    return value;
}

void execute(Work* work);
void* worker_main(void*);

// Whether a thread is running, not sleeping, from /proc/self/task/<tid>/stat.
bool thread_running(pid_t tid) {
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char text[512];
    const ssize_t got = read(fd, text, sizeof text - 1);
    close(fd);
    if (got <= 0) return false;
    text[got] = '\0';
    const char* end = std::strrchr(text, ')');
    return end != nullptr && end[1] == ' ' && end[2] == 'R';
}

class Manager;
Manager& manager();

// Workers start when work is queued and none is idle, up to the core count
// counting only workers not blocked in dispatch's own waits. Past that the
// manager adds one per 20 ms while work waits and fewer than that many
// workers are running (the rest are blocked elsewhere), up to kMaxThreads.
class Pool {
public:
    void push(Work* work);
    void enter_blocking() {
        std::lock_guard lock(mutex_);
        ++blocked_;
        if (queued_ > waiting_) try_spawn_locked();
    }
    void leave_blocking() {
        std::lock_guard lock(mutex_);
        --blocked_;
    }
    bool starving();
    void run_worker();

private:
    bool try_spawn_locked() {
        if (threads_ - blocked_ >= concurrency() || threads_ >= kMaxThreads) return false;
        return spawn_locked();
    }
    bool spawn_locked() {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, kWorkerStack);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_t thread;
        const int result = pthread_create(&thread, &attr, worker_main, nullptr);
        pthread_attr_destroy(&attr);
        if (result != 0) return false;
        ++threads_;
        return true;
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    WorkList items_;
    int queued_ = 0;
    int threads_ = 0;
    int waiting_ = 0;
    int blocked_ = 0;
    std::vector<pid_t> tids_;
};

Pool& pool() {
    static Pool* const instance = new Pool;
    return *instance;
}

void* worker_main(void*) {
    attach_thread();
    t_worker = true;
    pthread_setname_np(pthread_self(), "nightcap-gcd");
    pool().run_worker();
    return nullptr;
}

void Pool::run_worker() {
    std::unique_lock lock(mutex_);
    tids_.push_back(gettid());
    for (;;) {
        Work* work = items_.pop();
        if (work == nullptr) {
            ++waiting_;
            const std::cv_status status = wake_.wait_for(lock, kIdleExit);
            --waiting_;
            if (status == std::cv_status::timeout && items_.empty()) break;
            continue;
        }
        --queued_;
        lock.unlock();
        execute(work);
        lock.lock();
    }
    std::erase(tids_, gettid());
    --threads_;
}

// Ends a blocking wait's accounting on scope exit; only workers count.
class BlockingScope {
public:
    BlockingScope() : active_(t_worker) {
        if (active_) pool().enter_blocking();
    }
    ~BlockingScope() {
        if (active_) pool().leave_blocking();
    }
    BlockingScope(const BlockingScope&) = delete;
    BlockingScope& operator=(const BlockingScope&) = delete;

private:
    bool active_;
};

// ---- The manager thread: dispatch_after timers and the starvation check.

class Manager {
public:
    void add_timer(std::uint64_t deadline, Work* work) {
        std::lock_guard lock(mutex_);
        const bool earliest = timers_.empty() || deadline < timers_.begin()->first;
        timers_.emplace(deadline, work);
        start_locked();
        if (earliest) wake_.notify_one();
    }
    void watch() {
        std::lock_guard lock(mutex_);
        if (watching_) return;
        watching_ = true;
        next_check_ = uptime_ns() + kStarvationCheckNs;
        start_locked();
        wake_.notify_one();
    }

private:
    void start_locked() {
        if (started_) return;
        started_ = true;
        std::thread([this] { run(); }).detach();
    }
    void run();

    std::mutex mutex_;
    std::condition_variable wake_;
    std::multimap<std::uint64_t, Work*> timers_;
    bool started_ = false;
    bool watching_ = false;
    std::int64_t next_check_ = 0;
};

Manager& manager() {
    static Manager* const instance = new Manager;
    return *instance;
}

void Pool::push(Work* work) {
    bool watch = false;
    {
        std::lock_guard lock(mutex_);
        items_.push(work);
        ++queued_;
        if (waiting_ > 0) wake_.notify_one();
        if (queued_ > waiting_ && !try_spawn_locked()) watch = true;
    }
    if (watch) manager().watch();
}

bool Pool::starving() {
    std::vector<pid_t> tids;
    {
        std::lock_guard lock(mutex_);
        if (queued_ <= waiting_) return false;
        if (threads_ >= kMaxThreads) return true;
        tids = tids_;
    }
    const auto running = std::count_if(tids.begin(), tids.end(), thread_running);
    std::lock_guard lock(mutex_);
    if (queued_ > waiting_ && running < concurrency() && threads_ < kMaxThreads) spawn_locked();
    return queued_ > waiting_;
}

void enqueue(Queue* queue, Work* work);

void Manager::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        const std::int64_t now = uptime_ns();
        while (!timers_.empty() && timers_.begin()->first <= static_cast<std::uint64_t>(now)) {
            Work* work = timers_.begin()->second;
            timers_.erase(timers_.begin());
            lock.unlock();
            Queue* queue = work->origin;
            enqueue(queue, work);
            release(queue);
            lock.lock();
        }
        if (watching_ && now >= next_check_) {
            lock.unlock();
            const bool still = pool().starving();
            lock.lock();
            watching_ = still;
            next_check_ = now + kStarvationCheckNs;
        }
        std::uint64_t deadline = timers_.empty() ? kTimeForever : timers_.begin()->first;
        if (watching_) deadline = std::min(deadline, static_cast<std::uint64_t>(next_check_));
        if (deadline == kTimeForever) {
            wake_.wait(lock);
            continue;
        }
        const std::int64_t left = static_cast<std::int64_t>(deadline) - uptime_ns();
        if (left > 0) wake_.wait_for(lock, std::chrono::nanoseconds(left));
    }
}

constexpr const char* kMainLabel = "com.apple.main-thread";
NoDestroy<Queue> main_queue{QueueKind::Main, kMainLabel, nullptr, kImmortal};

enum Root : std::uint8_t { kInteractive, kInitiated, kDefault, kUtility, kBackground, kRootCount };
NoDestroy<Queue> root_queues[kRootCount] = {
    NoDestroy<Queue>{QueueKind::Root, "com.apple.root.user-interactive-qos", nullptr, kImmortal},
    NoDestroy<Queue>{QueueKind::Root, "com.apple.root.user-initiated-qos", nullptr, kImmortal},
    NoDestroy<Queue>{QueueKind::Root, "com.apple.root.default-qos", nullptr, kImmortal},
    NoDestroy<Queue>{QueueKind::Root, "com.apple.root.utility-qos", nullptr, kImmortal},
    NoDestroy<Queue>{QueueKind::Root, "com.apple.root.background-qos", nullptr, kImmortal},
};

Queue* default_root() { return &root_queues[kDefault].value; }

struct MainWakeup {
    std::condition_variable ready;
    MainQueueWakeup function = nullptr;  // guarded by main_queue's mutex
    void* context = nullptr;
};

std::atomic<std::uint64_t> g_main_posted_ns{0};

MainWakeup& main_wakeup() {
    static MainWakeup* const instance = new MainWakeup;
    return *instance;
}

void enqueue(Queue* queue, Work* work) {
    work->origin = queue;
    switch (queue->kind) {
    case QueueKind::Root: pool().push(work); return;
    case QueueKind::Main: {
        MainWakeup& wakeup = main_wakeup();
        MainQueueWakeup function = nullptr;
        void* context = nullptr;
        {
            std::lock_guard lock(queue->mutex);
            if (queue->items.empty()) {
                function = wakeup.function;
                context = wakeup.context;
                g_main_posted_ns.store(graphics::pacing::Now(), std::memory_order_relaxed);
            }
            queue->items.push(work);
        }
        wakeup.ready.notify_all();
        if (function != nullptr) function(context);
        return;
    }
    case QueueKind::Serial: {
        bool schedule = false;
        {
            std::lock_guard lock(queue->mutex);
            queue->items.push(work);
            schedule = !std::exchange(queue->scheduled, true);
        }
        if (schedule) {
            retain(queue);  // the drain's reference, dropped when it empties the queue
            enqueue(queue->target, &queue->drain);
        }
        return;
    }
    }
}

void drain(Queue* queue) {
    constexpr int kBatch = 32;  // then requeue the drain, so siblings get a turn
    Frame frame(queue);
    for (int n = 0;; ++n) {
        Work* work = nullptr;
        bool requeue = false;
        {
            std::lock_guard lock(queue->mutex);
            if (n == kBatch && !queue->items.empty()) {
                requeue = true;
            } else {
                work = queue->items.pop();
                if (work == nullptr) queue->scheduled = false;
            }
        }
        if (requeue) {
            enqueue(queue->target, &queue->drain);
            return;
        }
        if (work == nullptr) {
            release(queue);
            return;
        }
        execute(work);
    }
}

void finish_sync(Work* work) {
    work->done.store(1, std::memory_order_release);
    // The waiter may already have returned and reused its stack; a wake on a
    // stale futex address is harmless, as futex waiters recheck their word.
    futex_wake(&work->done, 1);
}

void execute(Work* work) {
    Frame frame(work->origin);
    switch (work->kind) {
    case WorkKind::Function: {
        const auto function = work->function;
        void* context = work->context;
        delete work;
        void* pool = objc::pool_push();
        function(context);
        objc::pool_pop(pool);
        return;
    }
    case WorkKind::Block: {
        void* block = work->context;
        delete work;
        void* pool = objc::pool_push();
        invoke_block(block);
        block_release(block);
        objc::pool_pop(pool);
        return;
    }
    case WorkKind::Sync:
        work->function(work->context);
        finish_sync(work);
        return;
    case WorkKind::Drain: drain(static_cast<Queue*>(work->context)); return;
    }
}

// Whether the caller is inside `queue` or a serial queue it targets; a sync
// there would wait on itself. The main thread owns the main queue.
bool owned_by_caller(Queue* queue) {
    for (Queue* q = queue; q != nullptr && q->kind != QueueKind::Root; q = q->target) {
        if (q->kind == QueueKind::Main && is_main_thread()) return true;
        for (const Frame* f = t_frame; f != nullptr; f = f->prev) {
            if (f->queue == q) return true;
        }
    }
    return false;
}

void sync_call(Queue* queue, void* context, void (*function)(void*)) {
    if (queue == nullptr) fatal("dispatch_sync on a null queue");
    if (owned_by_caller(queue)) fatal("dispatch_sync called on a queue the calling thread already runs");
    if (queue->kind == QueueKind::Root) {
        Frame frame(queue);
        function(context);
        return;
    }
    if (queue->kind == QueueKind::Serial && queue->target->kind == QueueKind::Root) {
        bool inline_run = false;
        {
            std::lock_guard lock(queue->mutex);
            inline_run = !std::exchange(queue->scheduled, true);
        }
        if (inline_run) {
            {
                Frame frame(queue);
                function(context);
            }
            bool schedule = false;
            {
                std::lock_guard lock(queue->mutex);
                schedule = !queue->items.empty();
                queue->scheduled = schedule;
            }
            if (schedule) {
                retain(queue);
                enqueue(queue->target, &queue->drain);
            }
            return;
        }
    }
    Work work;
    work.kind = WorkKind::Sync;
    work.function = function;
    work.context = context;
    enqueue(queue, &work);
    BlockingScope blocking;
    while (work.done.load(std::memory_order_acquire) == 0) {
        futex_wait(&work.done, 0, nullptr, graphics::pacing::Wait::kDispatchSync);
    }
}

void after_work(std::uint64_t when, Queue* queue, Work* work) {
    const std::uint64_t deadline = deadline_of(when);
    if (deadline <= static_cast<std::uint64_t>(uptime_ns())) {
        enqueue(queue, work);
        return;
    }
    retain(queue);
    work->origin = queue;
    manager().add_timer(deadline, work);
}

void* get_global_queue(long identifier, unsigned long flags) {
    constexpr unsigned long kOvercommit = 0x2;
    if ((flags & ~kOvercommit) != 0) return nullptr;
    switch (identifier) {
    case 0x21: return &root_queues[kInteractive].value;  // QOS_CLASS_USER_INTERACTIVE
    case 0x19:                                           // QOS_CLASS_USER_INITIATED
    case 2: return &root_queues[kInitiated].value;       // DISPATCH_QUEUE_PRIORITY_HIGH
    case 0x15:                                           // QOS_CLASS_DEFAULT
    case 0: return &root_queues[kDefault].value;         // PRIORITY_DEFAULT, QOS_CLASS_UNSPECIFIED
    case 0x11:                                           // QOS_CLASS_UTILITY
    case -2: return &root_queues[kUtility].value;        // DISPATCH_QUEUE_PRIORITY_LOW
    case 0x09:                                           // QOS_CLASS_BACKGROUND
    case -0x8000: return &root_queues[kBackground].value;
    default: return nullptr;
    }
}

// Every queue made here is serial: the client passes no attributes, and
// Nightcap exports no attribute objects to pass.
Queue* queue_create_with_target(const char* label, const void*, Queue* target) {
    if (target == nullptr) target = default_root();
    char* copy = strdup(label != nullptr ? label : "");
    if (copy == nullptr) return nullptr;
    auto* queue = new (std::nothrow) Queue(QueueKind::Serial, copy, target);
    if (queue == nullptr) {
        std::free(copy);
        return nullptr;
    }
    queue->owns_label = true;
    retain(target);
    return queue;
}

Queue* queue_create(const char* label, const void* attr) { return queue_create_with_target(label, attr, nullptr); }

const char* queue_get_label(Queue* queue) {
    if (queue == nullptr) {
        if (t_frame != nullptr) return t_frame->queue->label;
        return is_main_thread() ? kMainLabel : default_root()->label;
    }
    return queue->label;
}

void async(Queue* queue, void* block) {
    if (queue == nullptr) fatal("dispatch_async on a null queue");
    enqueue(queue, block_work(block));
}

void async_f(Queue* queue, void* context, void (*function)(void*)) {
    if (queue == nullptr) fatal("dispatch_async_f on a null queue");
    enqueue(queue, new_work(WorkKind::Function, function, context));
}

void sync_block(Queue* queue, void* block) { sync_call(queue, block, invoke_block); }
void sync_f(Queue* queue, void* context, void (*function)(void*)) { sync_call(queue, context, function); }

void after(std::uint64_t when, Queue* queue, void* block) {
    if (queue == nullptr) fatal("dispatch_after on a null queue");
    if (when == kTimeForever) return;  // never runs; the block is not kept
    after_work(when, queue, block_work(block));
}

void after_f(std::uint64_t when, Queue* queue, void* context, void (*function)(void*)) {
    if (queue == nullptr) fatal("dispatch_after_f on a null queue");
    if (when == kTimeForever) return;
    after_work(when, queue, new_work(WorkKind::Function, function, context));
}

// ---- Groups. Entering an empty group retains it until it empties again,
// so a group released with members outstanding still runs its notifies.

struct Group : Object {
    Group() : Object(&kGroupClass) {}
    std::mutex mutex;
    std::int64_t count = 0;
    WorkList notify;
};

Group* group_create() { return new (std::nothrow) Group; }

void group_enter(Group* group) {
    std::lock_guard lock(group->mutex);
    if (group->count++ == 0) retain(group);
}

void group_leave(Group* group) {
    WorkList ready;
    {
        std::lock_guard lock(group->mutex);
        if (group->count == 0) fatal("unbalanced dispatch_group_leave");
        if (--group->count != 0) return;
        ready = std::exchange(group->notify, {});
    }
    while (Work* work = ready.pop()) {
        Queue* queue = work->origin;
        enqueue(queue, work);
        release(queue);
    }
    release(group);
}

void group_notify(Group* group, Queue* queue, void* block) {
    if (queue == nullptr) fatal("dispatch_group_notify on a null queue");
    Work* work = block_work(block);
    {
        std::lock_guard lock(group->mutex);
        if (group->count != 0) {
            retain(queue);
            work->origin = queue;
            group->notify.push(work);
            return;
        }
    }
    enqueue(queue, work);
}

// ---- Semaphores. A waiter that times out returns its count unless a
// signal already claimed it, in which case it takes that signal's wakeup.

struct Semaphore : Object {
    explicit Semaphore(long initial) : Object(&kSemaphoreClass), value(initial) {}
    std::atomic<long> value;
    std::atomic<std::uint32_t> wakeups{0};
};

Semaphore* semaphore_create(long value) { return value < 0 ? nullptr : new (std::nothrow) Semaphore(value); }

long semaphore_signal(Semaphore* semaphore) {
    if (semaphore->value.fetch_add(1, std::memory_order_release) >= 0) return 0;
    semaphore->wakeups.fetch_add(1, std::memory_order_release);
    futex_wake(&semaphore->wakeups, 1);
    return 1;
}

long semaphore_wait(Semaphore* semaphore, std::uint64_t timeout) {
    if (semaphore->value.fetch_sub(1, std::memory_order_acquire) > 0) return 0;
    std::uint64_t deadline = deadline_of(timeout);
    BlockingScope blocking;
    for (;;) {
        std::uint32_t tokens = semaphore->wakeups.load(std::memory_order_acquire);
        while (tokens > 0) {
            if (semaphore->wakeups.compare_exchange_weak(tokens, tokens - 1, std::memory_order_acquire)) return 0;
        }
        if (deadline == kTimeForever) {
            futex_wait(&semaphore->wakeups, 0, nullptr, graphics::pacing::Wait::kSemaphore);
            continue;
        }
        const std::int64_t left = static_cast<std::int64_t>(deadline) - uptime_ns();
        if (left <= 0) {
            long value = semaphore->value.load(std::memory_order_relaxed);
            while (value < 0) {
                if (semaphore->value.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
                    return abi::DARWIN_KERN_OPERATION_TIMED_OUT;
                }
            }
            deadline = kTimeForever;
            continue;
        }
        const timespec relative{static_cast<time_t>(left / 1'000'000'000), static_cast<long>(left % 1'000'000'000)};
        futex_wait(&semaphore->wakeups, 0, &relative, graphics::pacing::Wait::kSemaphore);
    }
}

// ---- Once. The predicate is 0, then 1 while running, then ~0, which the
// client's inline check tests before calling.

constexpr long kOnceDone = ~0L;

struct OnceWaiters {
    std::mutex mutex;
    std::condition_variable done;
};

OnceWaiters& once_waiters() {
    static OnceWaiters* const instance = new OnceWaiters;
    return *instance;
}

void once_f(long* predicate, void* context, void (*function)(void*)) {
    std::atomic_ref<long> state(*predicate);
    if (state.load(std::memory_order_acquire) == kOnceDone) return;
    long expected = 0;
    OnceWaiters& waiters = once_waiters();
    if (state.compare_exchange_strong(expected, 1, std::memory_order_acquire)) {
        function(context);
        state.store(kOnceDone, std::memory_order_release);
        {
            std::lock_guard lock(waiters.mutex);
        }
        waiters.done.notify_all();
        return;
    }
    BlockingScope blocking;
    std::unique_lock lock(waiters.mutex);
    waiters.done.wait(lock, [&] { return state.load(std::memory_order_acquire) == kOnceDone; });
}

void once(long* predicate, void* block) { once_f(predicate, block, invoke_block); }

// ---- Data. Bytes are contiguous; a block destructor runs on its queue
// once the data is freed, and no destructor means the bytes were copied.

struct Data : Object {
    explicit Data(std::int64_t references = 1) : Object(&kDataClass, references) {}
    const std::byte* bytes = nullptr;
    std::size_t size = 0;
    bool owned = false;
    void* destructor = nullptr;
    Queue* destructor_queue = nullptr;
};

NoDestroy<Data> empty_data{kImmortal};

Data* data_create(const void* buffer, std::size_t size, Queue* queue, void* destructor) {
    if (buffer == nullptr || size == 0) {
        if (destructor != nullptr) enqueue(queue != nullptr ? queue : default_root(), block_work(destructor));
        return &empty_data.value;
    }
    auto* data = new (std::nothrow) Data;
    if (data == nullptr) return nullptr;
    data->size = size;
    if (destructor == nullptr) {
        auto* copy = static_cast<std::byte*>(std::malloc(size));
        if (copy == nullptr) {
            delete data;
            return nullptr;
        }
        std::memcpy(copy, buffer, size);
        data->bytes = copy;
        data->owned = true;
    } else {
        data->bytes = static_cast<const std::byte*>(buffer);
        data->destructor = block_copy(destructor);
        data->destructor_queue = queue != nullptr ? queue : default_root();
        retain(data->destructor_queue);
    }
    return data;
}

// ---- Sources. Each armed process source has a pidfd in one epoll set,
// and whichever of the watcher and cancel takes the fd owns the watcher's
// reference. Cancel hands that release to the watcher thread, so an event it
// already took from epoll_wait never sees a freed source.

struct SourceType {
    const char* name;
};
const SourceType proc_type{"proc"};
const SourceType data_add_type{"data_add"};

struct Source : Object {
    Source(const SourceType* t, pid_t p, unsigned long m, Queue* q)
        : Object(&kSourceClass), type(t), pid(p), mask(m), queue(q) {}
    const SourceType* const type;
    const pid_t pid;
    const unsigned long mask;
    Queue* const queue;
    std::mutex mutex;
    void* handler = nullptr;  // guarded by mutex
    int suspended = 1;
    bool armed = false;
    int fd = -1;
    std::uint64_t pending = 0;
    std::uint64_t data = 0;
    bool queued = false;
    std::atomic<bool> cancelled{false};
};

class ProcWatcher {
public:
    bool watch(Source* source) {
        std::call_once(started_, [this] { start(); });
        epoll_event event{};
        event.events = EPOLLIN | EPOLLONESHOT;
        event.data.ptr = source;
        return epoll_ >= 0 && ::epoll_ctl(epoll_, EPOLL_CTL_ADD, source->fd, &event) == 0;
    }
    // The caller holds source->mutex and owns its fd.
    void close_fd(Source* source) {
        ::epoll_ctl(epoll_, EPOLL_CTL_DEL, source->fd, nullptr);
        ::close(source->fd);
        source->fd = -1;
    }
    void retire(Source* source) {
        {
            std::lock_guard lock(mutex_);
            retired_.push_back(source);
        }
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = ::write(wake_, &one, sizeof one);
    }

private:
    void start() {
        epoll_ = ::epoll_create1(EPOLL_CLOEXEC);
        wake_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        epoll_event event{};
        event.events = EPOLLIN;
        event.data.ptr = nullptr;
        if (epoll_ < 0 || wake_ < 0 || ::epoll_ctl(epoll_, EPOLL_CTL_ADD, wake_, &event) != 0) {
            fatal("cannot watch processes");
        }
        std::thread([this] { run(); }).detach();
    }
    void run();
    void fire(Source* source);

    std::once_flag started_;
    int epoll_ = -1;
    int wake_ = -1;
    std::mutex mutex_;
    std::vector<Source*> retired_;
};

ProcWatcher& proc_watcher() {
    static ProcWatcher* const instance = new ProcWatcher;
    return *instance;
}

void run_handler(void* context) {
    auto* source = static_cast<Source*>(context);
    void* handler = nullptr;
    {
        std::lock_guard lock(source->mutex);
        if (!source->cancelled.load(std::memory_order_acquire) && source->handler != nullptr) {
            handler = block_copy(source->handler);
        }
    }
    if (handler != nullptr) {
        invoke_block(handler);
        block_release(handler);
    }
    release(source);
}

void ProcWatcher::fire(Source* source) {
    bool owned = false;
    bool run = false;
    {
        std::lock_guard lock(source->mutex);
        if (source->fd >= 0) {
            close_fd(source);
            owned = true;
            run = !source->cancelled.load(std::memory_order_acquire) && (source->mask & abi::DARWIN_NOTE_EXIT) != 0;
        }
    }
    if (run) {
        retain(source);
        enqueue(source->queue, new_work(WorkKind::Function, run_handler, source));
    }
    if (owned) release(source);
}

void ProcWatcher::run() {
    epoll_event events[16];
    for (;;) {
        const int count = ::epoll_wait(epoll_, events, static_cast<int>(std::size(events)), -1);
        for (int i = 0; i < count; ++i) {
            if (events[i].data.ptr == nullptr) {
                std::uint64_t drained = 0;
                [[maybe_unused]] const ssize_t got = ::read(wake_, &drained, sizeof drained);
            } else {
                fire(static_cast<Source*>(events[i].data.ptr));
            }
        }
        std::vector<Source*> retired;
        {
            std::lock_guard lock(mutex_);
            retired.swap(retired_);
        }
        for (Source* source : retired) release(source);
    }
}

void* source_create(const void* type, std::uintptr_t handle, unsigned long mask, Queue* queue) {
    if (type != &proc_type && type != &data_add_type) return nullptr;
    if (queue == nullptr) queue = default_root();
    auto* source =
        new (std::nothrow) Source(static_cast<const SourceType*>(type), static_cast<pid_t>(handle), mask, queue);
    if (source != nullptr) retain(queue);
    return source;
}

void source_set_event_handler(Source* source, void* block) {
    void* copy = block != nullptr ? block_copy(block) : nullptr;
    void* old = nullptr;
    {
        std::lock_guard lock(source->mutex);
        old = std::exchange(source->handler, copy);
    }
    if (old != nullptr) block_release(old);
}

// A process that can't be watched (gone, or not ours to see) leaves the
// source registered with nothing to deliver, as a failed kevent does.
void arm(Source* source) {
    source->fd = static_cast<int>(::syscall(SYS_pidfd_open, source->pid, 0u));
    if (source->fd < 0) return;
    retain(source);  // the watcher's
    if (!proc_watcher().watch(source)) {
        ::close(source->fd);
        source->fd = -1;
        release(source);
    }
}

void queue_data_handler(Source* source);

// `queued` stays set while the handler runs, so data merged meanwhile waits for the next run.
void run_data_handler(void* context) {
    auto* source = static_cast<Source*>(context);
    void* handler = nullptr;
    {
        std::lock_guard lock(source->mutex);
        source->data = std::exchange(source->pending, 0);
        if (source->data != 0 && !source->cancelled.load(std::memory_order_acquire) && source->handler != nullptr) {
            handler = block_copy(source->handler);
        }
    }
    if (handler != nullptr) {
        invoke_block(handler);
        block_release(handler);
    }
    {
        std::lock_guard lock(source->mutex);
        source->queued = false;
        queue_data_handler(source);
    }
    release(source);
}

// The caller holds source->mutex.
void queue_data_handler(Source* source) {
    if (source->queued || source->pending == 0 || source->suspended != 0 ||
        source->cancelled.load(std::memory_order_acquire)) {
        return;
    }
    source->queued = true;
    retain(source);
    enqueue(source->queue, new_work(WorkKind::Function, run_data_handler, source));
}

void source_merge_data(Source* source, unsigned long value) {
    if (source == nullptr || source->type != &data_add_type || value == 0) return;
    std::lock_guard lock(source->mutex);
    source->pending += value;
    queue_data_handler(source);
}

unsigned long source_get_data(Source* source) {
    if (source == nullptr) return 0;
    std::lock_guard lock(source->mutex);
    return source->data;
}

void resume(Object* object) {
    if (object == nullptr || object->isa != &kSourceClass) return;
    auto* source = static_cast<Source*>(object);
    std::lock_guard lock(source->mutex);
    if (source->suspended == 0) fatal("over-resume of a source");
    if (source->type == &data_add_type) {
        if (--source->suspended == 0) queue_data_handler(source);
        return;
    }
    if (--source->suspended != 0 || source->armed) return;
    source->armed = true;
    if (!source->cancelled.load(std::memory_order_acquire)) arm(source);
}

void source_cancel(Source* source) {
    source->cancelled.store(true, std::memory_order_release);
    bool owned = false;
    {
        std::lock_guard lock(source->mutex);
        if (source->fd >= 0) {
            proc_watcher().close_fd(source);
            owned = true;
        }
    }
    if (owned) proc_watcher().retire(source);
}

void set_context(Object* object, void* context) {
    if (object != nullptr && !object->immortal()) object->context = context;
}

void set_finalizer_f(Object* object, void (*finalizer)(void*)) {
    if (object != nullptr && !object->immortal()) object->finalizer = finalizer;
}

void dispatch_release(Object* object) { release(object); }

// The finalizer runs asynchronously on the object's target queue, as on
// Darwin; objects other than queues target the default root queue.
void dispose(Object* object) {
    Queue* const target = object->isa == &kQueueClass ? static_cast<Queue*>(object)->target : default_root();
    if (object->finalizer != nullptr && object->context != nullptr) {
        enqueue(target, new_work(WorkKind::Function, object->finalizer, object->context));
    }
    if (object->isa == &kQueueClass) {
        auto* queue = static_cast<Queue*>(object);
        if (queue->owns_label) std::free(const_cast<char*>(queue->label));
        delete queue;
        release(target);
    } else if (object->isa == &kGroupClass) {
        delete static_cast<Group*>(object);
    } else if (object->isa == &kSemaphoreClass) {
        delete static_cast<Semaphore*>(object);
    } else if (object->isa == &kSourceClass) {
        auto* source = static_cast<Source*>(object);
        if (source->handler != nullptr) block_release(source->handler);
        release(source->queue);
        delete source;
    } else if (object->isa == &kDataClass) {
        auto* data = static_cast<Data*>(object);
        if (data->owned) std::free(const_cast<std::byte*>(data->bytes));
        if (data->destructor != nullptr) {
            Work* work = new_work(WorkKind::Block, invoke_block, data->destructor);
            enqueue(data->destructor_queue, work);
            release(data->destructor_queue);
        }
        delete data;
    }
}

Object* as_object(const void* object) { return static_cast<Object*>(const_cast<void*>(object)); }

void run_exit_block(void* block) {
    invoke_block(block);
    block_release(block);
}
int atexit_b(void* block) { return block != nullptr ? __cxa_atexit(run_exit_block, block_copy(block), nullptr) : -1; }

}  // namespace

bool is_dispatch_object(const void* object) {
    if (object == nullptr || (reinterpret_cast<std::uintptr_t>(object) & 7) != 0) return false;
    const Class* isa = *static_cast<const Class* const*>(object);
    return isa == &kQueueClass || isa == &kGroupClass || isa == &kSemaphoreClass || isa == &kDataClass ||
           isa == &kSourceClass;
}

void retain_object(const void* object) { retain(as_object(object)); }
void release_object(const void* object) { release(as_object(object)); }

void queue_async_f(const void* queue, void* context, void (*function)(void*)) {
    async_f(static_cast<Queue*>(const_cast<void*>(queue)), context, function);
}
void queue_after_f(const void* queue, std::chrono::milliseconds delay, void* context, void (*function)(void*)) {
    after_f(dispatch_time(kTimeNow, std::chrono::nanoseconds(delay).count()),
            static_cast<Queue*>(const_cast<void*>(queue)), context, function);
}

std::span<const std::byte> data_bytes(const void* data) {
    const auto* d = static_cast<const Data*>(data);
    return {d->bytes, d->size};
}

const void* main_queue_object() { return &main_queue.value; }

void set_main_queue_wakeup(MainQueueWakeup wakeup, void* context) {
    std::lock_guard lock(main_queue.value.mutex);
    main_wakeup().function = wakeup;
    main_wakeup().context = context;
}

bool drain_main_queue(std::chrono::milliseconds wait) {
    Queue& queue = main_queue.value;
    WorkList batch;
    {
        std::unique_lock lock(queue.mutex);
        main_wakeup().ready.wait_for(lock, wait, [&] { return !queue.items.empty(); });
        batch = std::exchange(queue.items, {});
    }
    if (batch.empty()) return false;
    graphics::pacing::Sample(
        graphics::pacing::Stat::kMainQueueLatency,
        static_cast<std::int64_t>(graphics::pacing::Now() - g_main_posted_ns.load(std::memory_order_relaxed)));
    while (Work* work = batch.pop()) execute(work);
    return true;
}

void register_dispatch(loader::HostLibrary& library) {
    define(library, "__dispatch_main_q", &main_queue.value);
    define(library, "_dispatch_get_global_queue", &get_global_queue);
    define(library, "_dispatch_queue_create", &queue_create);
    define(library, "_dispatch_queue_create_with_target$V2", &queue_create_with_target);
    define(library, "_dispatch_queue_get_label", &queue_get_label);
    define(library, "_dispatch_async", &async);
    define(library, "_dispatch_async_f", &async_f);
    define(library, "_dispatch_sync", &sync_block);
    define(library, "_dispatch_sync_f", &sync_f);
    define(library, "_dispatch_after", &after);
    define(library, "_dispatch_after_f", &after_f);
    define(library, "_dispatch_time", &dispatch_time);
    define(library, "_dispatch_group_create", &group_create);
    define(library, "_dispatch_group_enter", &group_enter);
    define(library, "_dispatch_group_leave", &group_leave);
    define(library, "_dispatch_group_notify", &group_notify);
    define(library, "_dispatch_semaphore_create", &semaphore_create);
    define(library, "_dispatch_semaphore_signal", &semaphore_signal);
    define(library, "_dispatch_semaphore_wait", &semaphore_wait);
    define(library, "_dispatch_once", &once);
    define(library, "_dispatch_once_f", &once_f);
    define(library, "_dispatch_set_context", &set_context);
    define(library, "_dispatch_set_finalizer_f", &set_finalizer_f);
    define(library, "_dispatch_release", &dispatch_release);
    define(library, "_dispatch_data_create", &data_create);
    define(library, "__dispatch_source_type_proc", &proc_type);
    define(library, "__dispatch_source_type_data_add", &data_add_type);
    define(library, "_dispatch_source_create", &source_create);
    define(library, "_dispatch_source_set_event_handler", &source_set_event_handler);
    define(library, "_dispatch_source_cancel", &source_cancel);
    define(library, "_dispatch_source_merge_data", &source_merge_data);
    define(library, "_dispatch_source_get_data", &source_get_data);
    define(library, "_atexit_b", &atexit_b);
    define(library, "_dispatch_resume", &resume);
}

}  // namespace nightcap::darwin
