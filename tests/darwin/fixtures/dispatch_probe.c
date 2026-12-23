// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach-O callers of the dispatch and Blocks calls. Blocks here are built by
// clang, so their layouts and copy helpers are the real ones.

typedef unsigned long size_t;
typedef unsigned long long dispatch_time_t;
typedef long dispatch_once_t;
typedef struct dispatch_queue_s* dispatch_queue_t;
typedef struct dispatch_group_s* dispatch_group_t;
typedef struct dispatch_semaphore_s* dispatch_semaphore_t;
typedef struct dispatch_data_s* dispatch_data_t;
typedef void* dispatch_object_t;
typedef void (^dispatch_block_t)(void);
typedef void (*dispatch_function_t)(void*);
typedef void (*host_fn)(void*);
// Captured as an object: copy helpers retain it with _Block_object_assign(3).
typedef __attribute__((NSObject)) dispatch_semaphore_t retained_semaphore;

extern struct dispatch_queue_s _dispatch_main_q;
dispatch_queue_t dispatch_get_global_queue(long, unsigned long);
dispatch_queue_t dispatch_queue_create(const char*, void*);
dispatch_queue_t dispatch_queue_create_with_target(const char*, void*,
                                                   dispatch_queue_t) __asm__("_dispatch_queue_create_with_target$V2");
const char* dispatch_queue_get_label(dispatch_queue_t);
void dispatch_async(dispatch_queue_t, dispatch_block_t);
void dispatch_async_f(dispatch_queue_t, void*, dispatch_function_t);
void dispatch_sync(dispatch_queue_t, dispatch_block_t);
void dispatch_sync_f(dispatch_queue_t, void*, dispatch_function_t);
void dispatch_after(dispatch_time_t, dispatch_queue_t, dispatch_block_t);
void dispatch_after_f(dispatch_time_t, dispatch_queue_t, void*, dispatch_function_t);
dispatch_time_t dispatch_time(dispatch_time_t, long long);
dispatch_group_t dispatch_group_create(void);
void dispatch_group_enter(dispatch_group_t);
void dispatch_group_leave(dispatch_group_t);
void dispatch_group_notify(dispatch_group_t, dispatch_queue_t, dispatch_block_t);
dispatch_semaphore_t dispatch_semaphore_create(long);
long dispatch_semaphore_signal(dispatch_semaphore_t);
long dispatch_semaphore_wait(dispatch_semaphore_t, dispatch_time_t);
void dispatch_once(dispatch_once_t*, dispatch_block_t);
void dispatch_set_context(dispatch_object_t, void*);
void dispatch_set_finalizer_f(dispatch_object_t, dispatch_function_t);
void dispatch_release(dispatch_object_t);
dispatch_data_t dispatch_data_create(const void*, size_t, dispatch_queue_t, dispatch_block_t);
typedef struct dispatch_source_s* dispatch_source_t;
extern const struct dispatch_source_type_s _dispatch_source_type_data_add;
dispatch_source_t dispatch_source_create(const struct dispatch_source_type_s*, unsigned long, unsigned long,
                                         dispatch_queue_t);
void dispatch_source_set_event_handler(dispatch_source_t, dispatch_block_t);
void dispatch_source_merge_data(dispatch_source_t, unsigned long);
unsigned long dispatch_source_get_data(dispatch_source_t);
void dispatch_resume(dispatch_object_t);

dispatch_queue_t probe_main_queue(void) { return &_dispatch_main_q; }
dispatch_queue_t probe_global_queue(long id, unsigned long flags) { return dispatch_get_global_queue(id, flags); }
dispatch_queue_t probe_queue_create(const char* label) { return dispatch_queue_create(label, 0); }
dispatch_queue_t probe_queue_create_with_target(const char* label, dispatch_queue_t target) {
    return dispatch_queue_create_with_target(label, 0, target);
}
const char* probe_label(dispatch_queue_t q) { return dispatch_queue_get_label(q); }

void probe_async(dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_async(q, ^{
      fn(ctx);
    });
}
void probe_async_f(dispatch_queue_t q, host_fn fn, void* ctx) { dispatch_async_f(q, ctx, fn); }
void probe_sync(dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_sync(q, ^{
      fn(ctx);
    });
}
void probe_sync_f(dispatch_queue_t q, host_fn fn, void* ctx) { dispatch_sync_f(q, ctx, fn); }
void probe_after(dispatch_time_t when, dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_after(when, q, ^{
      fn(ctx);
    });
}
void probe_after_f(dispatch_time_t when, dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_after_f(when, q, ctx, fn);
}
dispatch_time_t probe_time(dispatch_time_t when, long long delta) { return dispatch_time(when, delta); }

