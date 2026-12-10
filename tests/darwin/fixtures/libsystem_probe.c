// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
struct timespec {
    long tv_sec;
    long tv_nsec;
};
int clock_gettime(int, struct timespec*);
int kill(int, int);
int getpid(void);
long sysconf(int);
int inet_pton(int, const char*, void*);
struct rlimit {
    unsigned long long cur, max;
};
int getrlimit(int, struct rlimit*);
int setrlimit(int, const struct rlimit*);
// The leading fields of Darwin's FILE, which its inline getc/putc macros use.
typedef struct {
    unsigned char* p;
    int r;
    int w;
} FILE;
extern FILE* __stdoutp;
FILE* fopen(const char*, const char*);
int fclose(FILE*);
int fprintf(FILE*, const char*, ...);
int fputs(const char*, FILE*);
char* fgets(char*, int, FILE*);
int fgetc(FILE*);
size_t fwrite(const void*, size_t, size_t, FILE*);
int fseek(FILE*, long, int);
long ftell(FILE*);
int feof(FILE*);
int fileno(FILE*);
int __srget(FILE*);
int __swbuf(int, FILE*);
int strcmp(const char*, const char*);
// Darwin's __sgetc and the buffered half of __sputc.
#define darwin_getc(f) (--(f)->r < 0 ? __srget(f) : (int)(*(f)->p++))
#define darwin_putc(c, f) (--(f)->w >= 0 ? (int)(*(f)->p++ = (c)) : __swbuf((c), (f)))
// Darwin socket layouts and numbers.
struct sockaddr_in6 {
    unsigned char len, family;
    unsigned short port;
    unsigned flowinfo;
    unsigned char addr[16];
    unsigned scope;
};
struct iovec {
    void* base;
    size_t len;
};
struct msghdr {
    void* name;
    unsigned namelen;
    struct iovec* iov;
    int iovlen;
    void* control;
    unsigned controllen;
    int flags;
};
struct cmsghdr {
    unsigned len;
    int level, type;
};
struct addrinfo {
    int flags, family, socktype, protocol;
    unsigned addrlen;
    char* canonname;
    unsigned char* addr;
    struct addrinfo* next;
};
struct ifaddrs {
    struct ifaddrs* next;
    char* name;
    unsigned flags;
    unsigned char *addr, *netmask, *dstaddr;
    void* data;
};
struct darwin_timeval {
    long sec;
    int usec;
    int padding;
};
enum {
    D_AF_UNIX = 1,
    D_AF_INET = 2,
    D_AF_LINK = 18,
    D_AF_INET6 = 30,
    D_SOCK_STREAM = 1,
    D_SOCK_DGRAM = 2,
    D_SOL_SOCKET = 0xffff,
    D_SO_RCVTIMEO = 0x1006,
    D_SO_TYPE = 0x1008,
    D_SO_NOSIGPIPE = 0x1022,
    D_SCM_RIGHTS = 1,
    D_IFF_LOOPBACK = 8,
    D_IFT_LOOP = 24
};
int socket(int, int, int);
int socketpair(int, int, int, int*);
int bind(int, const void*, unsigned);
int getsockname(int, void*, unsigned*);
int setsockopt(int, int, int, const void*, unsigned);
int getsockopt(int, int, int, void*, unsigned*);
long sendto(int, const void*, size_t, int, const void*, unsigned);
long sendmsg(int, const struct msghdr*, int);
long recvmsg(int, struct msghdr*, int);
int close(int);
int dup2(int, int);
long write(int, const void*, size_t);
int getaddrinfo(const char*, const char*, const struct addrinfo*, struct addrinfo**);
void freeaddrinfo(struct addrinfo*);
int getnameinfo(const void*, unsigned, char*, unsigned, char*, unsigned, int);
int getifaddrs(struct ifaddrs**);
void freeifaddrs(struct ifaddrs*);
// Darwin signal and context layouts.
struct d_sigaction {
    void* handler;
    unsigned mask;
    int flags;
};
struct d_siginfo {
    int signo, err, code, pid;
    unsigned uid;
    int status;
    void* addr;
    void* value;
    long band;
    unsigned long pad[7];
};
struct d_thread_state {
    unsigned long rax, rbx, rcx, rdx, rdi, rsi, rbp, rsp, r8, r9, r10, r11, r12, r13, r14, r15, rip, rflags, cs, fs, gs;
};
struct d_mcontext {
    unsigned short trapno, cpu;
    unsigned err;
    unsigned long faultvaddr;
    struct d_thread_state ss;
    unsigned char fs[524];
};
struct d_ucontext {
    int onstack;
    unsigned sigmask;
    void* ss_sp;
    size_t ss_size;
    int ss_flags;
    struct d_ucontext* link;
    size_t mcsize;
    struct d_mcontext* mcontext;
    struct d_mcontext data;
};
typedef int jmp_buf[37];
enum {
    D_SIGSEGV = 11,
    D_SIGUSR1 = 30,
    D_SIGUSR2 = 31,
    D_SIG_BLOCK = 1,
    D_SIG_SETMASK = 3,
    D_SA_SIGINFO = 0x40,
    D_SI_USER = 0x10001,
    D_SEGV_MAPERR = 1
};
#define D_BIT(sig) (1u << ((sig) - 1))
int sigaction(int, const struct d_sigaction*, struct d_sigaction*);
void (*signal(int, void (*)(int)))(int);
int sigprocmask(int, const unsigned*, unsigned*);
int pthread_sigmask(int, const unsigned*, unsigned*);
int raise(int);
__attribute__((returns_twice)) int setjmp(jmp_buf);
__attribute__((noreturn)) void longjmp(jmp_buf, int);
__attribute__((returns_twice)) int _setjmp(jmp_buf);
__attribute__((noreturn)) void _longjmp(jmp_buf, int);
__attribute__((returns_twice)) int getcontext(struct d_ucontext*);
int setcontext(const struct d_ucontext*);
void makecontext(struct d_ucontext*, void (*)(void), int, ...);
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
// Writes through every path, reads it back; 0 on success, else the failing step.
int probe_stdio_round_trip(const char* path) {
    FILE* f = fopen(path, "w+");
    if (!f) return 1;
    if (fprintf(f, "%d-%s", 42, "ab") != 5 || fputs("cd", f) < 0) return 2;
    darwin_putc('\n', f);
    if (ftell(f) != 8 || fseek(f, 0, 0) != 0) return 3;
    char line[16];
    if (!fgets(line, sizeof line, f) || strcmp(line, "42-abcd\n") != 0) return 4;
    if (fseek(f, 0, 0) != 0 || fgetc(f) != '4' || fgetc(f) != '2') return 5;
    fseek(f, 0, 2);
    if (fgetc(f) != -1 || !feof(f)) return 6;
    if (fclose(f) != 0) return 7;
    return fileno(__stdoutp) == 1 ? 0 : 8;
}
// UDP to itself over ::1; 0 on success, else the failing step.
int probe_udp6_loopback(void) {
    int s = socket(D_AF_INET6, D_SOCK_DGRAM, 0);
    if (s < 0) return 1;
    struct sockaddr_in6 self = {28, D_AF_INET6};
    self.addr[15] = 1;
    if (bind(s, &self, 28) != 0) return 2;
    unsigned length = sizeof self;
    if (getsockname(s, &self, &length) != 0 || length != 28 || self.len != 28 || self.family != D_AF_INET6) return 3;
    // Garbage in the padding after tv_usec must not reach the host.
    struct darwin_timeval timeout = {1, 0, 0x7fffffff};
    if (setsockopt(s, D_SOL_SOCKET, D_SO_RCVTIMEO, &timeout, sizeof timeout) != 0) return 4;
    struct darwin_timeval read_back = {0, -1, 0};
    length = sizeof read_back;
    if (getsockopt(s, D_SOL_SOCKET, D_SO_RCVTIMEO, &read_back, &length) != 0 || read_back.sec != 1 ||
        read_back.usec != 0)
        return 5;
    int on = 1, type = 0;
    length = sizeof type;
    if (setsockopt(s, D_SOL_SOCKET, D_SO_NOSIGPIPE, &on, sizeof on) != 0) return 6;
    if (getsockopt(s, D_SOL_SOCKET, D_SO_TYPE, &type, &length) != 0 || type != D_SOCK_DGRAM) return 7;
    if (sendto(s, "hi", 2, 0, &self, 28) != 2) return 8;
    char buffer[4];
    struct iovec iov = {buffer, sizeof buffer};
    struct sockaddr_in6 from = {0};
    struct msghdr message = {&from, sizeof from, &iov, 1, 0, 0, 0};
    if (recvmsg(s, &message, 0) != 2 || message.namelen != 28 || from.family != D_AF_INET6 || from.port != self.port)
        return 9;
    close(s);
    return 0;
}

