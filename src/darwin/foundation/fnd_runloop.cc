// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Run loops, sources and timers. The system's modes all behave as the common
// mode, whose turns also drain the main dispatch queue on the main loop. A run
// in any other mode is private: it services only the sources and timers added
// for that mode, as on macOS. Observers ignore modes.

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fnd_string.h"
#include "nightcap/darwin/coregraphics.h"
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
    Id loop = nullptr;  // the loop it was last added to, not retained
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

// A waitUntilDone: caller on another thread blocks on this until the main loop has run the request.
struct Waiter {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
};

struct TimerState {
    double fire_at = 0;
    double interval = 0;
    bool repeats = false;
    bool valid = true;
    bool perform = false;  // a performSelector request: the selector gets user_info, not the timer
    std::shared_ptr<Waiter> waiter;
    Id target = nullptr;
    Sel selector = nullptr;
    Id user_info = nullptr;
    const void* block = nullptr;
    int wake = -1;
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

struct ObserverContext {
    std::int64_t version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* copy_description;
};

struct ObserverState {
    std::uint64_t activities = 0;
    bool repeats = false;
    std::int64_t order = 0;
    void (*callout)(Id observer, std::uint64_t activity, void* info) = nullptr;
    ObserverContext context{};
    std::atomic<bool> valid{true};
};

ObserverState& observer_of(Id self) { return *state<ObserverState>(self); }

void observer_dealloc(Id self, Sel) {
    if (auto* o = state<ObserverState>(self)) {
        if (o->context.release != nullptr) o->context.release(o->context.info);
        delete o;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

enum Activity : std::uint64_t {
    kEntry = 1,
    kBeforeTimers = 2,
    kBeforeSources = 4,
    kBeforeWaiting = 32,
    kAfterWaiting = 64,
    kExit = 128,
};

// Once set, a hook stays: only Studio's imports set them.
enum Hook : std::uint32_t {
    kHasObservers = 1,
    kTracksWaiting = 2,
};

// ---- Loops.

struct LoopState {
    int wake = -1;
    bool is_main = false;
    std::atomic<bool> stop{false};
    std::atomic<bool> waiting{false};
    std::atomic<int> observer_count{0};
    std::atomic<std::uint32_t> hooks{0};
    std::mutex lock;
    std::vector<Id> sources;
    std::vector<std::pair<std::string, Id>> source_modes;     // sources by common mode, not retained
    std::vector<std::pair<std::string, Id>> private_sources;  // by mode
    std::vector<std::string> added_common_modes;
    std::vector<Id> timers;
    std::vector<std::pair<std::string, Id>> private_timers;  // by mode
    std::vector<Id> observers;
    // Released only at the start of a turn: a turn in progress may still call them.
    std::vector<Id> retired;
    int depth = 0;  // runs in progress, nested on the loop's own thread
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
        for (const auto& [mode, s] : l->private_sources) objc::release(s);
        for (Id t : l->timers) objc::release(t);
        for (const auto& [mode, t] : l->private_timers) objc::release(t);
        for (Id o : l->observers) objc::release(o);
        for (Id s : l->retired) objc::release(s);
        if (l->wake >= 0) close(l->wake);
        delete l;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// afterDelay: requests not yet run, for cancelPreviousPerformRequestsWithTarget: on the same thread.
thread_local std::vector<Id> t_performs;

void forget_perform(Id timer) {
    const auto it = std::find(t_performs.begin(), t_performs.end(), timer);
    if (it == t_performs.end()) return;
    t_performs.erase(it);
    objc::release(timer);
}

void fire_timer(Id timer) {
    TimerState& t = timer_of(timer);
    if (!t.valid) return;
    if (t.perform) forget_perform(timer);
    if (t.repeats) {
        t.fire_at = std::max(t.fire_at + t.interval, now_seconds());
    } else {
        t.valid = false;
    }
    if (t.block != nullptr)
        call_block<void>(t.block, timer);
    else if (t.target != nullptr && t.selector != nullptr)
        objc::send<void>(t.target, t.selector, t.perform ? t.user_info : timer);
    if (t.waiter != nullptr) {
        const std::lock_guard guard(t.waiter->mutex);
        t.waiter->done = true;
        t.waiter->cv.notify_all();
    }
    if (!t.valid) timer_release_refs(t);
}

// With no observers this is one relaxed load, so the main loop pays nothing.
void notify(LoopState& l, std::uint64_t activity) {
    if (l.observer_count.load(std::memory_order_relaxed) == 0) return;
    std::vector<Id> observers;
    {
        const std::lock_guard guard(l.lock);
        observers = l.observers;
        for (Id o : observers) objc::retain(o);
    }
    for (Id observer : observers) {
        ObserverState& o = observer_of(observer);
        if ((o.activities & activity) == 0 || !o.valid.load(std::memory_order_acquire)) continue;
        if (!o.repeats) o.valid.store(false, std::memory_order_release);
        o.callout(observer, activity, o.context.info);
    }
    std::vector<Id> dropped;
    {
        const std::lock_guard guard(l.lock);
        std::erase_if(l.observers, [&](Id o) {
            if (observer_of(o).valid.load(std::memory_order_acquire)) return false;
            dropped.push_back(o);
            return true;
        });
        l.observer_count.store(static_cast<int>(l.observers.size()), std::memory_order_relaxed);
    }
    for (Id o : observers) objc::release(o);
    for (Id o : dropped) objc::release(o);
}

// The mode's name when it is private, else empty. Takes the loop's lock.
std::string private_mode(LoopState& l, Id mode) {
    if (mode == nullptr) return {};
    std::string name = utf8_of(mode);
    for (const char* common :
         {"kCFRunLoopDefaultMode", "kCFRunLoopCommonModes", "NSEventTrackingRunLoopMode", "NSModalPanelRunLoopMode"}) {
        if (name == common) return {};
    }
    const std::lock_guard guard(l.lock);
    const auto& added = l.added_common_modes;
    if (std::find(added.begin(), added.end(), name) != added.end()) return {};
    return name;
}

void source_removed(Id loop, Id source, Id mode) {
    SourceState& s = source_of(source);
    if (s.context.cancel != nullptr) s.context.cancel(s.context.info, loop, mode);
}

std::string common_mode(Id mode) { return mode != nullptr ? utf8_of(mode) : "kCFRunLoopDefaultMode"; }

// Takes the source out of one common mode, or of all of them. It leaves the loop with its last one.
void remove_common_source(Id loop, Id source, const std::string* mode) {
    LoopState& l = loop_of(loop);
    {
        const std::lock_guard guard(l.lock);
        const auto it = std::find(l.sources.begin(), l.sources.end(), source);
        if (it == l.sources.end()) return;
        auto& modes = l.source_modes;
        const auto is_source = [source](const auto& entry) { return entry.second == source; };
        if (mode == nullptr) {
            std::erase_if(modes, is_source);
        } else {
            auto left = std::find(modes.begin(), modes.end(), std::pair{*mode, source});
            // The common modes run together, so one name stands for another.
            if (left == modes.end()) left = std::find_if(modes.begin(), modes.end(), is_source);
            if (left != modes.end()) modes.erase(left);
            if (std::any_of(modes.begin(), modes.end(), is_source)) return;
        }
        l.sources.erase(it);
        l.retired.push_back(source);
    }
    source_removed(loop, source, constant_string("kCFRunLoopDefaultMode"));
}

}  // namespace

void runloop_add_common_mode(Id loop, Id mode) {
    LoopState& l = loop_of(loop);
    std::string name = private_mode(l, mode);
    if (name.empty()) return;
    std::vector<Id> listed_sources;
    {
        const std::lock_guard guard(l.lock);
        std::erase_if(l.private_sources, [&](const auto& entry) {
            if (entry.first != name) return false;
            const bool listed = std::find(l.sources.begin(), l.sources.end(), entry.second) != l.sources.end();
            (listed ? listed_sources : l.sources).push_back(entry.second);
            l.source_modes.push_back(entry);
            return true;
        });
        std::vector<Id> already;
        std::erase_if(l.private_timers, [&](const auto& entry) {
            if (entry.first != name) return false;
            const bool listed = std::find(l.timers.begin(), l.timers.end(), entry.second) != l.timers.end();
            (listed ? already : l.timers).push_back(entry.second);
            return true;
        });
        for (Id timer : already) objc::release(timer);  // the common list holds its own reference
        l.added_common_modes.push_back(std::move(name));
    }
    for (Id source : listed_sources) {
        source_removed(loop, source, mode);
        objc::release(source);
    }
}

void runloop_add_source(Id loop, Id source, Id mode) {
    LoopState& l = loop_of(loop);
    std::string name = private_mode(l, mode);
    const bool common = name.empty();
    std::pair entry{common ? common_mode(mode) : std::move(name), source};
    SourceState& s = source_of(source);
    s.loop = loop;
    {
        const std::lock_guard guard(l.lock);
        // The Player's sources are listed once per add, whatever the mode.
        if (host_displays()) {
            const auto& modes = common ? l.source_modes : l.private_sources;
            if (std::find(modes.begin(), modes.end(), entry) != modes.end()) return;
            if (common) {
                l.source_modes.push_back(std::move(entry));
                if (std::find(l.sources.begin(), l.sources.end(), source) != l.sources.end()) return;
            }
        }
        if (common)
            l.sources.push_back(source);
        else
            l.private_sources.push_back(std::move(entry));
        objc::retain(source);
    }
    if (s.context.schedule != nullptr)
        s.context.schedule(s.context.info, loop, common ? constant_string("kCFRunLoopDefaultMode") : mode);
    wake_fd(l.wake);
}

void runloop_remove_source(Id loop, Id source, Id mode) {
    LoopState& l = loop_of(loop);
    const std::string name = private_mode(l, mode);
    if (name.empty()) {
        const std::string common = common_mode(mode);
        return remove_common_source(loop, source, &common);
    }
    {
        const std::lock_guard guard(l.lock);
        const auto it = std::find(l.private_sources.begin(), l.private_sources.end(), std::pair{name, source});
        if (it == l.private_sources.end()) return;
        l.private_sources.erase(it);
    }
    source_removed(loop, source, mode);
    objc::release(source);
}

void runloop_source_invalidate(Id source) {
    SourceState& s = source_of(source);
    s.valid = false;
    const Id loop = std::exchange(s.loop, nullptr);
    if (loop == nullptr) return;
    LoopState& l = loop_of(loop);
    std::vector<std::string> modes;
    {
        const std::lock_guard guard(l.lock);
        std::erase_if(l.private_sources, [&](const auto& entry) {
            if (entry.second != source) return false;
            modes.push_back(entry.first);
            return true;
        });
    }
    remove_common_source(loop, source, nullptr);
    for (const std::string& mode : modes) {
        source_removed(loop, source, string_utf8(mode));
        objc::release(source);
    }
}

bool runloop_source_is_valid(Id source) { return source_of(source).valid; }

Id runloop_observer_create(std::uint64_t activities, bool repeats, std::int64_t order, void* callout,
                           const void* context) {
    Id self = make_instance(objc::class_named("__NSCFRunLoopObserver"));
    auto* o = new ObserverState;
    o->activities = activities;
    o->repeats = repeats;
    o->order = order;
    o->callout = reinterpret_cast<decltype(o->callout)>(callout);
    if (context != nullptr) o->context = *static_cast<const ObserverContext*>(context);
    if (o->context.retain != nullptr) o->context.info = const_cast<void*>(o->context.retain(o->context.info));
    state_slot(self) = o;
    return self;
}

void runloop_add_observer(Id loop, Id observer) {
    ObserverState& o = observer_of(observer);
    if (!o.valid.load(std::memory_order_acquire)) return;
    LoopState& l = loop_of(loop);
    const std::lock_guard guard(l.lock);
    if (std::find(l.observers.begin(), l.observers.end(), observer) != l.observers.end()) return;
    const auto at = std::upper_bound(l.observers.begin(), l.observers.end(), o.order,
                                     [](std::int64_t order, Id other) { return order < observer_of(other).order; });
    l.observers.insert(at, objc::retain(observer));
    l.observer_count.store(static_cast<int>(l.observers.size()), std::memory_order_relaxed);
    l.hooks.fetch_or(kHasObservers, std::memory_order_relaxed);
    if (l.wake >= 0) {
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = write(l.wake, &one, sizeof one);
    }
}

bool runloop_contains_observer(Id loop, Id observer) {
    LoopState& l = loop_of(loop);
    const std::lock_guard guard(l.lock);
    return observer_of(observer).valid.load(std::memory_order_acquire) &&
           std::find(l.observers.begin(), l.observers.end(), observer) != l.observers.end();
}

void runloop_observer_invalidate(Id observer) { observer_of(observer).valid.store(false, std::memory_order_release); }

// The flag is kept only once someone asks, so the first answer is false.
bool runloop_is_waiting(Id loop) {
    LoopState& l = loop_of(loop);
    l.hooks.fetch_or(kTracksWaiting, std::memory_order_relaxed);
    return l.waiting.load(std::memory_order_relaxed);
}

Id runloop_timer_create(double fire_in, double interval, const void* block) {
    Id timer = timer_make(objc::class_named("NSTimer"), interval, nullptr, nullptr, nullptr, interval > 0, block);
    timer_of(timer).fire_at = now_seconds() + fire_in;
    return timer;
}

void runloop_add_timer(Id loop, Id timer, Id mode) {
    LoopState& l = loop_of(loop);
    std::pair entry{private_mode(l, mode), timer};
    {
        const std::lock_guard guard(l.lock);
        if (entry.first.empty()) {
            if (std::find(l.timers.begin(), l.timers.end(), timer) != l.timers.end()) return;
            l.timers.push_back(objc::retain(timer));
        } else {
            auto& timers = l.private_timers;
            if (std::find(timers.begin(), timers.end(), entry) != timers.end()) return;
            objc::retain(timer);
            timers.push_back(std::move(entry));
        }
    }
    timer_of(timer).wake = l.wake;
    wake_fd(l.wake);
}

void runloop_timer_set_next(Id timer, double fire_in) {
    TimerState& t = timer_of(timer);
    if (!t.valid) return;
    t.fire_at = now_seconds() + fire_in;
    if (t.wake >= 0) wake_fd(t.wake);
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
    LoopState& l = loop_of(loop);
    const bool hooked = l.hooks.load(std::memory_order_relaxed) != 0;
    if (hooked) {
        notify(l, kBeforeWaiting);
        l.waiting.store(true, std::memory_order_relaxed);
    }
    const auto ns = static_cast<long>(seconds * 1e9);
    const timespec timeout{ns / 1'000'000'000, ns % 1'000'000'000};
    pollfd fd{l.wake, POLLIN, 0};
    const bool woken = ppoll(&fd, 1, &timeout, nullptr) > 0;
    if (hooked) {
        l.waiting.store(false, std::memory_order_relaxed);
        notify(l, kAfterWaiting);
    }
    return woken;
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

namespace {

// Hooked adds the observer callouts, the waiting flag and the retired drain;
// a loop without hooks, like the Player's, runs only the plain turns.
template <bool kHooked>
int run_turns(LoopState& l, double deadline, bool return_after_source) {
    const auto leave = [&l](int result) {
        if constexpr (kHooked) notify(l, kExit);
        return result;
    };
    for (;;) {
        if (l.is_main) {
            std::uint64_t woken;
            [[maybe_unused]] const ssize_t cleared = read(l.wake, &woken, sizeof woken);
        }
        void* pool = objc::pool_push();
        bool handled = false;
        std::vector<Id> timers, sources, retired;
        {
            const std::lock_guard guard(l.lock);
            // Only the outermost run frees: an outer turn still holds unretained timers and sources.
            const bool outermost = l.depth <= 1;
            if (outermost) {
                std::erase_if(l.timers, [](Id t) {
                    if (timer_of(t).valid) return false;
                    objc::release(t);
                    return true;
                });
            }
            timers = l.timers;
            sources = l.sources;
            if (outermost && !l.retired.empty()) retired.swap(l.retired);
            if constexpr (kHooked) {
                // A nested run can drain a source this turn has yet to reach.
                for (Id source : sources) objc::retain(source);
            }
        }
        for (Id source : retired) objc::release(source);
        if constexpr (kHooked) {
            notify(l, kBeforeTimers);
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
        if constexpr (kHooked) notify(l, kBeforeSources);
        for (Id source : sources) {
            SourceState& s = source_of(source);
            if (s.valid && s.signaled.exchange(false) && s.context.perform != nullptr) {
                const std::uint64_t start = l.is_main ? graphics::pacing::Now() : 0;
                s.context.perform(s.context.info);
                if (l.is_main) graphics::pacing::MainItem("run loop source", start, graphics::pacing::Now());
                handled = true;
            }
        }
        if constexpr (kHooked) {
            for (Id source : sources) objc::release(source);
        }
        if (l.is_main) {
            const graphics::pacing::MainScope scope("main dispatch queue");
            if (drain_main_queue(std::chrono::milliseconds(0))) handled = true;
        }
        objc::pool_pop(pool);
        if (handled && return_after_source) return leave(4);
        if (l.stop) return leave(2);
        if (now_seconds() >= deadline) return leave(3);
        if (!l.is_main && timers.empty() && sources.empty()) return leave(1);

        double wait = deadline - now_seconds();
        for (Id timer : timers) {
            if (timer_of(timer).valid) wait = std::min(wait, timer_of(timer).fire_at - now_seconds());
        }
        pollfd fd{l.wake, POLLIN, 0};
        if constexpr (kHooked) {
            if (wait > 0) notify(l, kBeforeWaiting);
            l.waiting.store(true, std::memory_order_relaxed);
        }
        poll(&fd, 1, wait <= 0 ? 0 : static_cast<int>(std::min(wait * 1000 + 1, 2e9)));
        if constexpr (kHooked) {
            l.waiting.store(false, std::memory_order_relaxed);
            if (wait > 0) notify(l, kAfterWaiting);
        }
        std::uint64_t drained;
        [[maybe_unused]] const ssize_t got = read(l.wake, &drained, sizeof drained);
        // An observer added from another thread wakes the loop; it joins from the next turn.
        if constexpr (!kHooked) {
            if (l.hooks.load(std::memory_order_relaxed) != 0) {
                notify(l, kEntry);
                return run_turns<true>(l, deadline, return_after_source);
            }
        }
    }
}

// Code polls its own mode from deep inside a frame, so nothing of the common mode may run here.
int run_private(LoopState& l, const std::string& mode, double deadline, bool return_after_source) {
    const bool outer_stop = l.stop.exchange(false);
    bool drained = false;
    const auto leave = [&](int result) {
        l.stop = outer_stop;
        // The wake may have been meant for the common mode.
        if (drained) wake_fd(l.wake);
        return result;
    };
    for (;;) {
        std::vector<Id> sources, timers, dropped;
        {
            const std::lock_guard guard(l.lock);
            for (const auto& [name, source] : l.private_sources) {
                if (name == mode) sources.push_back(objc::retain(source));
            }
            std::erase_if(l.private_timers, [&](const auto& entry) {
                if (entry.first != mode) return false;
                const bool valid = timer_of(entry.second).valid;
                if (valid) objc::retain(entry.second);
                (valid ? timers : dropped).push_back(entry.second);
                return !valid;
            });
        }
        for (Id timer : dropped) objc::release(timer);
        if (sources.empty() && timers.empty()) return leave(1);
        void* pool = objc::pool_push();
        bool handled = false;
        const double now = now_seconds();
        double next = deadline;
        for (Id timer : timers) {
            if (timer_of(timer).valid && timer_of(timer).fire_at <= now) fire_timer(timer);
        }
        for (Id source : sources) {
            SourceState& s = source_of(source);
            if (s.valid && s.signaled.exchange(false) && s.context.perform != nullptr) {
                s.context.perform(s.context.info);
                handled = true;
            }
            objc::release(source);
        }
        for (Id timer : timers) {
            // One that just ended is dropped by the next turn, which may find the mode empty.
            next = std::min(next, timer_of(timer).valid ? timer_of(timer).fire_at : now);
            objc::release(timer);
        }
        objc::pool_pop(pool);
        if (handled && return_after_source) return leave(4);
        if (l.stop) return leave(2);
        if (now_seconds() >= deadline) return leave(3);
        const double wait = std::max(next - now_seconds(), 0.0);
        pollfd fd{l.wake, POLLIN, 0};
        poll(&fd, 1, wait <= 0 ? 0 : static_cast<int>(std::min(wait * 1000 + 1, 2e9)));
        std::uint64_t count;
        if (read(l.wake, &count, sizeof count) > 0) drained = true;
    }
}

}  // namespace

// Returns kCFRunLoopRunFinished 1, Stopped 2, TimedOut 3 or HandledSource 4.
int runloop_run(Id loop, double seconds, bool return_after_source, Id mode) {
    LoopState& l = loop_of(loop);
    const double deadline = now_seconds() + seconds;
    if (const std::string name = private_mode(l, mode); !name.empty())
        return run_private(l, name, deadline, return_after_source);
    l.stop = false;
    struct Nest {
        int& depth;
        explicit Nest(int& d) : depth(++d) {}
        ~Nest() { --depth; }
    } nest(l.depth);
    if (l.hooks.load(std::memory_order_relaxed) == 0) return run_turns<false>(l, deadline, return_after_source);
    notify(l, kEntry);
    return run_turns<true>(l, deadline, return_after_source);
}

namespace {

// ---- NSRunLoop and NSTimer methods.

Id loop_current(Class, Sel) { return current_loop(); }
Id loop_main(Class, Sel) { return main_loop(); }
Id loop_self(Id self, Sel) { return self; }
void loop_add_timer(Id self, Sel, Id timer, Id mode) { runloop_add_timer(self, timer, mode); }
void loop_add_port(Id, Sel, Id, Id) {}
double seconds_until(Id date) { return date == nullptr ? 1e9 : msg<double>(date, "timeIntervalSinceNow"); }
bool loop_run_mode(Id self, Sel, Id mode, Id date) {
    return runloop_run(self, std::max(0.0, seconds_until(date)), true, mode) == 4;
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

// ---- NSObject's run loop perform requests. Modes are ignored: every mode is the common mode here.

Id perform_request(Id target, Sel selector, Id argument, double delay) {
    Id timer = timer_make(objc::class_named("NSTimer"), delay, target, selector, argument, false, nullptr);
    timer_of(timer).perform = true;
    timer_of(timer).fire_at = now_seconds() + std::max(0.0, delay);
    return timer;
}

void perform_after_delay(Id self, Sel, Sel selector, Id argument, double delay) {
    Id timer = perform_request(self, selector, argument, delay);
    t_performs.push_back(objc::retain(timer));
    runloop_add_timer(current_loop(), timer);
    objc::release(timer);
}
void perform_after_delay_modes(Id self, Sel sel, Sel selector, Id argument, double delay, Id) {
    perform_after_delay(self, sel, selector, argument, delay);
}

void cancel_performs(Id target, Sel selector, Id argument, bool any) {
    std::vector<Id> matched;
    for (Id timer : t_performs) {
        const TimerState& t = timer_of(timer);
        if (t.target != target) continue;
        if (!any && t.selector != selector) continue;
        if (!any && t.user_info != argument &&
            (t.user_info == nullptr || argument == nullptr || !msg<bool>(t.user_info, "isEqual:", argument))) {
            continue;
        }
        matched.push_back(timer);
    }
    for (Id timer : matched) {
        TimerState& t = timer_of(timer);
        t.valid = false;
        timer_release_refs(t);
        forget_perform(timer);
    }
}
void cancel_target(Class, Sel, Id target) { cancel_performs(target, nullptr, nullptr, true); }
void cancel_request(Class, Sel, Id target, Sel selector, Id argument) {
    cancel_performs(target, selector, argument, false);
}

// On the main thread a waiting request runs at once, as on macOS.
void perform_on_main(Id self, Sel, Sel selector, Id argument, bool wait) {
    if (wait && std::this_thread::get_id() == g_main_thread) {
        objc::send<void>(self, selector, argument);
        return;
    }
    Id timer = perform_request(self, selector, argument, 0);
    std::shared_ptr<Waiter> waiter = wait ? std::make_shared<Waiter>() : nullptr;
    timer_of(timer).waiter = waiter;
    runloop_add_timer(main_loop(), timer);
    objc::release(timer);
    if (waiter == nullptr) return;
    std::unique_lock lock(waiter->mutex);
    waiter->cv.wait(lock, [&] { return waiter->done; });
}
void perform_on_main_modes(Id self, Sel sel, Sel selector, Id argument, bool wait, Id) {
    perform_on_main(self, sel, selector, argument, wait);
}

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
    const auto add = [](Class cls, const char* name, auto fn, const char* types) {
        objc::class_add_method(cls, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
    };
    add(root, "performSelector:withObject:afterDelay:", perform_after_delay, "v40@0:8:16@24d32");
    add(root, "performSelector:withObject:afterDelay:inModes:", perform_after_delay_modes, "v48@0:8:16@24d32@40");
    add(root, "performSelectorOnMainThread:withObject:waitUntilDone:", perform_on_main, "v36@0:8:16@24c32");
    add(root, "performSelectorOnMainThread:withObject:waitUntilDone:modes:", perform_on_main_modes,
        "v44@0:8:16@24c32@36");
    add(root->isa, "cancelPreviousPerformRequestsWithTarget:", cancel_target, "v24@0:8@16");
    add(root->isa, "cancelPreviousPerformRequestsWithTarget:selector:object:", cancel_request, "v40@0:8@16:24@32");
    Builder("__NSCFRunLoopSource", root).ivar("_impl").method("dealloc", source_dealloc).finish();
    Builder("__NSCFRunLoopObserver", root).ivar("_impl").method("dealloc", observer_dealloc).finish();
}

}  // namespace nightcap::darwin::fnd
