// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Mach-O program importing libSystem two-level, as RobloxPlayer does. There
// is no macOS SDK, so the prototypes below are written out by hand.

typedef unsigned long size_t;

int* __error(void);
long strtol(const char*, char**, int);
size_t strlcpy(char*, const char*, size_t);
size_t strlcat(char*, const char*, size_t);
void memset_pattern16(void*, const void*, size_t);
int memset_s(void*, size_t, int, size_t);
void* malloc(size_t);
void* realloc(void*, size_t);
void free(void*);
size_t malloc_size(const void*);
char* strerror(int);
int strerror_r(int, char*, size_t);
int __maskrune(int, unsigned long);
int __tolower(int);
__attribute__((noreturn)) void __assert_rtn(const char*, const char*, int, const char*);
__attribute__((noreturn)) void __stack_chk_fail(void);
struct timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int, struct timespec*);
int kill(int, int);
int getpid(void);
long sysconf(int);
int inet_pton(int, const char*, void*);
struct rlimit { unsigned long long cur, max; };
int getrlimit(int, struct rlimit*);
int setrlimit(int, const struct rlimit*);
extern unsigned long __stack_chk_guard;
extern unsigned char _DefaultRuneLocale[];

int probe_strtol_errno(void) {
  *__error() = 0;
  strtol("99999999999999999999", 0, 10);
  return *__error();
}

int probe_errno_kept_on_success(void) {
  *__error() = 7;
  strtol("12", 0, 10);
  return *__error();
}

long probe_strlcpy(char* out, size_t size) {
  size_t copied = strlcpy(out, "night", size);
  size_t joined = strlcat(out, "cap", size);
  return (long)(copied * 100 + joined);
}

void probe_pattern(unsigned char* out, size_t size) {
  static const unsigned char pattern[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  memset_pattern16(out, pattern, size);
}

int probe_memset_s(unsigned char* out, size_t room, size_t size) { return memset_s(out, room, 0xab, size); }

int probe_malloc(void) {
  char* p = malloc(10);
  if (!p) return -1;
  size_t first = malloc_size(p);
  p = realloc(p, 100);
  size_t second = malloc_size(p);
  // Darwin's realloc(p, 0) returns a fresh block rather than freeing p.
  p = realloc(p, 0);
  if (!p) return -2;
  free(p);
  return first >= 10 && second >= 100;
}

const char* probe_strerror(int code) { return strerror(code); }
int probe_strerror_r(int code, char* out, size_t size) { return strerror_r(code, out, size); }

// The same access Darwin's inline ctype macros compile to (offset 0x3c).
unsigned probe_runetype(int c) { return *(const unsigned*)(_DefaultRuneLocale + 60 + 4 * c); }
int probe_maskrune(int c, unsigned long mask) { return __maskrune(c, mask); }
int probe_tolower(int c) { return __tolower(c); }

unsigned long probe_guard(void) { return __stack_chk_guard; }
void probe_assert(void) { __assert_rtn("probe_assert", "probe.c", 12, "x > 0"); }
void probe_stack_chk_fail(void) { __stack_chk_fail(); }

// Darwin constant values, which the derived forwarders map.
long probe_uptime_vs_realtime(void) {
  struct timespec uptime, real;
  if (clock_gettime(8 /* CLOCK_UPTIME_RAW */, &uptime) != 0 || clock_gettime(0, &real) != 0) return -1;
  return real.tv_sec - uptime.tv_sec;
}
int probe_kill_zero(void) { return kill(getpid(), 0); }
long probe_online_cpus(void) { return sysconf(58 /* _SC_NPROCESSORS_ONLN */); }
int probe_inet6(void) {
  unsigned char address[16];
  return inet_pton(30 /* AF_INET6 */, "::1", address) == 1 && address[15] == 1;
}
// RLIMIT_AS (5); returns the hard limit Darwin code sees, after a set round trip.
unsigned long long probe_address_space_limit(void) {
  struct rlimit limit;
  if (getrlimit(5, &limit) != 0 || setrlimit(5, &limit) != 0 || getrlimit(5, &limit) != 0) return 0;
  return limit.max;
}

int main(void) { return 0; }