// SO_NOSIGPIPE belongs to the socket, so a duplicate shares it and a new
// socket on a reused descriptor doesn't. Returns the write's Darwin errno
// (EPIPE is 32, with no SIGPIPE), else a negative step.
int probe_nosigpipe_dup(void) {
    int pair[2], on = 1, read_back = 0;
    unsigned length = sizeof read_back;
    if (socketpair(D_AF_UNIX, D_SOCK_STREAM, 0, pair) != 0) return -1;
    if (setsockopt(pair[0], D_SOL_SOCKET, D_SO_NOSIGPIPE, &on, sizeof on) != 0) return -2;
    const int copy = dup2(pair[0], 200);
    if (copy != 200) return -3;
    if (getsockopt(copy, D_SOL_SOCKET, D_SO_NOSIGPIPE, &read_back, &length) != 0 || read_back != 1) return -4;
    close(pair[1]);
    *__error() = 0;
    const long written = write(copy, "x", 1);
    const int error = *__error();
    close(copy);
    close(pair[0]);
    if (socketpair(D_AF_UNIX, D_SOCK_STREAM, 0, pair) != 0 || dup2(pair[0], 200) != 200) return -5;
    length = sizeof read_back;
    if (getsockopt(200, D_SOL_SOCKET, D_SO_NOSIGPIPE, &read_back, &length) != 0 || read_back != 0) return -6;
    close(200);
    close(pair[0]);
    close(pair[1]);
    return written == -1 ? error : -7;
}

