// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Mach-O callers of os_log, backtrace, sscanf_l, _res, _tlv_atexit and the
// unwinder entry points; the host test checks the results.

typedef unsigned long size_t;

struct os_log_s;
typedef struct os_log_s* os_log_t;
extern struct os_log_s _os_log_default;
os_log_t os_log_create(const char*, const char*);
_Bool os_log_type_enabled(os_log_t, unsigned char);
void _os_log_impl(void*, os_log_t, unsigned char, const char*, unsigned char*, unsigned);
void os_release(void*);
int backtrace(void**, int);
char** backtrace_symbols(void* const*, int);
int sscanf_l(const char*, void*, const char*, ...);
void sys_icache_invalidate(void*, size_t);
extern char _res[];
void _tlv_atexit(void (*)(void*), void*);
void __register_frame(void*);
void __deregister_frame(void*);
void _Unwind_Resume(void*);
void free(void*);

void* probe_default_log(void) { return &_os_log_default; }
os_log_t probe_log_create(const char* subsystem, const char* category) { return os_log_create(subsystem, category); }
int probe_log_enabled(os_log_t log, int type) { return os_log_type_enabled(log, (unsigned char)type); }

// As the client's Chromium logging calls it: one public string argument.
void probe_log(os_log_t log, int type, const char* text) {
  unsigned char buffer[12] = {2, 1, 0x22, 8};
  __builtin_memcpy(buffer + 4, &text, sizeof text);
  _os_log_impl(0, log, (unsigned char)type, "%{public}s", buffer, sizeof buffer);
  if (log != &_os_log_default) os_release(log);
}

// volatile keeps each call from becoming a tail call, which would drop a frame.
__attribute__((noinline)) int probe_backtrace_inner(void** out, int size) {
  volatile int count = backtrace(out, size);
  return count;
}
__attribute__((noinline)) int probe_backtrace(void** out, int size) {
  volatile int count = probe_backtrace_inner(out, size);
  return count;
}
void* probe_backtrace_inner_address(void) { return (void*)probe_backtrace_inner; }
void* probe_backtrace_address(void) { return (void*)probe_backtrace; }

char** probe_backtrace_symbols(void* const* addresses, int count) { return backtrace_symbols(addresses, count); }
void probe_free(void* p) { free(p); }

int probe_sscanf(const char* text, unsigned* a, unsigned* b, unsigned* c) {
  return sscanf_l(text, 0, "%u.%u.%u", a, b, c);
}
int probe_sscanf_double(const char* text, double* out) { return sscanf_l(text, 0, "%lf", out); }

void probe_icache(void* start, size_t length) { sys_icache_invalidate(start, length); }
void* probe_res(void) { return _res; }

static _Thread_local int thread_value;
static int records[8];
static int record_count;

static void record(void* tag) { records[record_count++] = (int)(long)tag * 100 + thread_value; }
static void record_and_add(void* tag) {
  record(tag);
  _tlv_atexit(record, (void*)9);
}

void probe_tlv_setup(int value) {
  thread_value = value;
  _tlv_atexit(record, (void*)1);
  _tlv_atexit(record_and_add, (void*)2);
  _tlv_atexit(record, (void*)3);
}
int probe_tlv_count(void) { return record_count; }
int probe_tlv_record(int i) { return records[i]; }
void probe_tlv_reset(void) { record_count = 0; }

void probe_register_frame(void* eh_frame) { __register_frame(eh_frame); }
void probe_deregister_frame(void* eh_frame) { __deregister_frame(eh_frame); }
void* probe_unwind_resume(void) { return (void*)_Unwind_Resume; }

int main(void) { return 0; }
