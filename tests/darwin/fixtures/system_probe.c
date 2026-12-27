// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thin Mach-O callers of Darwin's system-information APIs; the host test checks
// the results against Linux. An int result is 0 or Darwin's errno.

typedef unsigned long size_t;

int* __error(void);
int sysctl(int*, unsigned, void*, size_t*, void*, size_t);
int sysctlbyname(const char*, void*, size_t*, void*, size_t);
long sysconf(int);
int proc_pidinfo(int, int, unsigned long long, void*, int);
int uname(void*);
void* getpwuid(unsigned);
char* getenv(const char*);
int getpwuid_r(unsigned, void*, char*, size_t, void**);
int getrusage(int, void*);
int gettimeofday(void*, void*);
int waitpid(int, int*, int);
int system(const char*);
struct mach_timebase_info {
    unsigned numer, denom;
};
int mach_timebase_info(struct mach_timebase_info*);
unsigned long long mach_absolute_time(void);
unsigned long long clock_gettime_nsec_np(int);
void uuid_generate(unsigned char*);
void srandomdev(void);
long random(void);
int gethostuuid(unsigned char*, const void*);
int _NSGetExecutablePath(char*, unsigned*);
unsigned _dyld_image_count(void);
const char* _dyld_get_image_name(unsigned);
const void* _dyld_get_image_header(unsigned);

static int result(int rc) { return rc == 0 ? 0 : *__error(); }

int probe_sysctlbyname(const char* name, void* out, size_t* size) {
    return result(sysctlbyname(name, out, size, 0, 0));
}

long probe_sysconf(int name) { return sysconf(name); }

int probe_sysctl(int* mib, unsigned count, void* out, size_t* size, void* in, size_t in_size) {
    return result(sysctl(mib, count, out, size, in, in_size));
}

int probe_proc_pidinfo(int pid, int flavor, void* out, int size, int* error) {
    *__error() = 0;
    int bytes = proc_pidinfo(pid, flavor, 0, out, size);
    *error = *__error();
    return bytes;
}

int probe_uname(void* out) { return result(uname(out)); }
void* probe_getpwuid(unsigned uid) { return getpwuid(uid); }
const char* probe_getenv(const char* name) { return getenv(name); }
int probe_getpwuid_r(unsigned uid, void* pwd, char* buffer, size_t size, void** found) {
    return getpwuid_r(uid, pwd, buffer, size, found);
}
int probe_getrusage(int who, void* out) { return result(getrusage(who, out)); }
int probe_gettimeofday(void* out) { return result(gettimeofday(out, 0)); }
int probe_waitpid(int pid, int* status) { return waitpid(pid, status, 0) == pid ? 0 : *__error(); }
int probe_system(const char* command) { return system(command); }

unsigned long long probe_mach_time(struct mach_timebase_info* timebase) {
    if (mach_timebase_info(timebase) != 0) return 0;
    return mach_absolute_time();
}

unsigned long long probe_clock_nsec(int clock, int* error) {
    *__error() = 0;
    unsigned long long ns = clock_gettime_nsec_np(clock);
    *error = *__error();
    return ns;
}

void probe_uuid(unsigned char* out) { uuid_generate(out); }

long probe_srandomdev(void) {
    srandomdev();
    return random();
}

int probe_gethostuuid(unsigned char* out) { return result(gethostuuid(out, 0)); }
int probe_executable_path(char* out, unsigned* size) { return _NSGetExecutablePath(out, size); }
unsigned probe_image_count(void) { return _dyld_image_count(); }
const char* probe_image_name(unsigned index) { return _dyld_get_image_name(index); }
const void* probe_image_header(unsigned index) { return _dyld_get_image_header(index); }

int main(void) { return 0; }