// Closed sockets' entries are pruned once 64 accumulate; a live one keeps its
// setting through that. 0 on success.
int probe_nosigpipe_prune(void) {
    int keep[2], on = 1, read_back = 0;
    unsigned length = sizeof read_back;
    if (socketpair(D_AF_UNIX, D_SOCK_STREAM, 0, keep) != 0) return 1;
    if (setsockopt(keep[0], D_SOL_SOCKET, D_SO_NOSIGPIPE, &on, sizeof on) != 0) return 2;
    for (int i = 0; i < 200; ++i) {
        int pair[2];
        if (socketpair(D_AF_UNIX, D_SOCK_STREAM, 0, pair) != 0) return 3;
        if (setsockopt(pair[0], D_SOL_SOCKET, D_SO_NOSIGPIPE, &on, sizeof on) != 0) return 4;
        close(pair[0]);
        close(pair[1]);
    }
    if (getsockopt(keep[0], D_SOL_SOCKET, D_SO_NOSIGPIPE, &read_back, &length) != 0 || read_back != 1) return 5;
    close(keep[0]);
    close(keep[1]);
    return 0;
}

// Sends a descriptor over a socket pair with a Darwin SCM_RIGHTS message.
int probe_pass_fd(void) {
    int pair[2];
    if (socketpair(D_AF_UNIX, D_SOCK_STREAM, 0, pair) != 0) return 1;
    struct {
        struct cmsghdr header;
        int fd;
    } out = {{16, D_SOL_SOCKET, D_SCM_RIGHTS}, pair[0]}, in = {{0}, -1};
    char byte = 'x';
    struct iovec iov = {&byte, 1};
    struct msghdr message = {0, 0, &iov, 1, &out, sizeof out, 0};
    if (sendmsg(pair[0], &message, 0) != 1) return 2;
    message.control = &in;
    message.controllen = sizeof in;
    if (recvmsg(pair[1], &message, 0) != 1) return 3;
    if (message.controllen != 16 || in.header.len != 16 || in.header.level != D_SOL_SOCKET ||
        in.header.type != D_SCM_RIGHTS)
        return 4;
    if (in.fd < 0 || in.fd == pair[0]) return 5;
    close(in.fd);
    close(pair[0]);
    close(pair[1]);
    return 0;
}

int probe_numeric_lookup(void) {
    struct addrinfo hints = {4 | 0x1000, D_AF_INET, D_SOCK_STREAM};  // AI_NUMERICHOST | AI_NUMERICSERV
    struct addrinfo* result = 0;
    if (getaddrinfo("127.0.0.1", "80", &hints, &result) != 0 || !result) return 1;
    const unsigned char* a = result->addr;
    if (result->family != D_AF_INET || result->socktype != D_SOCK_STREAM || result->addrlen != 16 || a[0] != 16 ||
        a[1] != D_AF_INET || a[2] != 0 || a[3] != 80 || result->canonname)
        return 2;
    char host[32], service[8];
    // NI_NUMERICHOST | NI_NUMERICSERV
    if (getnameinfo(a, 16, host, sizeof host, service, sizeof service, 2 | 8) != 0) return 3;
    freeaddrinfo(result);
    if (strcmp(host, "127.0.0.1") != 0 || strcmp(service, "80") != 0) return 4;
    // A zero socktype means any.
    hints.socktype = 0;
    if (getaddrinfo("127.0.0.1", "80", &hints, &result) != 0 || !result) return 5;
    freeaddrinfo(result);
    return 0;
}

