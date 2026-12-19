// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Crashpad's child-port handshake between two processes, run by nightcap.
// "client <self> <mode>": makes R, forks, and the forked child spawns "server <fd> <mode>",
// then moves R to the server and sends one message to its own send right.
// The server checks in, waits in kevent, takes R and receives that message.
// Modes after that: basic; release (the client drops its right) and exit (the client's
// process ends), where the server waits for no-senders on R; die (the server ends, and the
// client gets R back and a dead name); crash and abort, where R is the client's exception
// port, as Crashpad makes it, and the server answers what arrives on it as Crashpad's handler
// does; suspend, where the client sends its task port and the server reads it while it is
// stopped. In crash and suspend the client also looks up a third process's service, as Roblox
// looks up more than its crash handler. "top <self>" runs "client <self> exit" as a helper.

typedef unsigned mach_port_t;
typedef int kern_return_t;
typedef int pid_t;
typedef unsigned long size_t;
typedef long ssize_t;
typedef unsigned long long u64;
typedef void* pthread_t;

extern mach_port_t mach_task_self_;
extern mach_port_t bootstrap_port;
kern_return_t mach_port_allocate(mach_port_t, unsigned, mach_port_t*);
kern_return_t mach_port_deallocate(mach_port_t, mach_port_t);
kern_return_t mach_port_extract_right(mach_port_t, mach_port_t, unsigned, mach_port_t*, unsigned*);
kern_return_t mach_port_insert_member(mach_port_t, mach_port_t, mach_port_t);
kern_return_t mach_port_request_notification(mach_port_t, mach_port_t, int, unsigned, mach_port_t, unsigned,
                                             mach_port_t*);
kern_return_t mach_msg(void*, int, unsigned, unsigned, mach_port_t, unsigned, mach_port_t);
kern_return_t bootstrap_check_in(mach_port_t, const char*, mach_port_t*);
kern_return_t bootstrap_look_up(mach_port_t, const char*, mach_port_t*);
kern_return_t task_set_exception_ports(mach_port_t, unsigned, mach_port_t, int, int);
kern_return_t pid_for_task(mach_port_t, int*);
kern_return_t task_suspend(mach_port_t);
kern_return_t task_resume(mach_port_t);
kern_return_t task_threads(mach_port_t, mach_port_t**, unsigned*);
kern_return_t thread_get_state(mach_port_t, int, unsigned*, unsigned*);
kern_return_t mach_vm_read(mach_port_t, unsigned long long, unsigned long long, unsigned long*, unsigned*);
kern_return_t mach_vm_region_recurse(mach_port_t, unsigned long long*, unsigned long long*, unsigned*, int*, unsigned*);
kern_return_t task_info(mach_port_t, int, unsigned*, unsigned*);
int sysctl(int*, unsigned, void*, size_t*, void*, size_t);
mach_port_t mig_get_reply_port(void);
int pthread_create(pthread_t*, const void*, void* (*)(void*), void*);
int pthread_join(pthread_t, void**);
void abort(void);
int pipe(int[2]);
int close(int);
ssize_t read(int, void*, size_t);
ssize_t write(int, const void*, size_t);
pid_t fork(void);
pid_t getpid(void);
pid_t waitpid(pid_t, int*, int);
void _exit(int);
int posix_spawn(pid_t*, const char*, const void*, const void*, char* const[], char* const[]);
int kqueue(void);
int open(const char*, int, ...);
char* getenv(const char*);

struct kevent {
    unsigned long ident;
    short filter;
    unsigned short flags;
    unsigned fflags;
    long data;
    void* udata;
};
struct timespec {
    long sec, nsec;
};
int kevent(int, const struct kevent*, int, struct kevent*, int, const struct timespec*);