// The label of the queue running the block, from inside it.
void probe_label_inside(dispatch_queue_t q, const char** out) {
    dispatch_sync(q, ^{
      *out = dispatch_queue_get_label(0);
    });
}

// Async from inside an async: the inner block is a captured block (kind 7).
void probe_nested(dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_block_t inner = ^{
      fn(ctx);
    };
    dispatch_async(q, ^{
      dispatch_async(q, inner);
    });
}

// The block holds the only reference to the semaphore once this returns.
void probe_capture_object(dispatch_queue_t q, host_fn fn, void* ctx) {
    retained_semaphore s = dispatch_semaphore_create(0);
    dispatch_async(q, ^{
      fn(ctx);
      dispatch_semaphore_signal(s);
    });
    dispatch_release(s);
}

// A __block counter shared by queued blocks; returns once they all ran.
int probe_byref_counter(dispatch_queue_t q, int n) {
    __block int count = 0;
    for (int i = 0; i < n; ++i)
        dispatch_async(q, ^{
          ++count;
        });
    dispatch_sync(q, ^{
                  });
    return count;
}

// Hands the host a stack block over a __block variable, then reads it.
int probe_byref_handoff(void (*host)(void* block, void* ctx), void* ctx) {
    __block int value = 1;
    void (^block)(void) = ^{
      value *= 10;
    };
    host((void*)block, ctx);
    return value;
}

void probe_once(dispatch_once_t* predicate, host_fn fn, void* ctx) {
    dispatch_once(predicate, ^{
      fn(ctx);
    });
}

dispatch_group_t probe_group_create(void) { return dispatch_group_create(); }
void probe_group_enter(dispatch_group_t g) { dispatch_group_enter(g); }
void probe_group_leave(dispatch_group_t g) { dispatch_group_leave(g); }
void probe_group_notify(dispatch_group_t g, dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_group_notify(g, q, ^{
      fn(ctx);
    });
}

dispatch_semaphore_t probe_semaphore_create(long value) { return dispatch_semaphore_create(value); }
long probe_semaphore_signal(dispatch_semaphore_t s) { return dispatch_semaphore_signal(s); }
long probe_semaphore_wait(dispatch_semaphore_t s, dispatch_time_t timeout) {
    return dispatch_semaphore_wait(s, timeout);
}

// Blocks that each wait on a semaphore until all n have started.
void probe_blocking_fanout(dispatch_queue_t q, dispatch_semaphore_t s, int n, host_fn started, void* ctx) {
    for (int i = 0; i < n; ++i) {
        dispatch_async(q, ^{
          started(ctx);
          dispatch_semaphore_wait(s, ~0ull);
          started(ctx);
        });
    }
}

void probe_set_context(dispatch_object_t o, void* ctx) { dispatch_set_context(o, ctx); }
void probe_set_finalizer(dispatch_object_t o, host_fn fn) { dispatch_set_finalizer_f(o, fn); }
void probe_release(dispatch_object_t o) { dispatch_release(o); }

dispatch_data_t probe_data_copy(const void* bytes, size_t size) { return dispatch_data_create(bytes, size, 0, 0); }
dispatch_data_t probe_data_wrap(const void* bytes, size_t size, dispatch_queue_t q, host_fn fn, void* ctx) {
    return dispatch_data_create(bytes, size, q, ^{
      fn(ctx);
    });
}

// A running data source whose handler calls fn(ctx).
dispatch_source_t probe_data_source(dispatch_queue_t q, host_fn fn, void* ctx) {
    dispatch_source_t s = dispatch_source_create(&_dispatch_source_type_data_add, 0, 0, q);
    dispatch_source_set_event_handler(s, ^{
      fn(ctx);
    });
    dispatch_resume(s);
    return s;
}
void probe_source_merge(dispatch_source_t s, unsigned long value) { dispatch_source_merge_data(s, value); }
unsigned long probe_source_data(dispatch_source_t s) { return dispatch_source_get_data(s); }

int main(void) { return 0; }