// Bit 0: a loopback IPv4 address; bit 1: a loopback AF_LINK entry.
int probe_loopback_interfaces(void) {
    struct ifaddrs* list;
    if (getifaddrs(&list) != 0) return -1;
    int found = 0;
    for (struct ifaddrs* i = list; i; i = i->next) {
        if (!(i->flags & D_IFF_LOOPBACK) || !i->addr) continue;
        if (i->addr[1] == D_AF_INET && i->addr[0] == 16) found |= 1;
        if (i->addr[1] == D_AF_LINK && i->addr[4] == D_IFT_LOOP) found |= 2;
    }
    freeifaddrs(list);
    return found;
}

unsigned probe_sigprocmask(int how, unsigned set) {
    unsigned old = 0;
    return sigprocmask(how, &set, &old) == 0 ? old : 0xdeadu;
}

static volatile int usr1_seen;

static void on_usr1(int sig, struct d_siginfo* info, struct d_ucontext* uc) {
    int ok = sig == D_SIGUSR1 && info->signo == D_SIGUSR1 && info->code == D_SI_USER && uc->mcsize == 712 &&
             uc->mcontext && uc->mcontext->ss.rsp != 0;
    // uc_sigmask is the mask from before delivery.
    usr1_seen = ok && (uc->sigmask & D_BIT(D_SIGUSR1)) == 0 ? 1 : 2;
}

int probe_signal_delivery(void) {
    struct d_sigaction act = {(void*)on_usr1, D_BIT(D_SIGUSR2), D_SA_SIGINFO}, old, now;
    if (sigaction(D_SIGUSR1, &act, &old) != 0) return 1;
    if (old.handler != 0) return 2;
    if (sigaction(D_SIGUSR1, 0, &now) != 0 || now.handler != (void*)on_usr1 || now.mask != D_BIT(D_SIGUSR2) ||
        now.flags != D_SA_SIGINFO)
        return 3;
    raise(D_SIGUSR1);
    if (sigaction(D_SIGUSR1, &old, 0) != 0) return 4;
    if (usr1_seen != 1) return 10 + usr1_seen;
    if (signal(D_SIGUSR1, (void (*)(int))1) != 0 || signal(D_SIGUSR1, 0) != (void (*)(int))1) return 5;
    // SIG_IGN with SA_SIGINFO is still SIG_IGN.
    struct d_sigaction ignore = {(void*)1, 0, D_SA_SIGINFO};
    if (sigaction(D_SIGUSR1, &ignore, 0) != 0 || sigaction(D_SIGUSR1, 0, &now) != 0) return 6;
    sigaction(D_SIGUSR1, &old, 0);
    if (now.handler != (void*)1) return 7;
    return 0;
}

int pthread_create(void**, const void*, void* (*)(void*), void*);
int pthread_join(void*, void**);

static volatile int race_seen;
static volatile int race_stop;

static void on_race(int sig) { race_seen += sig == D_SIGUSR2; }

static void* toggle_race(void* unused) {
    struct d_sigaction on = {(void*)on_race, 0, 0}, off = {0, 0, 0};
    while (!race_stop) {
        sigaction(D_SIGUSR2, &on, 0);
        sigaction(D_SIGUSR2, &off, 0);
    }
    return unused;
}

// Raises SIGUSR2 n times while another thread swaps its action; returns how
// many reached the Darwin handler.
int probe_signal_race(int n) {
    void* thread;
    race_seen = 0;
    race_stop = 0;
    if (pthread_create(&thread, 0, toggle_race, 0) != 0) return -1;
    for (int i = 0; i < n; ++i) raise(D_SIGUSR2);
    race_stop = 1;
    pthread_join(thread, 0);
    return race_seen;
}

static jmp_buf segv_jump;
static volatile int segv_ok;

static void segv_recover(int value) { longjmp(segv_jump, value); }