enum {
    kRightReceive = 1,
    kRightPortSet = 3,
    kMoveReceive = 16,
    kMoveSendOnce = 18,
    kCopySend = 19,
    kMakeSend = 20,
    kMakeSendOnce = 21,
    kComplex = 0x80000000u,
    kSendMsg = 1,
    kRcvMsg = 2,
    kRcvTimeout = 0x100,
    kNotifyPortDestroyed = 0x45,
    kNotifyNoSenders = 0x46,
    kNotifyDeadName = 0x48,
    kCheckInId = 10011,
    kReplyId = 10111,
    kFilterWrite = -2,
    kFilterMachPort = -8,
    kAdd = 0x1,
    kClear = 0x20,
    kEof = 0x8000,
    kExcBadAccess = 1,
    kExcCrash = 10,
    kExcMaskBadAccess = 1 << kExcBadAccess,
    kExcMaskCrash = 1 << kExcCrash,
    kStateIdentity = 3,
    kThreadState = 7,  // x86_THREAD_STATE, Crashpad's MACHINE_THREAD_STATE
    kRaiseStateIdentity64 = 2407,
    kThreadState64 = 4,
    kThreadState64Count = 42,
    kTaskId = 8,
    kGoId = 9,
    kRcvPortDied = 0x10004003,
};

static const unsigned kMachExceptionCodes = 0x80000000u;
static const u64 kNdr = 0x100000000ull;

static const u64 kToken = 0x6e69676874636170ull;

typedef struct {
    unsigned bits, size;
    mach_port_t remote, local, voucher;
    int id;
} Header;

#pragma pack(push, 4)
typedef struct {
    Header header;
    unsigned count;
    mach_port_t name;
    unsigned pad1;
    unsigned short pad2;
    unsigned char disposition, type;
    u64 token;
} CheckIn;
#pragma pack(pop)

typedef struct {
    Header header;
    unsigned value;
} Value;

// mach_exception_raise_state_identity and its reply, as MIG lays them out.
#pragma pack(push, 4)
typedef struct {
    Header header;
    unsigned count;
    mach_port_t thread;
    unsigned thread_pad1;
    unsigned short thread_pad2;
    unsigned char thread_disposition, thread_type;
    mach_port_t task;
    unsigned task_pad1;
    unsigned short task_pad2;
    unsigned char task_disposition, task_type;
    u64 ndr;
    int exception;
    unsigned code_count;
    long long code[2];
    int flavor;
    unsigned state_count;
    unsigned state[614];
} Exception;

typedef struct {
    Header header;
    u64 ndr;
    int result;
    int flavor;
    unsigned state_count;
} ExceptionReply;
// The client's task port and where its marker is.
typedef struct {
    Header header;
    unsigned count;
    mach_port_t task;
    unsigned pad1;
    unsigned short pad2;
    unsigned char disposition, type;
    u64 marker;
} TaskMessage;
#pragma pack(pop)

static volatile u64 marker = 0x6d61726b65726b65ull;

typedef struct {
    union {
        Header header;
        CheckIn check_in;
        Value value;
        Exception exception;
        TaskMessage task;
    } m;
    char trailer[128];
} Buffer;

// Where say() writes: stdout, or the report file once the client may be gone.
static int out = 1;

static size_t length(const char* s) {
    size_t n = 0;
    while (s[n] != 0) ++n;
    return n;
}

static size_t append(char* line, size_t at, const char* s) {
    for (size_t i = 0; s[i] != 0 && at < 255; ++i) line[at++] = s[i];
    return at;
}

// One write per line: the processes share the output pipe, and only a single write stays unbroken.
static void say(const char* who, const char* what, int code) {
    char digits[16];
    int n = 0;
    unsigned v = (unsigned)code;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    char line[256];
    size_t at = append(line, 0, who);
    at = append(line, at, ": ");
    at = append(line, at, what);
    at = append(line, at, " ");
    while (n > 0 && at < 255) line[at++] = digits[--n];
    line[at++] = '\n';
    write(out, line, at);
}

static int fail(const char* who, const char* what, int code) {
    say(who, what, code);
    return 1;
}

static void format(char* out, const char* prefix, unsigned value) {
    size_t at = length(prefix);
    for (size_t i = 0; i < at; ++i) out[i] = prefix[i];
    char digits[16];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    while (n > 0) out[at++] = digits[--n];
    out[at] = 0;
}

static int read_all(int fd, void* out, size_t size) {
    for (size_t done = 0; done < size;) {
        const ssize_t got = read(fd, (char*)out + done, size - done);
        if (got <= 0) return -1;
        done += (size_t)got;
    }
    return 0;
}

static int equal(const char* a, const char* b);

