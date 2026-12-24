// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <span>

namespace nightcap::darwin {

// For host code handed Darwin blocks (libobjc's objc_retainBlock). Global
// blocks are returned as they are; both accept null.
void* block_copy(const void* block);
void block_release(const void* block);
// True when the object's isa is one of the three block classes.
bool is_block_object(const void* object);
void* make_host_block(void* invoke, void* context, void (*free_context)(void* context));
void* host_block_context(const void* block);

// For BLOCK_FIELD_IS_OBJECT captures. The default retains dispatch objects
// and ignores the rest; libobjc's replacements must handle dispatch objects.
using BlockObjectHook = void (*)(const void* object);
void set_block_object_hooks(BlockObjectHook retain, BlockObjectHook release);

// Dispatch objects (queues, groups, semaphores, data) start with an isa
// word, as on Darwin, and ARC code retains them through objc_retain.
// is_dispatch_object tells libobjc which pointers to route here; it reads
// the first word only of an aligned, untagged pointer.
bool is_dispatch_object(const void* object);
void retain_object(const void* object);
void release_object(const void* object);

// dispatch_async_f for host code; `queue` must be a live dispatch queue.
void queue_async_f(const void* queue, void* context, void (*function)(void*));
// dispatch_after_f, likewise.
void queue_after_f(const void* queue, std::chrono::milliseconds delay, void* context, void (*function)(void*));

const void* main_queue_object();

std::span<const std::byte> data_bytes(const void* data);

// The main queue (_dispatch_main_q). Mach-O code submits to it from any
// thread; only the host's main thread runs its items, by calling
// drain_main_queue. On Darwin the main run loop services the main queue on
// each turn; Nightcap's CoreFoundation run loop must do the same.
//
// The wakeup runs on the submitting thread each time the main queue goes
// from empty to non-empty (an async, a sync, a timer firing). It must not
// block or call into dispatch; writing an eventfd the run loop polls is the
// intended use. Pass null to remove it.
using MainQueueWakeup = void (*)(void* context);
void set_main_queue_wakeup(MainQueueWakeup wakeup, void* context);

// Waits up to `wait` for the first item; items queued during the drain wait
// for the next call. Main thread only.
bool drain_main_queue(std::chrono::milliseconds wait);

}