static void on_segv(int sig, struct d_siginfo* info, struct d_ucontext* uc) {
    struct d_mcontext* mc = uc->mcontext;
    segv_ok = sig == D_SIGSEGV && info->addr == (void*)16 && info->code == D_SEGV_MAPERR && mc->faultvaddr == 16;
    // Resume in segv_recover(7), on a fresh frame below the red zone.
    mc->ss.rdi = 7;
    mc->ss.rsp = ((mc->ss.rsp - 256) & ~15ul) - 8;
    mc->ss.rip = (unsigned long)segv_recover;
}

int probe_segv_context(void) {
    struct d_sigaction act = {(void*)on_segv, 0, D_SA_SIGINFO}, old;
    if (sigaction(D_SIGSEGV, &act, &old) != 0) return -1;
    int value = setjmp(segv_jump);
    if (value == 0) {
        *(volatile int*)16 = 1;
        return -2;
    }
    sigaction(D_SIGSEGV, &old, 0);
    unsigned mask = 0;
    sigprocmask(D_SIG_BLOCK, 0, &mask);
    if (!segv_ok) return -3;
    if (mask & D_BIT(D_SIGSEGV)) return -4;
    return value;
}

int probe_setjmp(void) {
    static jmp_buf jump;
    unsigned usr2 = D_BIT(D_SIGUSR2), mask = 0;
    int value = setjmp(jump);
    if (value == 0) {
        sigprocmask(D_SIG_BLOCK, &usr2, 0);
        longjmp(jump, 0);
    }
    sigprocmask(D_SIG_BLOCK, 0, &mask);
    if (value != 1 || (mask & usr2)) return 1;
    // _setjmp leaves the mask alone.
    value = _setjmp(jump);
    if (value == 0) {
        sigprocmask(D_SIG_BLOCK, &usr2, 0);
        _longjmp(jump, 5);
    }
    sigprocmask(D_SIG_BLOCK, 0, &mask);
    int still_blocked = (mask & usr2) != 0;
    sigprocmask(2, &usr2, 0);
    return value == 5 && still_blocked ? 0 : 2;
}

// The client's fibers: getcontext and makecontext, started with setcontext,
// then switched with _setjmp and _longjmp.
static struct d_ucontext fiber, back;
static jmp_buf main_jump, fiber_jump;
static volatile int trace;

static void fiber_main(int a, int b) {
    trace = a * 10 + b + (((unsigned long)__builtin_frame_address(0) & 15) ? 1000 : 0);
    if (_setjmp(fiber_jump) == 0) _longjmp(main_jump, 1);
    trace += 100;
    _longjmp(main_jump, 2);
}

static void fiber_return(void) { trace += 1000; }

int probe_fiber(void) {
    static char stack[2][32768] __attribute__((aligned(16)));
    if (getcontext(&fiber) != 0) return 1;
    if (fiber.mcontext != &fiber.data || fiber.mcsize != 712) return 2;
    fiber.ss_sp = stack[0];
    fiber.ss_size = sizeof stack[0];
    fiber.link = 0;
    makecontext(&fiber, (void (*)(void))fiber_main, 2, 4, 2);
    int step = _setjmp(main_jump);
    if (step == 0) setcontext(&fiber);
    if (step == 1) {
        if (trace != 42) return 3;
        step = _setjmp(main_jump);
        if (step == 0) _longjmp(fiber_jump, 1);
    }
    if (step != 2 || trace != 142) return 4;
    // A function that returns resumes uc_link.
    volatile int resumed = 0;
    getcontext(&back);
    if (!resumed) {
        resumed = 1;
        getcontext(&fiber);
        fiber.ss_sp = stack[1];
        fiber.ss_size = sizeof stack[1];
        fiber.link = &back;
        makecontext(&fiber, fiber_return, 0);
        setcontext(&fiber);
        return 5;
    }
    return trace == 1142 ? 0 : 6;
}

// Calls macOS answers without following a null buffer or stream: stdio checks the size first, and the
// kernel reports EFAULT.
int probe_null_buffers(void) {
    enum { kEfault = 14, kRlimitNofile = 8 };
    char buffer[4];
    if (fgets(buffer, 0, 0) != 0) return 1;
    if (fwrite(buffer, 1, 0, 0) != 0) return 2;
    if (getrlimit(kRlimitNofile, 0) != -1 || *__error() != kEfault) return 3;
    if (setrlimit(kRlimitNofile, 0) != -1 || *__error() != kEfault) return 4;
    if (sendmsg(-1, 0, 0) != -1 || *__error() != kEfault) return 5;
    if (recvmsg(-1, 0, 0) != -1 || *__error() != kEfault) return 6;
    return 0;
}

int main(void) { return 0; }