// Once the top process ends, so does nightcap's log writer, which carried our output.
static int open_report(void) {
    char path[256];
    const char* runtime = getenv("XDG_RUNTIME_DIR");
    const char* leaf = "/mach-probe.txt";
    if (runtime == 0 || length(runtime) + length(leaf) >= sizeof path) return -1;
    size_t at = 0;
    for (size_t i = 0; runtime[i] != 0; ++i) path[at++] = runtime[i];
    for (size_t i = 0; leaf[i] != 0; ++i) path[at++] = leaf[i];
    path[at] = 0;
    return open(path, 0x601, 0600);  // Darwin O_WRONLY | O_CREAT | O_TRUNC
}

// Each exception is reported, then answered as Crashpad's handler answers it: a crash
// with success, anything else with MACH_RCV_PORT_DIED, so the client goes on to crash.
static int serve_exceptions(mach_port_t r, int count) {
    const int report = open_report();
    if (report >= 0) out = report;
    for (int i = 0; i < count; ++i) {
        Buffer in;
        kern_return_t kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, r, 10000, 0);
        if (kr != 0) return fail("server", "receive exception", kr);
        const Exception* e = &in.m.exception;
        if (e->header.id != kRaiseStateIdentity64) return fail("server", "exception id", e->header.id);
        say("server", "exception", e->exception);
        if (e->exception == kExcCrash) {
            say("server", "crash signal", (int)(e->code[0] >> 24 & 0xff));
            say("server", "crash exception", (int)(e->code[0] >> 20 & 0xf));
            say("server", "crash code", (int)(e->code[0] & 0xfffff));
        } else {
            say("server", "code", (int)e->code[0]);
            say("server", "address", (int)e->code[1]);
            say("server", "flavor", e->flavor);
            say("server", "state words", (int)e->state_count);
            // As Crashpad's handler does: the faulting code, read through the task port. rip is word 32
            // of x86_thread_state64, behind the two words of the x86_THREAD_STATE header.
            int pid = 0;
            unsigned long data = 0;
            unsigned got = 0;
            const u64 rip = (u64)e->state[2 + 32] | (u64)e->state[2 + 33] << 32;
            say("server", "other task", pid_for_task(e->task, &pid) == 0 && pid != getpid());
            say("server", "code read", mach_vm_read(e->task, rip, 16, &data, &got) == 0 && got == 16);
        }
        ExceptionReply reply = {
            {kMoveSendOnce, sizeof(ExceptionReply), e->header.remote, 0, 0, e->header.id + 100},
            kNdr,
            e->exception == kExcCrash ? 0 : kRcvPortDied,
            e->flavor,
            0};
        if ((kr = mach_msg(&reply, kSendMsg, sizeof reply, 0, 0, 0, 0)) != 0) return fail("server", "answer", kr);
    }
    return 0;
}

typedef struct {
    mach_port_t task;
    u64 at;
    kern_return_t resumed;
} Inspection;

// What Crashpad's process reader asks next: whether the task is 64-bit (P_LP64 in the
// kinfo_proc's p_flag, at offset 32), then dyld's image list, whose first entry is the
// main executable.
static void image_list(mach_port_t task) {
    int pid = 0;
    pid_for_task(task, &pid);
    int mib[4] = {1, 14, 1, pid};  // CTL_KERN, KERN_PROC, KERN_PROC_PID
    unsigned long long proc[81] = {0};
    size_t size = sizeof proc;
    const int flag = sysctl(mib, 4, proc, &size, 0, 0) == 0 && size == 648 ? ((const int*)proc)[8] : 0;
    say("server", "64-bit", (flag & 0x4) != 0);

    struct {
        u64 address, size;
        int format;
    } __attribute__((packed)) dyld = {0, 0, 0};
    unsigned count = 5;  // TASK_DYLD_INFO_COUNT
    unsigned long data = 0;
    unsigned got = 0;
    int listed = task_info(task, 17, (unsigned*)&dyld, &count) == 0 && dyld.format == 1 && dyld.size >= 40 &&
                 mach_vm_read(task, dyld.address, dyld.size, &data, &got) == 0;
    const unsigned* infos = (const unsigned*)data;
    listed = listed && infos[0] >= 1 && infos[1] != 0;
    say("server", "image list", listed);
    int main_header = 0;
    if (listed && mach_vm_read(task, *(const u64*)(data + 8), 24, &data, &got) == 0) {
        const u64 header = *(const u64*)data;
        main_header = mach_vm_read(task, header, 16, &data, &got) == 0 && ((const unsigned*)data)[0] == 0xfeedfacfu &&
                      ((const unsigned*)data)[3] == 2;  // MH_MAGIC_64, MH_EXECUTE
    }
    say("server", "main header", main_header);
}

