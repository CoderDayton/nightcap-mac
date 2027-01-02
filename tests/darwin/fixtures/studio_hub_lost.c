// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Two Studio windows that stay open while studio_hub_lost.sh ends the process between them, over and over. The second
// hands the first a receive right and keeps a send right to it, as a window and its crash handler do, then sends the
// numbers up to kLast. The first has to get the last number, and no-senders only after it.

typedef unsigned mach_port_t;

extern int printf(const char*, ...);
extern int fflush(void*);
extern int posix_spawn(int*, const char*, const void*, const void*, char* const*, char* const*);
extern int waitpid(int, int*, int);
extern int usleep(unsigned int);
extern mach_port_t mach_task_self_;
extern mach_port_t bootstrap_port;
extern int bootstrap_check_in(mach_port_t, const char*, mach_port_t*);
extern int bootstrap_look_up(mach_port_t, const char*, mach_port_t*);
extern int mach_port_allocate(mach_port_t, unsigned, mach_port_t*);
extern int mach_port_deallocate(mach_port_t, mach_port_t);
extern int mach_port_extract_right(mach_port_t, mach_port_t, unsigned, mach_port_t*, unsigned*);
extern int mach_port_request_notification(mach_port_t, mach_port_t, int, unsigned, mach_port_t, unsigned, mach_port_t*);
extern int mach_msg(void*, int, unsigned, unsigned, mach_port_t, unsigned, mach_port_t);

enum {
    kRightReceive = 1,
    kMoveReceive = 16,
    kCopySend = 19,
    kMakeSend = 20,
    kMakeSendOnce = 21,
    kSendMsg = 1,
    kRcvMsg = 2,
    kRcvTimeout = 0x100,
    kNotifyNoSenders = 0x46,
    kHandOver = 1000,
    kNumber = 1001,
    kLast = 120,
};

typedef struct {
    unsigned bits, size;
    mach_port_t remote, local, voucher;
    int id;
} Header;

typedef struct {
    Header header;
    unsigned count;
    mach_port_t name;
    unsigned pad1;
    unsigned short pad2;
    unsigned char disposition, type;
} HandOver;

typedef struct {
    Header header;
    int value;
} Number;

typedef union {
    Header header;
    HandOver hand_over;
    Number number;
    char room[512];
} Received;

static const char kFirst[] = "nightcap.test.hub.first";
static const char kSecond[] = "nightcap.test.hub.second";

static int stopped(const char* at, int error) {
    printf("stopped: %s=%d.\n", at, error);
    fflush(0);
    return 1;
}

static int receive(mach_port_t port, Received* in) {
    return mach_msg(in, kRcvMsg | kRcvTimeout, 0, sizeof *in, port, 30000, 0);
}

static int first(char* program, char** envp) {
    mach_port_t service = 0, previous = 0;
    printf("first: checks in=%d.\n", bootstrap_check_in(bootstrap_port, kFirst, &service));
    fflush(0);
    char* copy[] = {program, "second", 0};
    int pid = 0, status = 0;
    if (posix_spawn(&pid, program, 0, 0, copy, envp) != 0) return 1;
    Received in;
    int error = receive(service, &in);
    if (error != 0) return stopped("receives the right", error);
    if (in.header.id != kHandOver) return stopped("received instead", in.header.id);
    const mach_port_t handed = in.hand_over.name;
    error =
        mach_port_request_notification(mach_task_self_, handed, kNotifyNoSenders, 0, service, kMakeSendOnce, &previous);
    if (error != 0) return stopped("asks for no senders", error);
    int last = 0, count = 0;
    while (receive(handed, &in) == 0 && in.header.id == kNumber) {
        last = in.number.value;
        ++count;
        if (last == kLast) break;
    }
    printf("first: last=%d.\n", last);
    // A few are lost with the process that had them.
    printf("first: most came=%d.\n", count > kLast * 3 / 4);
    const int told = receive(service, &in);
    printf("first: told=%d of no senders=%d.\n", told, in.header.id == kNotifyNoSenders);
    mach_port_t other = 0;
    printf("first: finds second=%d.\n", bootstrap_look_up(bootstrap_port, kSecond, &other));
    fflush(0);
    waitpid(pid, &status, 0);
    return 0;
}

static int second(void) {
    mach_port_t service = 0, own = 0, port = 0, right = 0;
    unsigned type = 0;
    int error = bootstrap_look_up(bootstrap_port, kFirst, &service);
    if (error != 0) return stopped("looks up", error);
    if ((error = bootstrap_check_in(bootstrap_port, kSecond, &own)) != 0) return stopped("checks in", error);
    if ((error = mach_port_allocate(mach_task_self_, kRightReceive, &port)) != 0) return stopped("allocates", error);
    if ((error = mach_port_extract_right(mach_task_self_, port, kMakeSend, &right, &type)) != 0)
        return stopped("makes a send right", error);
    HandOver give = {{0x80000000u | kCopySend, sizeof give, service, 0, 0, kHandOver}, 1, port, 0, 0, kMoveReceive, 0};
    if ((error = mach_msg(&give, kSendMsg, sizeof give, 0, 0, 0, 0)) != 0) return stopped("hands over", error);
    int failed = 0;
    for (int i = 1; i <= kLast; ++i) {
        Number number = {{kCopySend, sizeof number, port, 0, 0, kNumber}, i};
        if (mach_msg(&number, kSendMsg, sizeof number, 0, 0, 0, 0) != 0) ++failed;
        if (i == 5) {
            printf("second: talking.\n");
            fflush(0);
        }
        usleep(100000);
    }
    printf("second: failed=%d.\n", failed);
    mach_port_t again = 0;
    printf("second: finds first=%d.\n", bootstrap_look_up(bootstrap_port, kFirst, &again));
    fflush(0);
    usleep(500000);
    mach_port_deallocate(mach_task_self_, port);
    for (int i = 0; i < 20; ++i) usleep(100000);
    return 0;
}

int main(int argc, char** argv, char** envp) { return argc > 1 ? second() : first(argv[0], envp); }
