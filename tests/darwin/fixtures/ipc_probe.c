// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thin Mach-O callers of the Mach IPC calls; the host tests check the results.

typedef unsigned mach_port_t;
typedef int kern_return_t;

extern mach_port_t mach_task_self_;
extern mach_port_t bootstrap_port;
extern unsigned char NDR_record[8];
mach_port_t mach_thread_self(void);
mach_port_t mach_host_self(void);
kern_return_t mach_port_deallocate(mach_port_t, mach_port_t);
kern_return_t mach_port_allocate(mach_port_t, unsigned, mach_port_t*);
kern_return_t mach_port_mod_refs(mach_port_t, mach_port_t, unsigned, int);
kern_return_t mach_port_extract_right(mach_port_t, mach_port_t, unsigned, mach_port_t*, unsigned*);
kern_return_t mach_port_insert_member(mach_port_t, mach_port_t, mach_port_t);
kern_return_t mach_port_request_notification(mach_port_t, mach_port_t, int, unsigned, mach_port_t, unsigned,
                                             mach_port_t*);
kern_return_t mach_msg(void*, int, unsigned, unsigned, mach_port_t, unsigned, mach_port_t);
void mach_msg_destroy(void*);
kern_return_t bootstrap_check_in(mach_port_t, const char*, mach_port_t*);
kern_return_t bootstrap_look_up(mach_port_t, const char*, mach_port_t*);
const char* bootstrap_strerror(kern_return_t);
mach_port_t mig_get_reply_port(void);
struct kevent;
struct timespec;
int* __error(void);
int close(int);
int kqueue(void);
int kevent(int, const struct kevent*, int, struct kevent*, int, const struct timespec*);
void mig_put_reply_port(mach_port_t);
void mig_dealloc_reply_port(mach_port_t);

typedef kern_return_t (*set_fn)(mach_port_t, unsigned, mach_port_t, int, int);
typedef kern_return_t (*get_fn)(mach_port_t, unsigned, unsigned*, unsigned*, mach_port_t*, int*, int*);
typedef kern_return_t (*swap_fn)(mach_port_t, unsigned, mach_port_t, int, int, unsigned*, unsigned*, mach_port_t*, int*,
                                 int*);
kern_return_t task_set_exception_ports(mach_port_t, unsigned, mach_port_t, int, int);
kern_return_t host_set_exception_ports(mach_port_t, unsigned, mach_port_t, int, int);
kern_return_t thread_set_exception_ports(mach_port_t, unsigned, mach_port_t, int, int);
kern_return_t task_get_exception_ports(mach_port_t, unsigned, unsigned*, unsigned*, mach_port_t*, int*, int*);
kern_return_t host_get_exception_ports(mach_port_t, unsigned, unsigned*, unsigned*, mach_port_t*, int*, int*);
kern_return_t thread_get_exception_ports(mach_port_t, unsigned, unsigned*, unsigned*, mach_port_t*, int*, int*);
kern_return_t task_swap_exception_ports(mach_port_t, unsigned, mach_port_t, int, int, unsigned*, unsigned*,
                                        mach_port_t*, int*, int*);
kern_return_t host_swap_exception_ports(mach_port_t, unsigned, mach_port_t, int, int, unsigned*, unsigned*,
                                        mach_port_t*, int*, int*);
kern_return_t thread_swap_exception_ports(mach_port_t, unsigned, mach_port_t, int, int, unsigned*, unsigned*,
                                          mach_port_t*, int*, int*);
kern_return_t thread_get_state(mach_port_t, int, unsigned*, unsigned*);

mach_port_t probe_task_self(void) { return mach_task_self_; }
mach_port_t probe_thread_self(void) { return mach_thread_self(); }
mach_port_t probe_host_self(void) { return mach_host_self(); }
mach_port_t probe_bootstrap_port(void) { return bootstrap_port; }
const unsigned char* probe_ndr(void) { return NDR_record; }

