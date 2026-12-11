// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Crashpad's child-port handshake between two processes, run by nightcap.
// "client <self>": makes R, forks, and the forked child spawns "server <fd>",
// then moves R to the server and sends one message to its own send right.
// The server checks in, waits in kevent, takes R and receives that message.

typedef unsigned mach_port_t;
typedef int kern_return_t;
typedef int pid_t;
typedef unsigned long size_t;
typedef long ssize_t;
typedef unsigned long long u64;

extern mach_port_t mach_task_self_;
extern mach_port_t bootstrap_port;
kern_return_t mach_port_allocate(mach_port_t, unsigned, mach_port_t*);
kern_return_t mach_port_extract_right(mach_port_t, mach_port_t, unsigned, mach_port_t*, unsigned*);
kern_return_t mach_port_insert_member(mach_port_t, mach_port_t, mach_port_t);
kern_return_t mach_port_request_notification(mach_port_t, mach_port_t, int, unsigned, mach_port_t, unsigned,
                                             mach_port_t*);
kern_return_t mach_msg(void*, int, unsigned, unsigned, mach_port_t, unsigned, mach_port_t);
kern_return_t bootstrap_check_in(mach_port_t, const char*, mach_port_t*);
kern_return_t bootstrap_look_up(mach_port_t, const char*, mach_port_t*);
mach_port_t mig_get_reply_port(void);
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
    kCheckInId = 10011,
    kReplyId = 10111,
    kFilterWrite = -2,
    kFilterMachPort = -8,
    kAdd = 0x1,
    kClear = 0x20,
    kEof = 0x8000,
};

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

typedef struct {
    union {
        Header header;
        CheckIn check_in;
        Value value;
    } m;
    char trailer[128];
} Buffer;

static size_t length(const char* s) {
    size_t n = 0;
    while (s[n] != 0) ++n;
    return n;
}

static void say(const char* who, const char* what, int code) {
    char digits[16];
    int n = 0;
    unsigned v = (unsigned)code;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    write(1, who, length(who));
    write(1, ": ", 2);
    write(1, what, length(what));
    write(1, " ", 1);
    while (n > 0) write(1, &digits[--n], 1);
    write(1, "\n", 1);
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

static int server(int fd) {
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
    close(fd);
    return 0;
}

static int client(const char* self) {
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
    int fds[2];
    if (pipe(fds) != 0) return fail("client", "pipe", 0);
    const pid_t forked = fork();
    if (forked == 0) {
        close(fds[0]);
        char fd[16];
        format(fd, "", (unsigned)fds[1]);
        char* argv[] = {(char*)self, (char*)"server", fd, 0};
        pid_t handler = 0;
        _exit(posix_spawn(&handler, self, 0, 0, argv, 0));  // envp null, as Crashpad's SpawnSubprocess passes
    }
    close(fds[1]);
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

int main(int argc, char** argv) {
    if (argc >= 3 && equal(argv[1], "client")) return client(argv[2]);
    if (argc >= 3 && equal(argv[1], "server")) return server(number(argv[2]));
    return fail("handshake_probe", "usage", argc);
}