static void* read_and_resume(void* arg) {
    Inspection* x = arg;
    mach_port_t* threads = 0;
    unsigned count = 0;
    unsigned with_rip = 0;
    if (task_threads(x->task, &threads, &count) != 0) count = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned state[kThreadState64Count];
        unsigned words = kThreadState64Count;
        if (thread_get_state(threads[i], kThreadState64, state, &words) == 0 && (state[32] | state[33]) != 0) {
            ++with_rip;
        }
    }
    say("server", "threads read", count != 0 && with_rip == count);
    unsigned long data = 0;
    unsigned got = 0;
    kern_return_t kr = mach_vm_read(x->task, x->at, sizeof marker, &data, &got);
    say("server", "marker read", kr == 0 && got == sizeof marker && *(const u64*)data == marker);
    unsigned long long at = x->at, size = 0;
    unsigned depth = 0, info_count = 7;
    int info[7];
    kr = mach_vm_region_recurse(x->task, &at, &size, &depth, info, &info_count);
    say("server", "marker region", kr == 0 && at <= x->at && x->at < at + size);
    image_list(x->task);
    x->resumed = task_resume(x->task);
    return 0;
}

// Stops the client through the task port it sent and makes a round trip through the hub,
// which lives in the client; then reads and resumes it from another thread.
static int inspect(mach_port_t r, const char* service) {
    Buffer in;
    kern_return_t kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, r, 10000, 0);
    if (kr != 0 || in.m.header.id != kTaskId) return fail("server", "receive task", kr);
    Inspection x = {in.m.task.task, in.m.task.marker, -1};
    int pid = 0;
    if ((kr = pid_for_task(x.task, &pid)) != 0) return fail("server", "pid_for_task", kr);
    say("server", "other task", pid != getpid());
    if ((kr = task_suspend(x.task)) != 0) return fail("server", "task_suspend", kr);
    mach_port_t again = 0;
    say("server", "hub answers", bootstrap_look_up(bootstrap_port, service, &again) == 0);
    pthread_t reader;
    if (pthread_create(&reader, 0, read_and_resume, &x) != 0) return fail("server", "thread", 0);
    pthread_join(reader, 0);
    if (x.resumed != 0) return fail("server", "task_resume", x.resumed);
    // The client's task port goes back to it: a right passed on by a process that holds it.
    TaskMessage reply = {{kMoveSendOnce | kComplex, sizeof(TaskMessage), in.m.header.remote, 0, 0, kReplyId},
                         1,
                         x.task,
                         0,
                         0,
                         kCopySend,
                         0,
                         0};
    if ((kr = mach_msg(&reply, kSendMsg, sizeof reply, 0, 0, 0, 0)) != 0) return fail("server", "resume reply", kr);
    return 0;
}

static int await(const char* who, mach_port_t port, int id) {
    Buffer in;
    const kern_return_t kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, port, 10000, 0);
    if (kr != 0) return fail(who, "wait for notification", kr);
    if (in.m.header.id != id) return fail(who, "notification id", in.m.header.id);
    return 0;
}

// As Crashpad's handshake ends: a message sent, then a signal on a pipe, then a check that doesn't wait.
// On xnu the message is always queued by then. One message is in flight at a time; each is acknowledged.
static int race(mach_port_t r, int signal_fd, int ack_fd) {
    mach_port_t set = 0;
    kern_return_t kr = mach_port_allocate(mach_task_self_, kRightPortSet, &set);
    const int kq = kqueue();
    const struct kevent change = {set, kFilterMachPort, kAdd | kClear, 0, 0, 0};
    int misses[2] = {0, 0};
    for (int i = 0; i < 1000; ++i) {
        const int with_kevent = i >= 500;  // Crashpad's own last check: kevent on a port set, zero timeout
        if (i == 500) {
            if (kr == 0) kr = mach_port_insert_member(mach_task_self_, r, set);
            if (kr != 0 || kevent(kq, &change, 1, 0, 0, 0) != 0) return fail("server", "race set", kr);
        }
        char sent;
        if (read(signal_fd, &sent, 1) != 1) return fail("server", "race signal", i);
        Buffer in;
        const mach_port_t from = with_kevent ? set : r;
        if (with_kevent) {
            struct kevent event;
            const struct timespec now = {0, 0};
            if (kevent(kq, 0, 0, &event, 1, &now) != 1) ++misses[1];
        } else if (mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, r, 0, 0) == 0) {
            if (write(ack_fd, "a", 1) != 1) return fail("server", "race ack", i);
            continue;
        } else {
            ++misses[0];
        }
        if ((kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, from, 10000, 0)) != 0) {
            return fail("server", "race receive", kr);
        }
        if (write(ack_fd, "a", 1) != 1) return fail("server", "race ack", i);
    }
    say("server", "no-wait misses", misses[0]);
    say("server", "kevent misses", misses[1]);
    return 0;
}

