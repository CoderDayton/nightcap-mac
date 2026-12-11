// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thin Mach-O callers of the mach calls; the host test checks the results.

typedef unsigned mach_port_t;
typedef int kern_return_t;
struct mach_timespec {
    unsigned tv_sec;
    int tv_nsec;
};

extern mach_port_t mach_task_self_;
extern unsigned long vm_page_size;
mach_port_t mach_host_self(void);
mach_port_t mach_thread_self(void);
mach_port_t pthread_mach_thread_np(void*);
void* pthread_self(void);
kern_return_t mach_port_deallocate(mach_port_t, mach_port_t);
kern_return_t task_info(mach_port_t, int, void*, unsigned*);
kern_return_t thread_info(mach_port_t, int, void*, unsigned*);
kern_return_t host_statistics(mach_port_t, int, void*, unsigned*);
kern_return_t host_statistics64(mach_port_t, int, void*, unsigned*);
kern_return_t host_processor_info(mach_port_t, int, unsigned*, void**, unsigned*);
kern_return_t host_page_size(mach_port_t, unsigned long*);
kern_return_t host_get_clock_service(mach_port_t, int, mach_port_t*);
kern_return_t clock_get_time(mach_port_t, struct mach_timespec*);
kern_return_t semaphore_create(mach_port_t, mach_port_t*, int, int);
kern_return_t semaphore_destroy(mach_port_t, mach_port_t);
kern_return_t semaphore_signal(mach_port_t);
kern_return_t semaphore_signal_all(mach_port_t);
kern_return_t semaphore_wait(mach_port_t);
kern_return_t semaphore_timedwait(mach_port_t, struct mach_timespec);
kern_return_t vm_allocate(mach_port_t, unsigned long*, unsigned long, int);
kern_return_t vm_deallocate(mach_port_t, unsigned long, unsigned long);
const char* mach_error_string(kern_return_t);

mach_port_t probe_task_self(void) { return mach_task_self_; }
unsigned long probe_vm_page_size(void) { return vm_page_size; }
mach_port_t probe_host_self(void) { return mach_host_self(); }
mach_port_t probe_thread_self(void) { return mach_thread_self(); }
mach_port_t probe_pthread_port(void) { return pthread_mach_thread_np(pthread_self()); }
kern_return_t probe_deallocate(mach_port_t name) { return mach_port_deallocate(mach_task_self_, name); }

kern_return_t probe_task_info(int flavor, void* out, unsigned* count) {
    return task_info(mach_task_self_, flavor, out, count);
}

kern_return_t probe_thread_info(mach_port_t thread, int flavor, void* out, unsigned* count) {
    return thread_info(thread, flavor, out, count);
}

kern_return_t probe_host_statistics(int flavor, void* out, unsigned* count) {
    return host_statistics(mach_host_self(), flavor, out, count);
}

kern_return_t probe_host_statistics64(int flavor, void* out, unsigned* count) {
    return host_statistics64(mach_host_self(), flavor, out, count);
}

kern_return_t probe_processor_info(int flavor, unsigned* cpus, void** info, unsigned* count) {
    return host_processor_info(mach_host_self(), flavor, cpus, info, count);
}

kern_return_t probe_host_page_size(unsigned long* out) { return host_page_size(mach_host_self(), out); }

kern_return_t probe_clock(int id, struct mach_timespec* out) {
    mach_port_t clock = 0;
    kern_return_t kr = host_get_clock_service(mach_host_self(), id, &clock);
    if (kr != 0) return kr;
    kr = clock_get_time(clock, out);
    mach_port_deallocate(mach_task_self_, clock);
    return kr;
}

kern_return_t probe_semaphore_create(mach_port_t* out, int policy, int value) {
    return semaphore_create(mach_task_self_, out, policy, value);
}
kern_return_t probe_semaphore_destroy(mach_port_t s) { return semaphore_destroy(mach_task_self_, s); }
kern_return_t probe_semaphore_signal(mach_port_t s) { return semaphore_signal(s); }
kern_return_t probe_semaphore_signal_all(mach_port_t s) { return semaphore_signal_all(s); }
kern_return_t probe_semaphore_wait(mach_port_t s) { return semaphore_wait(s); }
kern_return_t probe_semaphore_timedwait(mach_port_t s, unsigned sec, int nsec) {
    struct mach_timespec wait = {sec, nsec};
    return semaphore_timedwait(s, wait);
}

kern_return_t probe_vm_allocate(unsigned long* address, unsigned long size, int flags) {
    return vm_allocate(mach_task_self_, address, size, flags);
}
kern_return_t probe_vm_deallocate(unsigned long address, unsigned long size) {
    return vm_deallocate(mach_task_self_, address, size);
}

const char* probe_error_string(kern_return_t kr) { return mach_error_string(kr); }

kern_return_t task_suspend(mach_port_t);
kern_return_t task_resume(mach_port_t);
kern_return_t probe_task_suspend(mach_port_t task) { return task_suspend(task); }
kern_return_t probe_task_resume(mach_port_t task) { return task_resume(task); }

int main(void) { return 0; }