kern_return_t probe_allocate(unsigned right, mach_port_t* name) {
    return mach_port_allocate(mach_task_self_, right, name);
}
kern_return_t probe_deallocate(mach_port_t name) { return mach_port_deallocate(mach_task_self_, name); }
kern_return_t probe_mod_refs(mach_port_t name, unsigned right, int delta) {
    return mach_port_mod_refs(mach_task_self_, name, right, delta);
}
kern_return_t probe_extract(mach_port_t name, unsigned disposition, mach_port_t* out, unsigned* type) {
    return mach_port_extract_right(mach_task_self_, name, disposition, out, type);
}
kern_return_t probe_insert_member(mach_port_t member, mach_port_t set) {
    return mach_port_insert_member(mach_task_self_, member, set);
}
kern_return_t probe_request(mach_port_t name, int variant, unsigned sync, mach_port_t notify, unsigned type,
                            mach_port_t* previous) {
    return mach_port_request_notification(mach_task_self_, name, variant, sync, notify, type, previous);
}
kern_return_t probe_msg(void* msg, int option, unsigned send_size, unsigned rcv_size, mach_port_t rcv_name,
                        unsigned timeout) {
    return mach_msg(msg, option, send_size, rcv_size, rcv_name, timeout, 0);
}
void probe_msg_destroy(void* msg) { mach_msg_destroy(msg); }

kern_return_t probe_check_in(const char* name, mach_port_t* out) {
    return bootstrap_check_in(bootstrap_port, name, out);
}
kern_return_t probe_look_up(const char* name, mach_port_t* out) { return bootstrap_look_up(bootstrap_port, name, out); }
const char* probe_bootstrap_strerror(kern_return_t kr) { return bootstrap_strerror(kr); }
mach_port_t probe_reply_port(void) { return mig_get_reply_port(); }
void probe_put_reply_port(mach_port_t name) { mig_put_reply_port(name); }
void probe_dealloc_reply_port(mach_port_t name) { mig_dealloc_reply_port(name); }

// target: 0 host, 1 task, 2 the given thread (crashpad's TargetType order).
kern_return_t probe_set_exc(int target, mach_port_t thread, unsigned mask, mach_port_t port, int behavior, int flavor) {
    static const set_fn fns[] = {host_set_exception_ports, task_set_exception_ports, thread_set_exception_ports};
    const mach_port_t names[] = {mach_host_self(), mach_task_self_, thread};
    return fns[target](names[target], mask, port, behavior, flavor);
}
kern_return_t probe_get_exc(int target, mach_port_t thread, unsigned mask, unsigned* masks, unsigned* count,
                            mach_port_t* ports, int* behaviors, int* flavors) {
    static const get_fn fns[] = {host_get_exception_ports, task_get_exception_ports, thread_get_exception_ports};
    const mach_port_t names[] = {mach_host_self(), mach_task_self_, thread};
    return fns[target](names[target], mask, masks, count, ports, behaviors, flavors);
}
kern_return_t probe_swap_exc(int target, mach_port_t thread, unsigned mask, mach_port_t port, int behavior, int flavor,
                             unsigned* masks, unsigned* count, mach_port_t* ports, int* behaviors, int* flavors) {
    static const swap_fn fns[] = {host_swap_exception_ports, task_swap_exception_ports, thread_swap_exception_ports};
    const mach_port_t names[] = {mach_host_self(), mach_task_self_, thread};
    return fns[target](names[target], mask, port, behavior, flavor, masks, count, ports, behaviors, flavors);
}

kern_return_t probe_get_state(mach_port_t thread, int flavor, unsigned* state, unsigned* count) {
    return thread_get_state(thread, flavor, state, count);
}

// frame[0] gets this function's frame pointer; the store after the call keeps it from being a tail call.
kern_return_t probe_state_here(unsigned* state, unsigned* count, unsigned long* frame) {
    frame[0] = (unsigned long)__builtin_frame_address(0);
    kern_return_t kr = thread_get_state(mach_thread_self(), 4, state, count);
    frame[1] = 1;
    return kr;
}

int probe_errno(void) { return *__error(); }
int probe_close(int fd) { return close(fd); }
int probe_kqueue(void) { return kqueue(); }
int probe_kevent(int kq, const struct kevent* changes, int nchanges, struct kevent* events, int nevents,
                 const struct timespec* timeout) {
    return kevent(kq, changes, nchanges, events, nevents, timeout);
}

int main(void) { return 0; }