static int server(int fd, const char* mode, int signal_fd) {
    char name[64];
    format(name, "org.nightcap.test.handshake.", (unsigned)getpid());
    mach_port_t service = 0;
    kern_return_t kr = bootstrap_check_in(bootstrap_port, name, &service);
    if (kr != 0) return fail("server", "bootstrap_check_in", kr);
    const unsigned size = (unsigned)length(name);
    if (write(fd, &kToken, sizeof kToken) != sizeof kToken || write(fd, &size, sizeof size) != sizeof size ||
        write(fd, name, size) != (ssize_t)size) {
        return fail("server", "write", 0);
    }
    mach_port_t set = 0;
    if ((kr = mach_port_allocate(mach_task_self_, kRightPortSet, &set)) != 0) return fail("server", "set", kr);
    if ((kr = mach_port_insert_member(mach_task_self_, service, set)) != 0) return fail("server", "member", kr);
    const int kq = kqueue();
    struct kevent changes[2] = {
        {set, kFilterMachPort, kAdd | kClear, 0, 0, 0}, {(unsigned long)fd, kFilterWrite, kAdd | kClear, 0, 0, 0}};
    if (kevent(kq, changes, 2, 0, 0, 0) != 0) return fail("server", "kevent register", 0);
    for (;;) {
        struct kevent event;
        const struct timespec wait = {10, 0};
        const int n = kevent(kq, 0, 0, &event, 1, &wait);
        if (n != 1) return fail("server", "kevent wait", n);
        if (event.filter == kFilterMachPort) break;
        if (event.flags & kEof) return fail("server", "client hung up", 0);
    }
    Buffer in;
    kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, set, 0, 0);
    if (kr != 0) return fail("server", "receive check-in", kr);
    if (in.m.header.id != kCheckInId || in.m.check_in.token != kToken)
        return fail("server", "check-in id", in.m.header.id);
    if (in.m.check_in.disposition != kMoveReceive) return fail("server", "disposition", in.m.check_in.disposition);
    const mach_port_t r = in.m.check_in.name;
    Value reply = {{kMoveSendOnce, sizeof(Value), in.m.header.remote, 0, 0, kReplyId}, 0};
    if ((kr = mach_msg(&reply, kSendMsg, sizeof reply, 0, 0, 0, 0)) != 0) return fail("server", "reply", kr);
    // 41 was queued on R before it moved, 42 sent to the client's right after.
    for (int i = 0; i < 2; ++i) {
        kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, r, 10000, 0);
        if (kr != 0) return fail("server", "receive on R", kr);
        say("server", "got", (int)in.m.value.value);
    }
    if (equal(mode, "die")) return 0;
    if (equal(mode, "race")) return race(r, signal_fd, fd);
    if (equal(mode, "suspend")) return inspect(r, name);
    if (equal(mode, "crash")) return serve_exceptions(r, 2);
    if (equal(mode, "abort")) return serve_exceptions(r, 1);
    if (!equal(mode, "basic")) {
        mach_port_t notify = 0, previous = 0;
        kr = mach_port_allocate(mach_task_self_, kRightReceive, &notify);
        if (kr == 0) {
            kr = mach_port_request_notification(mach_task_self_, r, kNotifyNoSenders, 0, notify, kMakeSendOnce,
                                                &previous);
        }
        if (kr != 0) return fail("server", "no-senders request", kr);
        if (await("server", notify, kNotifyNoSenders) != 0) return 1;
        say("server", "no-senders", 0);
        const int report = equal(mode, "exit") ? open_report() : -1;
        if (report >= 0) {
            write(report, "server: no-senders\n", 19);
            close(report);
        }
    }
    close(fd);
    return 0;
}

