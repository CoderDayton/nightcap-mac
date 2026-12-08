// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Run loops, sources and timers. Every mode behaves as the common mode: a
// loop services all its sources and timers whatever mode it runs in. The main
// loop also drains the main dispatch queue on each turn, as on macOS.

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#include "fnd_string.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/graphics/pacing.h"

namespace nightcap::darwin::fnd {

namespace {

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct SourceContext {
    std::int64_t version;
    void* info;
    void* (*retain)(const void*);
    void (*release)(const void*);
    void* copy_description;
    void* equal;
    void* hash;
    void (*schedule)(void*, Id, Id);
    void (*cancel)(void*, Id, Id);
    void (*perform)(void*);
};

struct SourceState {
    SourceContext context{};
    std::int64_t order = 0;
    std::atomic<bool> signaled{false};
    bool valid = true;
};

SourceState& source_of(Id self) { return *state<SourceState>(self); }

void source_dealloc(Id self, Sel) {
    if (auto* s = state<SourceState>(self)) {
        if (s->context.release != nullptr) s->context.release(s->context.info);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct TimerState {
    double fire_at = 0;
    double interval = 0;
    bool repeats = false;
    bool valid = true;
    Id target = nullptr;
    Sel selector = nullptr;
    Id user_info = nullptr;
    const void* block = nullptr;
};

TimerState& timer_of(Id self) { return *state<TimerState>(self); }

Id timer_make(Class cls, double interval, Id target, Sel selector, Id user_info, bool repeats, const void* block) {
    Id self = make_instance(cls);
    auto* t = new TimerState;
    t->interval = interval < 0.0001 ? 0.0001 : interval;
    t->fire_at = now_seconds() + interval;
    t->repeats = repeats;
    t->target = objc::retain(target);
    t->selector = selector;
    t->user_info = objc::retain(user_info);
    t->block = block != nullptr ? block_copy(block) : nullptr;
    state_slot(self) = t;
    return self;
}

void timer_release_refs(TimerState& t) {
    if (t.target != nullptr) objc::release(t.target);
    if (t.user_info != nullptr) objc::release(t.user_info);
    if (t.block != nullptr) block_release(t.block);
    t.target = t.user_info = nullptr;
    t.block = nullptr;
}

void timer_dealloc(Id self, Sel) {
    if (auto* t = state<TimerState>(self)) {
        timer_release_refs(*t);
        delete t;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- Loops.

struct LoopState {
    int wake = -1;
    bool is_main = false;
    std::atomic<bool> stop{false};
    std::mutex lock;
    std::vector<Id> sources;
    std::vector<Id> timers;
};

LoopState& loop_of(Id self) { return *state<LoopState>(self); }

Id loop_make(bool is_main) {
    Id self = make_instance(objc::class_named("NSRunLoop"));
    auto* loop = new LoopState;
    loop->wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    loop->is_main = is_main;
    state_slot(self) = loop;
    return self;
}

void (*g_wake_hook)() = nullptr;

void wake_fd(int fd) {
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t written = write(fd, &one, sizeof one);
    if (g_wake_hook != nullptr) g_wake_hook();
}

void main_queue_wakeup(void* context) { wake_fd(static_cast<int>(reinterpret_cast<std::intptr_t>(context))); }

std::thread::id g_main_thread = std::this_thread::get_id();

Id main_loop() {
    static Id loop = [] {
        Id created = objc::retain(loop_make(true));
        set_main_queue_wakeup(&main_queue_wakeup,
                              reinterpret_cast<void*>(static_cast<std::intptr_t>(loop_of(created).wake)));
        return created;
    }();
    return loop;
}

Id current_loop() {
    if (std::this_thread::get_id() == g_main_thread) return main_loop();
    thread_local Id loop = objc::retain(loop_make(false));
    return loop;
}

void loop_dealloc(Id self, Sel) {
    if (auto* l = state<LoopState>(self)) {
        for (Id s : l->sources) objc::release(s);
        for (Id t : l->timers) objc::release(t);
        if (l->wake >= 0) close(l->wake);
        delete l;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void fire_timer(Id timer) {
    TimerState& t = timer_of(timer);
    if (!t.valid) return;
    if (t.repeats) {
        t.fire_at = std::max(t.fire_at + t.interval, now_seconds());
    } else {
        t.valid = false;
    }
    if (t.block != nullptr)
        call_block<void>(t.block, timer);
    else if (t.target != nullptr && t.selector != nullptr)
        objc::send<void>(t.target, t.selector, timer);
    if (!t.valid) timer_release_refs(t);
}

}  // namespace

void runloop_add_source(Id loop, Id source) {
    LoopState& l = loop_of(loop);
    {
        const std::lock_guard guard(l.lock);
        l.sources.push_back(objc::retain(source));
    }
    SourceState& s = source_of(source);
    if (s.context.schedule != nullptr)
        s.context.schedule(s.context.info, loop, constant_string("kCFRunLoopDefaultMode"));
    wake_fd(l.wake);
}

void runloop_signal_source(Id source) { source_of(source).signaled = true; }

void runloop_wake(Id loop) { wake_fd(loop_of(loop).wake); }

void runloop_stop(Id loop) {
    loop_of(loop).stop = true;
    wake_fd(loop_of(loop).wake);
}

void set_wake_hook(void (*hook)()) { g_wake_hook = hook; }

double runloop_next_wait(Id loop) {
    LoopState& l = loop_of(loop);
    double wait = 1e9;
    const std::lock_guard guard(l.lock);
    for (Id timer : l.timers) {
        if (timer_of(timer).valid) wait = std::min(wait, timer_of(timer).fire_at - now_seconds());
    }
    return std::max(wait, 0.0);
}

bool runloop_wait(Id loop, double seconds) {
    if (seconds <= 0) return false;
    const auto ns = static_cast<long>(seconds * 1e9);
    const timespec timeout{ns / 1'000'000'000, ns % 1'000'000'000};
    pollfd fd{loop_of(loop).wake, POLLIN, 0};
    return ppoll(&fd, 1, &timeout, nullptr) > 0;
}

Id runloop_current() { return current_loop(); }
Id runloop_main() { return main_loop(); }

Id runloop_source_create(std::int64_t order, const void* context) {
    Id self = make_instance(objc::class_named("__NSCFRunLoopSource"));
    auto* s = new SourceState;
    if (context != nullptr) s->context = *static_cast<const SourceContext*>(context);
    s->order = order;
    if (s->context.retain != nullptr) s->context.info = s->context.retain(s->context.info);
    state_slot(self) = s;
    return self;
}

// Returns kCFRunLoopRunFinished 1, Stopped 2, TimedOut 3 or HandledSource 4.
int runloop_run(Id loop, double seconds, bool return_after_source) {
    LoopState& l = loop_of(loop);
    const double deadline = now_seconds() + seconds;
    l.stop = false;
    for (;;) {
        if (l.is_main) {
            std::uint64_t woken;
            [[maybe_unused]] const ssize_t cleared = read(l.wake, &woken, sizeof woken);
        }
        void* pool = objc::pool_push();
        bool handled = false;
        std::vector<Id> timers, sources;
        {
            const std::lock_guard guard(l.lock);
            std::erase_if(l.timers, [](Id t) {
                if (timer_of(t).valid) return false;
                objc::release(t);
                return true;
            });
            timers = l.timers;
            sources = l.sources;
        }
        const double now = now_seconds();
        for (Id timer : timers) {
            if (timer_of(timer).valid && timer_of(timer).fire_at <= now) {
                if (!l.is_main) {
                    fire_timer(timer);
                    continue;
                }
                const TimerState& t = timer_of(timer);
                graphics::pacing::Sample(graphics::pacing::Stat::kTimerLate,
                                         static_cast<std::int64_t>((now - t.fire_at) * 1e9));
                graphics::pacing::LateTimer(static_cast<std::uint64_t>(t.fire_at * 1e9), graphics::pacing::Now());
                const graphics::pacing::MainScope scope(t.block != nullptr      ? "timer block"
                                                        : t.selector != nullptr ? t.selector
                                                                                : "timer");
                fire_timer(timer);
            }
        }
        for (Id source : sources) {
            SourceState& s = source_of(source);
            if (s.valid && s.signaled.exchange(false) && s.context.perform != nullptr) {
                const std::uint64_t start = l.is_main ? graphics::pacing::Now() : 0;
                s.context.perform(s.context.info);
                if (l.is_main) graphics::pacing::MainItem("run loop source", start, graphics::pacing::Now());
                handled = true;
            }
        }
        if (l.is_main) {
            const graphics::pacing::MainScope scope("main dispatch queue");
            if (drain_main_queue(std::chrono::milliseconds(0))) handled = true;
        }
        objc::pool_pop(pool);
        if (handled && return_after_source) return 4;
        if (l.stop) return 2;
        if (now_seconds() >= deadline) return 3;
        if (!l.is_main && timers.empty() && sources.empty()) return 1;

        double wait = deadline - now_seconds();
        for (Id timer : timers) {
            if (timer_of(timer).valid) wait = std::min(wait, timer_of(timer).fire_at - now_seconds());
        }
        pollfd fd{l.wake, POLLIN, 0};
        poll(&fd, 1, wait <= 0 ? 0 : static_cast<int>(std::min(wait * 1000 + 1, 2e9)));
        std::uint64_t drained;
        [[maybe_unused]] const ssize_t got = read(l.wake, &drained, sizeof drained);
    }
}

namespace {

// ---- NSRunLoop and NSTimer methods.

Id loop_current(Class, Sel) { return current_loop(); }
Id loop_main(Class, Sel) { return main_loop(); }
Id loop_self(Id self, Sel) { return self; }
void loop_add_timer(Id self, Sel, Id timer, Id) {
    LoopState& l = loop_of(self);
    {
        const std::lock_guard guard(l.lock);
        l.timers.push_back(objc::retain(timer));
    }
    wake_fd(l.wake);
}
void loop_add_port(Id, Sel, Id, Id) {}
double seconds_until(Id date) { return date == nullptr ? 1e9 : msg<double>(date, "timeIntervalSinceNow"); }
bool loop_run_mode(Id self, Sel, Id, Id date) {
    return runloop_run(self, std::max(0.0, seconds_until(date)), true) == 4;
}
void loop_run_until(Id self, Sel, Id date) { runloop_run(self, std::max(0.0, seconds_until(date)), false); }
void loop_run(Id self, Sel) { runloop_run(self, 1e9, false); }

Id timer_scheduled(Class cls, Sel, double interval, Id target, Sel selector, Id info, bool repeats) {
    Id timer = keep(timer_make(cls, interval, target, selector, info, repeats, nullptr));
    loop_add_timer(current_loop(), nullptr, timer, nullptr);
    return timer;
}
Id timer_plain(Class cls, Sel, double interval, Id target, Sel selector, Id info, bool repeats) {
    return keep(timer_make(cls, interval, target, selector, info, repeats, nullptr));
}
Id timer_scheduled_block(Class cls, Sel, double interval, bool repeats, const void* block) {
    Id timer = keep(timer_make(cls, interval, nullptr, nullptr, nullptr, repeats, block));
    loop_add_timer(current_loop(), nullptr, timer, nullptr);
    return timer;
}
Id timer_plain_block(Class cls, Sel, double interval, bool repeats, const void* block) {
    return keep(timer_make(cls, interval, nullptr, nullptr, nullptr, repeats, block));
}
void timer_invalidate(Id self, Sel) {
    TimerState& t = timer_of(self);
    t.valid = false;
}
bool timer_is_valid(Id self, Sel) { return timer_of(self).valid; }
void timer_fire(Id self, Sel) { fire_timer(self); }
double timer_interval(Id self, Sel) { return timer_of(self).repeats ? timer_of(self).interval : 0; }
Id timer_user_info(Id self, Sel) { return timer_of(self).user_info; }
void timer_set_tolerance(Id, Sel, double) {}

}  // namespace

void define_runloop() {
    Class root = &objc::g_nsobject_class;
    Builder("NSRunLoop", root)
        .ivar("_impl")
        .cmethod("currentRunLoop", loop_current)
        .cmethod("mainRunLoop", loop_main)
        .method("getCFRunLoop", loop_self)
        .method("addTimer:forMode:", loop_add_timer)
        .method("addPort:forMode:", loop_add_port)
        .method("runMode:beforeDate:", loop_run_mode)
        .method("runUntilDate:", loop_run_until)
        .method("run", loop_run)
        .method("dealloc", loop_dealloc)
        .finish();
    Builder("NSTimer", root)
        .ivar("_impl")
        .cmethod("scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:", timer_scheduled)
        .cmethod("timerWithTimeInterval:target:selector:userInfo:repeats:", timer_plain)
        .cmethod("scheduledTimerWithTimeInterval:repeats:block:", timer_scheduled_block)
        .cmethod("timerWithTimeInterval:repeats:block:", timer_plain_block)
        .method("invalidate", timer_invalidate)
        .method("isValid", timer_is_valid)
        .method("fire", timer_fire)
        .method("timeInterval", timer_interval)
        .method("userInfo", timer_user_info)
        .method("setTolerance:", timer_set_tolerance)
        .method("dealloc", timer_dealloc)
        .finish();
    Builder("__NSCFRunLoopSource", root).ivar("_impl").method("dealloc", source_dealloc).finish();
}

}  // namespace nightcap::darwin::fnd