// A service in a third process, which lives until the client ends. In suspend mode the client sends it its
// task port before the server's, and asks it to read the client once the server is done with it.
static int decoy(int out_fd, int hold_read, int hold_write, const char* mode) {
    close(hold_write);
    char name[64];
    format(name, "org.nightcap.test.decoy.", (unsigned)getpid());
    mach_port_t service = 0;
    const kern_return_t kr = bootstrap_check_in(bootstrap_port, name, &service);
    if (kr != 0) return fail("decoy", "bootstrap_check_in", kr);
    const unsigned size = (unsigned)length(name);
    if (write(out_fd, &size, sizeof size) != sizeof size || write(out_fd, name, size) != (ssize_t)size) {
        return fail("decoy", "write", 0);
    }
    close(out_fd);
    if (equal(mode, "suspend")) {
        Buffer in;
        kern_return_t got_kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, service, 10000, 0);
        if (got_kr != 0 || in.m.header.id != kTaskId) return fail("decoy", "receive task", got_kr);
        const mach_port_t task = in.m.task.task;
        const u64 at = in.m.task.marker;
        got_kr = mach_msg(&in, kRcvMsg | kRcvTimeout, 0, sizeof in, service, 10000, 0);
        if (got_kr != 0 || in.m.header.id != kGoId) return fail("decoy", "receive go", got_kr);
        const int stopped = task_suspend(task) == 0;
        unsigned long data = 0;
        unsigned got = 0;
        const int read_ok = stopped && mach_vm_read(task, at, sizeof marker, &data, &got) == 0 &&
                            got == sizeof marker && *(const u64*)data == marker;
        if (stopped) task_resume(task);
        say("decoy", "marker read", read_ok);
        Value reply = {{kMoveSendOnce, sizeof(Value), in.m.header.remote, 0, 0, kReplyId}, 0};
        mach_msg(&reply, kSendMsg, sizeof reply, 0, 0, 0, 0);
    }
    char rest;
    while (read(hold_read, &rest, 1) > 0) {
    }
    return 0;
}

static int decoy_hold = -1;  // closed when the client finishes, which ends the decoy
static mach_port_t decoy_port = 0;

static int look_up_decoy(const char* self, const char* mode) {
    int names[2], hold[2];
    if (pipe(names) != 0 || pipe(hold) != 0) return fail("client", "decoy pipe", 0);
    char out_fd[16], hold_read[16], hold_write[16];
    format(out_fd, "", (unsigned)names[1]);
    format(hold_read, "", (unsigned)hold[0]);
    format(hold_write, "", (unsigned)hold[1]);
    char* argv[] = {(char*)self, (char*)"decoy", out_fd, hold_read, hold_write, (char*)mode, 0};
    pid_t spawned = 0;
    if (posix_spawn(&spawned, self, 0, 0, argv, 0) != 0) return fail("client", "decoy spawn", 0);
    close(names[1]);
    close(hold[0]);
    decoy_hold = hold[1];
    unsigned size = 0;
    char name[129];
    if (read_all(names[0], &size, sizeof size) != 0 || size > 128 || read_all(names[0], name, size) != 0) {
        return fail("client", "decoy name", 0);
    }
    close(names[0]);
    name[size] = 0;
    const kern_return_t kr = bootstrap_look_up(bootstrap_port, name, &decoy_port);
    return kr == 0 ? 0 : fail("client", "decoy look_up", kr);
}

static int client(const char* self, const char* mode) {
    mach_port_t r = 0, send = 0, notify = 0, previous = 0;
    unsigned type = 0;
    kern_return_t kr = mach_port_allocate(mach_task_self_, kRightReceive, &r);
    // As Crashpad's client makes its exception port's send right.
    if (kr == 0) kr = mach_port_extract_right(mach_task_self_, r, kMakeSend, &send, &type);
    if (kr == 0) kr = mach_port_allocate(mach_task_self_, kRightReceive, &notify);
    if (kr == 0) {
        kr = mach_port_request_notification(mach_task_self_, r, kNotifyPortDestroyed, 0, notify, kMakeSendOnce,
                                            &previous);
    }
    if (kr != 0) return fail("client", "ports", kr);
    int fds[2], signal[2];
    if (pipe(fds) != 0 || pipe(signal) != 0) return fail("client", "pipe", 0);
    const pid_t forked = fork();
    if (forked == 0) {
        close(fds[0]);
        close(signal[1]);
        char fd[16], signal_fd[16];
        format(fd, "", (unsigned)fds[1]);
        format(signal_fd, "", (unsigned)signal[0]);
        char* argv[] = {(char*)self, (char*)"server", fd, (char*)mode, signal_fd, 0};
        pid_t handler = 0;
        _exit(posix_spawn(&handler, self, 0, 0, argv, 0));  // envp null, as Crashpad's SpawnSubprocess passes
    }
    close(fds[1]);
    close(signal[0]);
    int status = 0;
    if (forked < 0 || waitpid(forked, &status, 0) != forked || status != 0) return fail("client", "spawn", status);
    u64 token = 0;
    unsigned size = 0;
    char name[129];
    if (read_all(fds[0], &token, sizeof token) != 0 || read_all(fds[0], &size, sizeof size) != 0 || size > 128 ||
        read_all(fds[0], name, size) != 0) {
        return fail("client", "read handshake", 0);
    }
    name[size] = 0;
    mach_port_t server_port = 0;
    if ((kr = bootstrap_look_up(bootstrap_port, name, &server_port)) != 0) return fail("client", "look_up", kr);
    if ((equal(mode, "suspend") || equal(mode, "crash")) && look_up_decoy(self, mode) != 0) return 1;
    if (equal(mode, "die")) {
        kr = mach_port_request_notification(mach_task_self_, server_port, kNotifyDeadName, 0, notify, kMakeSendOnce,
                                            &previous);
        if (kr != 0) return fail("client", "dead-name request", kr);
    }
    Value queued = {{kCopySend, sizeof(Value), r, 0, 0, 7}, 41};
    if ((kr = mach_msg(&queued, kSendMsg, sizeof queued, 0, 0, 0, 0)) != 0) return fail("client", "queue on R", kr);
    const mach_port_t reply_port = mig_get_reply_port();
    Buffer m;
    m.m.check_in = (CheckIn){
        {kCopySend | kMakeSendOnce << 8 | kComplex, sizeof(CheckIn), server_port, reply_port, 0, kCheckInId},
        1,
        r,
        0,
        0,
        kMoveReceive,
        0,
        token};
    kr = mach_msg(&m, kSendMsg | kRcvMsg | kRcvTimeout, sizeof(CheckIn), sizeof m, reply_port, 10000, 0);
    if (kr != 0) return fail("client", "check-in", kr);
    if (m.m.header.id != kReplyId) return fail("client", "reply id", m.m.header.id);
    Value value = {{kCopySend, sizeof(Value), r, 0, 0, 7}, 42};
    if ((kr = mach_msg(&value, kSendMsg, sizeof value, 0, 0, 0, 0)) != 0) return fail("client", "send to R", kr);
    if (equal(mode, "exit")) {
        say("client", "done", 0);
        return 0;  // ends still holding its send right to R
    }
    for (int i = 0; equal(mode, "race") && i < 1000; ++i) {
        Value next = {{kCopySend, sizeof(Value), r, 0, 0, 7}, (unsigned)i};
        if ((kr = mach_msg(&next, kSendMsg, sizeof next, 0, 0, 0, 0)) != 0) return fail("client", "race send", kr);
        char ack;
        if (write(signal[1], "s", 1) != 1 || read(fds[0], &ack, 1) != 1) return fail("client", "race signal", i);
    }
    if (equal(mode, "suspend")) {
        const mach_port_t reply_to = mig_get_reply_port();
        m.m.task = (TaskMessage){
            {kCopySend | kComplex, sizeof(TaskMessage), decoy_port, 0, 0, kTaskId},
            1,
            mach_task_self_,
            0,
            0,
            kCopySend,
            0,
            (u64)(unsigned long)&marker};
        if ((kr = mach_msg(&m, kSendMsg, sizeof(TaskMessage), 0, 0, 0, 0)) != 0) return fail("client", "to decoy", kr);
        m.m.task = (TaskMessage){
            {kCopySend | kMakeSendOnce << 8 | kComplex, sizeof(TaskMessage), r, reply_to, 0, kTaskId},
            1,
            mach_task_self_,
            0,
            0,
            kCopySend,
            0,
            (u64)(unsigned long)&marker};
        kr = mach_msg(&m, kSendMsg | kRcvMsg | kRcvTimeout, sizeof(TaskMessage), sizeof m, reply_to, 10000, 0);
        if (kr != 0) return fail("client", "inspected", kr);
        say("client", "resumed", 0);
        say("client", "own task back", m.m.header.id == kReplyId && m.m.task.task == mach_task_self_);
        m.m.value = (Value){{kCopySend | kMakeSendOnce << 8, sizeof(Value), decoy_port, reply_to, 0, kGoId}, 0};
        kr = mach_msg(&m, kSendMsg | kRcvMsg | kRcvTimeout, sizeof(Value), sizeof m, reply_to, 10000, 0);
        if (kr != 0) return fail("client", "decoy", kr);
    }
    if (equal(mode, "crash") || equal(mode, "abort")) {
        const unsigned mask = equal(mode, "crash") ? kExcMaskBadAccess | kExcMaskCrash : kExcMaskCrash;
        kr = task_set_exception_ports(mach_task_self_, mask, r, (int)(kStateIdentity | kMachExceptionCodes),
                                      kThreadState);
        if (kr != 0) return fail("client", "exception ports", kr);
        if (equal(mode, "abort")) abort();
        *(volatile int*)16 = 1;
        return fail("client", "survived", 0);
    }
    if (equal(mode, "release") && (kr = mach_port_deallocate(mach_task_self_, r)) != 0) {
        return fail("client", "deallocate", kr);
    }
    if (equal(mode, "die")) {
        int destroyed = 0, dead = 0;
        while (!destroyed || !dead) {
            kr = mach_msg(&m, kRcvMsg | kRcvTimeout, 0, sizeof m, notify, 10000, 0);
            if (kr != 0) return fail("client", "wait for notification", kr);
            if (m.m.header.id == kNotifyPortDestroyed && !destroyed && m.m.check_in.name == r) {
                destroyed = 1;
                say("client", "destroyed", 0);
            } else if (m.m.header.id == kNotifyDeadName && !dead) {
                dead = 1;
                say("client", "dead-name", 0);
            } else {
                return fail("client", "notification", m.m.header.id);
            }
        }
        Value again = {{kCopySend, sizeof(Value), r, 0, 0, 7}, 43};
        if ((kr = mach_msg(&again, kSendMsg, sizeof again, 0, 0, 0, 0)) != 0) return fail("client", "send 43", kr);
        if ((kr = mach_msg(&m, kRcvMsg | kRcvTimeout, 0, sizeof m, r, 10000, 0)) != 0) {
            return fail("client", "receive on R", kr);
        }
        say("client", "got", (int)m.m.value.value);
    }
    if (decoy_hold >= 0) close(decoy_hold);
    char rest;
    while (read(fds[0], &rest, 1) > 0) {
    }
    say("client", "done", 0);
    return 0;
}

static int equal(const char* a, const char* b) {
    while (*a != 0 && *a == *b) ++a, ++b;
    return *a == *b;
}

static int number(const char* s) {
    int n = 0;
    while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
    return n;
}

// The client as a helper, so its end reaches the hub as a closed connection.
static int top(const char* self) {
    int fds[2];
    if (pipe(fds) != 0) return fail("top", "pipe", 0);
    char* argv[] = {(char*)self, (char*)"client", (char*)self, (char*)"exit", 0};
    pid_t helper = 0;
    if (posix_spawn(&helper, self, 0, 0, argv, 0) != 0) return fail("top", "spawn", 0);
    close(fds[1]);
    char rest;
    while (read(fds[0], &rest, 1) > 0) {
    }
    say("top", "done", 0);
    return 0;
}

int main(int argc, char** argv) {
    const char* mode = argc >= 4 ? argv[3] : "basic";
    if (argc >= 3 && equal(argv[1], "client")) return client(argv[2], mode);
    if (argc >= 3 && equal(argv[1], "server")) return server(number(argv[2]), mode, argc >= 5 ? number(argv[4]) : -1);
    if (argc >= 3 && equal(argv[1], "top")) return top(argv[2]);
    if (argc >= 6 && equal(argv[1], "decoy")) {
        return decoy(number(argv[2]), number(argv[3]), number(argv[4]), argv[5]);
    }
    return fail("handshake_probe", "usage", argc);
}
