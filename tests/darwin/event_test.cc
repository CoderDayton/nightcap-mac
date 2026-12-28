// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <fcntl.h>
#include <netinet/in.h>
#include <pty.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#include "darwin/generated/abi.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;
using Kevent = abi::kevent;

Kevent change(std::uint64_t ident, int filter, int flags, std::uint32_t fflags = 0, std::int64_t data = 0,
              void* udata = nullptr) {
    Kevent k{};
    k.ident = ident;
    k.filter = static_cast<std::int16_t>(filter);
    k.flags = static_cast<std::uint16_t>(flags);
    k.fflags = fflags;
    k.data = data;
    k.udata = udata;
    return k;
}

class DarwinEvent : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("event_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static int error() { return fn<int (*)()>("_probe_errno")(); }
    static int darwin_close(int fd) { return fn<int (*)(int)>("_probe_close")(fd); }
    static int kqueue() { return fn<int (*)()>("_probe_kqueue")(); }
    static int kevent(int kq, const Kevent* changes, int nchanges, Kevent* events, int nevents,
                      const timespec* timeout) {
        return fn<int (*)(int, const Kevent*, int, Kevent*, int, const timespec*)>("_probe_kevent")(
            kq, changes, nchanges, events, nevents, timeout);
    }
    // Applies one change without collecting events; 0 or its error.
    int apply(const Kevent& c) { return kevent(kq_, &c, 1, nullptr, 0, &kZero) < 0 ? error() : 0; }
    int poll(Kevent* out, int count, const timespec* timeout = &kZero) {
        return kevent(kq_, nullptr, 0, out, count, timeout);
    }

    void SetUp() override {
        kq_ = kqueue();
        ASSERT_GE(kq_, 0);
    }
    void TearDown() override { EXPECT_EQ(darwin_close(kq_), 0); }

    static constexpr timespec kZero{};
    static constexpr timespec kSecond{1, 0};
    static inline loader::Linker* linker_ = nullptr;
    int kq_ = -1;
};

TEST_F(DarwinEvent, ReadAndWriteOnAPipeAreLevelTriggered) {
    int fds[2];
    ASSERT_EQ(::pipe2(fds, O_CLOEXEC | O_NONBLOCK), 0);
    int tag = 0;
    ASSERT_EQ(
        apply(change(static_cast<std::uint64_t>(fds[0]), abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD, 0, 0, &tag)), 0);
    Kevent out[4]{};
    EXPECT_EQ(poll(out, 4), 0);
    ASSERT_EQ(::write(fds[1], "abc", 3), 3);
    ASSERT_EQ(poll(out, 4, &kSecond), 1);
    EXPECT_EQ(out[0].ident, static_cast<std::uint64_t>(fds[0]));
    EXPECT_EQ(out[0].filter, abi::DARWIN_EVFILT_READ);
    EXPECT_EQ(out[0].data, 3);
    EXPECT_EQ(out[0].udata, &tag);
    EXPECT_EQ(poll(out, 4), 1);  // still readable

    ASSERT_EQ(apply(change(static_cast<std::uint64_t>(fds[1]), abi::DARWIN_EVFILT_WRITE, abi::DARWIN_EV_ADD)), 0);
    ASSERT_EQ(poll(out, 4), 2);
    const Kevent& write_event = out[0].filter == abi::DARWIN_EVFILT_WRITE ? out[0] : out[1];
    EXPECT_EQ(write_event.filter, abi::DARWIN_EVFILT_WRITE);
    EXPECT_GT(write_event.data, 0);
    ASSERT_EQ(apply(change(static_cast<std::uint64_t>(fds[1]), abi::DARWIN_EVFILT_WRITE, abi::DARWIN_EV_DELETE)), 0);

    ::close(fds[1]);
    ASSERT_EQ(poll(out, 4), 1);
    EXPECT_TRUE(out[0].flags & abi::DARWIN_EV_EOF);
    EXPECT_EQ(darwin_close(fds[0]), 0);
}

TEST_F(DarwinEvent, OneshotClearAndDispatch) {
    int fds[2];
    ASSERT_EQ(::pipe2(fds, O_CLOEXEC | O_NONBLOCK), 0);
    const auto read_end = static_cast<std::uint64_t>(fds[0]);
    Kevent out[2]{};
    ASSERT_EQ(::write(fds[1], "x", 1), 1);

    ASSERT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD | abi::DARWIN_EV_ONESHOT)), 0);
    EXPECT_EQ(poll(out, 2), 1);
    EXPECT_EQ(poll(out, 2), 0);
    EXPECT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_DELETE)), abi::DARWIN_ENOENT);

    ASSERT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR)), 0);
    EXPECT_EQ(poll(out, 2), 1);
    EXPECT_EQ(poll(out, 2), 0);  // nothing new
    ASSERT_EQ(::write(fds[1], "y", 1), 1);
    EXPECT_EQ(poll(out, 2), 1);
    ASSERT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_DELETE)), 0);

    ASSERT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD | abi::DARWIN_EV_DISPATCH)), 0);
    EXPECT_EQ(poll(out, 2), 1);
    EXPECT_EQ(poll(out, 2), 0);  // disabled after delivery
    ASSERT_EQ(apply(change(read_end, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ENABLE)), 0);
    EXPECT_EQ(poll(out, 2), 1);
    ::close(fds[1]);
    EXPECT_EQ(darwin_close(fds[0]), 0);
}

TEST_F(DarwinEvent, Timers) {
    ASSERT_EQ(apply(change(1, abi::DARWIN_EVFILT_TIMER, abi::DARWIN_EV_ADD, abi::DARWIN_NOTE_USECONDS, 5000)), 0);
    Kevent out[2]{};
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_EQ(out[0].ident, 1u);
    EXPECT_GE(out[0].data, 1);
    ASSERT_EQ(poll(out, 2, &kSecond), 1);  // periodic
    ASSERT_EQ(apply(change(1, abi::DARWIN_EVFILT_TIMER, abi::DARWIN_EV_DELETE)), 0);

    ASSERT_EQ(apply(change(2, abi::DARWIN_EVFILT_TIMER, abi::DARWIN_EV_ADD | abi::DARWIN_EV_ONESHOT, 0, 1)), 0);
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_EQ(out[0].ident, 2u);
    const timespec short_wait{0, 20'000'000};
    EXPECT_EQ(poll(out, 2, &short_wait), 0);
    EXPECT_EQ(apply(change(3, abi::DARWIN_EVFILT_TIMER, abi::DARWIN_EV_ADD, 0, -1)), abi::DARWIN_EINVAL);
}

TEST_F(DarwinEvent, UserEventsWakeAWaiter) {
    // As the client does: ident 42, EV_ADD|EV_ENABLE|EV_CLEAR, then NOTE_TRIGGER with EV_CLEAR.
    ASSERT_EQ(
        apply(change(42, abi::DARWIN_EVFILT_USER, abi::DARWIN_EV_ADD | abi::DARWIN_EV_ENABLE | abi::DARWIN_EV_CLEAR)),
        0);
    Kevent out[2]{};
    EXPECT_EQ(poll(out, 2), 0);
    std::thread trigger([&] {
        attach_thread();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const Kevent t = change(42, abi::DARWIN_EVFILT_USER, abi::DARWIN_EV_CLEAR,
                                abi::DARWIN_NOTE_TRIGGER | abi::DARWIN_NOTE_FFCOPY | 5);
        EXPECT_EQ(kevent(kq_, &t, 1, nullptr, 0, nullptr), 0);
    });
    const timespec wait{5, 0};
    ASSERT_EQ(poll(out, 2, &wait), 1);
    trigger.join();
    EXPECT_EQ(out[0].ident, 42u);
    EXPECT_EQ(out[0].fflags, 5u);
    EXPECT_EQ(poll(out, 2), 0);  // EV_CLEAR reset it
}

TEST_F(DarwinEvent, ProcessExit) {
    char* argv[] = {const_cast<char*>("sh"), const_cast<char*>("-c"), const_cast<char*>("sleep 0.05; exit 3"), nullptr};
    pid_t pid = 0;
    ASSERT_EQ(::posix_spawn(&pid, "/bin/sh", nullptr, nullptr, argv, environ), 0);
    ASSERT_EQ(
        apply(change(static_cast<std::uint64_t>(pid), abi::DARWIN_EVFILT_PROC,
                     abi::DARWIN_EV_ADD | abi::DARWIN_EV_ONESHOT, abi::DARWIN_NOTE_EXIT | abi::DARWIN_NOTE_EXITSTATUS)),
        0);
    Kevent out[2]{};
    const timespec wait{5, 0};
    ASSERT_EQ(poll(out, 2, &wait), 1);
    EXPECT_TRUE(out[0].fflags & abi::DARWIN_NOTE_EXIT);
    EXPECT_TRUE(out[0].flags & abi::DARWIN_EV_EOF);
    EXPECT_EQ(out[0].data, 3 << 8);
    int status = 0;
    EXPECT_EQ(::waitpid(pid, &status, 0), pid);  // not reaped by the knote
    EXPECT_EQ(apply(change(0x7ffffff0, abi::DARWIN_EVFILT_PROC, abi::DARWIN_EV_ADD, abi::DARWIN_NOTE_EXIT)),
              abi::DARWIN_ESRCH);
}

TEST_F(DarwinEvent, BlockedSignals) {
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    ASSERT_EQ(pthread_sigmask(SIG_BLOCK, &set, &old), 0);
    ASSERT_EQ(apply(change(abi::DARWIN_SIGUSR1, abi::DARWIN_EVFILT_SIGNAL, abi::DARWIN_EV_ADD)), 0);
    ASSERT_EQ(::pthread_kill(pthread_self(), SIGUSR1), 0);
    Kevent out[2]{};
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_EQ(out[0].ident, static_cast<std::uint64_t>(abi::DARWIN_SIGUSR1));
    EXPECT_EQ(out[0].data, 1);
    EXPECT_EQ(apply(change(0, abi::DARWIN_EVFILT_SIGNAL, abi::DARWIN_EV_ADD)), abi::DARWIN_EINVAL);
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
}

TEST_F(DarwinEvent, VnodeNotes) {
    char path[] = "/tmp/nightcap-vnode-XXXXXX";
    const int fd = ::mkstemp(path);
    ASSERT_GE(fd, 0);
    const std::uint32_t notes = abi::DARWIN_NOTE_WRITE | abi::DARWIN_NOTE_EXTEND | abi::DARWIN_NOTE_DELETE |
                                abi::DARWIN_NOTE_ATTRIB | abi::DARWIN_NOTE_RENAME;
    ASSERT_EQ(apply(change(static_cast<std::uint64_t>(fd), abi::DARWIN_EVFILT_VNODE,
                           abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR, notes)),
              0);
    Kevent out[2]{};
    EXPECT_EQ(poll(out, 2), 0);
    ASSERT_EQ(::write(fd, "data", 4), 4);
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_EQ(out[0].fflags, abi::DARWIN_NOTE_WRITE | abi::DARWIN_NOTE_EXTEND);
    const std::string moved = std::string(path) + ".moved";
    ASSERT_EQ(::rename(path, moved.c_str()), 0);
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_EQ(out[0].fflags, abi::DARWIN_NOTE_RENAME);
    ASSERT_EQ(::unlink(moved.c_str()), 0);
    ASSERT_EQ(poll(out, 2, &kSecond), 1);
    EXPECT_TRUE(out[0].fflags & abi::DARWIN_NOTE_DELETE);
    EXPECT_EQ(darwin_close(fd), 0);
}

TEST_F(DarwinEvent, ErrorsAndReceipts) {
    Kevent changes[3] = {
        change(9999, abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD),
        change(1, 0x2000, abi::DARWIN_EV_ADD),  // libuv's EV_OOBAND-as-filter
        change(1, abi::DARWIN_EVFILT_VM, abi::DARWIN_EV_ADD)};
    Kevent out[3]{};
    ASSERT_EQ(kevent(kq_, changes, 3, out, 3, &kZero), 3);
    EXPECT_TRUE(out[0].flags & abi::DARWIN_EV_ERROR);
    EXPECT_EQ(out[0].data, abi::DARWIN_EBADF);
    EXPECT_EQ(out[1].data, abi::DARWIN_EINVAL);
    EXPECT_EQ(out[2].data, abi::DARWIN_ENOTSUP);
    // No room for the error: the call fails with it.
    EXPECT_EQ(kevent(kq_, changes, 1, nullptr, 0, &kZero), -1);
    EXPECT_EQ(error(), abi::DARWIN_EBADF);
    // The same buffer as change and event list, as libuv passes it.
    out[0] = change(7, abi::DARWIN_EVFILT_USER, abi::DARWIN_EV_ADD | abi::DARWIN_EV_RECEIPT);
    out[1] = change(8, abi::DARWIN_EVFILT_USER, abi::DARWIN_EV_DELETE);
    ASSERT_EQ(kevent(kq_, out, 2, out, 2, &kZero), 2);
    EXPECT_EQ(out[0].ident, 7u);
    EXPECT_EQ(out[0].data, 0);
    EXPECT_EQ(out[1].ident, 8u);
    EXPECT_EQ(out[1].data, abi::DARWIN_ENOENT);
    EXPECT_EQ(kevent(-1, nullptr, 0, nullptr, 0, &kZero), -1);
    EXPECT_EQ(error(), abi::DARWIN_EBADF);
}

TEST_F(DarwinEvent, CloseDropsKnotes) {
    int fds[2];
    ASSERT_EQ(::pipe2(fds, O_CLOEXEC | O_NONBLOCK), 0);
    const int copy = ::dup(fds[0]);  // keeps the file open past the close
    ASSERT_EQ(::write(fds[1], "z", 1), 1);
    ASSERT_EQ(apply(change(static_cast<std::uint64_t>(fds[0]), abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD)), 0);
    Kevent out[2]{};
    EXPECT_EQ(poll(out, 2), 1);
    EXPECT_EQ(darwin_close(fds[0]), 0);
    EXPECT_EQ(poll(out, 2), 0);
    ::close(copy);
    ::close(fds[1]);

    const int other = kqueue();
    ASSERT_GE(other, 0);
    ASSERT_EQ(darwin_close(other), 0);
    EXPECT_EQ(kevent(other, nullptr, 0, out, 1, &kZero), -1);
    EXPECT_EQ(error(), abi::DARWIN_EBADF);
}

TEST_F(DarwinEvent, ACopyOfAKqueueIsTheSameKqueue) {
    int fds[2];
    ASSERT_EQ(::pipe2(fds, O_CLOEXEC | O_NONBLOCK), 0);
    const int first = kqueue();
    const int copy = fn<int (*)(int)>("_probe_copy_fd")(first);
    ASSERT_GE(copy, 0);
    const Kevent add = change(static_cast<std::uint64_t>(fds[0]), abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD);
    ASSERT_EQ(kevent(copy, &add, 1, nullptr, 0, &kZero), 0);
    ASSERT_EQ(::write(fds[1], "z", 1), 1);
    Kevent out[2]{};
    EXPECT_EQ(kevent(first, nullptr, 0, out, 2, &kZero), 1);

    ASSERT_EQ(darwin_close(first), 0);
    EXPECT_EQ(kevent(copy, nullptr, 0, out, 2, &kZero), 1) << "it outlives the descriptor it was made with";
    const int still_open = ::dup(fds[0]);
    EXPECT_EQ(darwin_close(fds[0]), 0);
    EXPECT_EQ(kevent(copy, nullptr, 0, out, 2, &kZero), 0) << "and still hears of closed descriptors";
    EXPECT_EQ(darwin_close(copy), 0);
    ::close(still_open);
    ::close(fds[1]);
}

// A closed kqueue's descriptor number is reused by the next kqueue.
TEST_F(DarwinEvent, CloseFindsKnotesOfAReusedKqueueNumber) {
    int fds[2];
    ASSERT_EQ(::pipe2(fds, O_CLOEXEC | O_NONBLOCK), 0);
    const int copy = ::dup(fds[0]);
    ASSERT_EQ(::write(fds[1], "z", 1), 1);
    const Kevent add = change(static_cast<std::uint64_t>(fds[0]), abi::DARWIN_EVFILT_READ, abi::DARWIN_EV_ADD);
    Kevent out[2]{};
    const int first = kqueue();
    ASSERT_EQ(kevent(first, &add, 1, nullptr, 0, &kZero), 0);
    ASSERT_EQ(darwin_close(first), 0);
    const int second = kqueue();
    ASSERT_GE(second, 0);
    ASSERT_EQ(kevent(second, &add, 1, nullptr, 0, &kZero), 0);
    EXPECT_EQ(kevent(second, nullptr, 0, out, 2, &kZero), 1);
    EXPECT_EQ(darwin_close(fds[0]), 0);
    EXPECT_EQ(kevent(second, nullptr, 0, out, 2, &kZero), 0) << "the knote went with the descriptor";
    EXPECT_EQ(darwin_close(second), 0);
    ::close(copy);
    ::close(fds[1]);
}

void* const kSemFailed = reinterpret_cast<void*>(-1);

TEST_F(DarwinEvent, NamedSemaphores) {
    using Create = void* (*)(const char*, int, unsigned, unsigned);
    const std::string name = "/nightcap-test-" + std::to_string(::getpid());
    const int exclusive = abi::DARWIN_O_CREAT | abi::DARWIN_O_EXCL;  // the client's 0xa00
    void* sem = fn<Create>("_probe_sem_create")(name.c_str(), exclusive, 0600, 0);
    ASSERT_NE(sem, kSemFailed);
    EXPECT_EQ(fn<Create>("_probe_sem_create")(name.c_str(), exclusive, 0600, 0), kSemFailed);
    EXPECT_EQ(error(), abi::DARWIN_EEXIST);
    void* other = fn<void* (*)(const char*)>("_probe_sem_open")(name.c_str());
    ASSERT_NE(other, kSemFailed);
    EXPECT_EQ(fn<int (*)(void*)>("_probe_sem_post")(other), 0);
    EXPECT_EQ(fn<int (*)(void*)>("_probe_sem_wait")(sem), 0);
    EXPECT_EQ(fn<int (*)(void*)>("_probe_sem_close")(other), 0);
    EXPECT_EQ(fn<int (*)(void*)>("_probe_sem_close")(sem), 0);
    EXPECT_EQ(fn<int (*)(const char*)>("_probe_sem_unlink")(name.c_str()), 0);
    EXPECT_EQ(fn<void* (*)(const char*)>("_probe_sem_open")(name.c_str()), kSemFailed);
    EXPECT_EQ(error(), abi::DARWIN_ENOENT);
    // macOS reads the pointer as a descriptor, so a null one is a bad descriptor.
    for (const char* call : {"_probe_sem_wait", "_probe_sem_post", "_probe_sem_close"}) {
        EXPECT_EQ(fn<int (*)(void*)>(call)(nullptr), -1) << call;
        EXPECT_EQ(error(), abi::DARWIN_EBADF) << call;
    }
    EXPECT_EQ(fn<void* (*)(const char*)>("_probe_sem_open")("/nightcap-a-name-longer-than-31-chars"), kSemFailed);
    EXPECT_EQ(error(), abi::DARWIN_ENAMETOOLONG);
    EXPECT_EQ(fn<int (*)(void*)>("_probe_sem_post")(kSemFailed), -1);
    EXPECT_EQ(error(), abi::DARWIN_EBADF);
}

TEST_F(DarwinEvent, SharedMemoryOpensByName) {
    using Open = int (*)(const char*, int, unsigned);
    const auto open = fn<Open>("_probe_shm_open");
    const auto unlink = fn<int (*)(const char*)>("_probe_shm_unlink");
    const std::string name = "/nightcap-shm-" + std::to_string(::getpid());
    constexpr int kReadWrite = 2;  // O_RDWR, the same on Darwin
    const int create = kReadWrite | abi::DARWIN_O_CREAT | abi::DARWIN_O_EXCL;

    const int fd = open(name.c_str(), create, 0600);
    ASSERT_GE(fd, 0) << error();
    EXPECT_EQ(open(name.c_str(), create, 0600), -1);
    EXPECT_EQ(error(), abi::DARWIN_EEXIST);
    ASSERT_EQ(::ftruncate(fd, 4096), 0);
    ASSERT_EQ(::pwrite(fd, "shared", 6, 0), 6);

    const int other = open(name.c_str(), kReadWrite, 0);
    ASSERT_GE(other, 0) << error();
    char back[7] = {};
    EXPECT_EQ(::pread(other, back, 6, 0), 6);
    EXPECT_STREQ(back, "shared");
    ::close(other);
    ::close(fd);

    EXPECT_EQ(unlink(name.c_str()), 0);
    EXPECT_EQ(open(name.c_str(), kReadWrite, 0), -1);
    EXPECT_EQ(error(), abi::DARWIN_ENOENT);
    EXPECT_EQ(unlink(name.c_str()), -1);
    EXPECT_EQ(error(), abi::DARWIN_ENOENT);
    EXPECT_EQ(open("/nightcap-a-name-longer-than-31-chars", create, 0600), -1);
    EXPECT_EQ(error(), abi::DARWIN_ENAMETOOLONG);
}

TEST_F(DarwinEvent, TermiosRoundTripOnAPty) {
    using Get = int (*)(int, abi::termios*);
    using Set = int (*)(int, int, const abi::termios*);
    int master = -1, slave = -1;
    ASSERT_EQ(::openpty(&master, &slave, nullptr, nullptr, nullptr), 0);
    termios host{};
    ASSERT_EQ(::tcgetattr(slave, &host), 0);
    abi::termios t{};
    ASSERT_EQ(fn<Get>("_probe_tcgetattr")(slave, &t), 0);
    EXPECT_EQ((t.c_lflag & abi::DARWIN_ECHO) != 0, (host.c_lflag & ECHO) != 0);
    EXPECT_EQ((t.c_lflag & abi::DARWIN_ICANON) != 0, (host.c_lflag & ICANON) != 0);
    EXPECT_EQ(t.c_cc[abi::DARWIN_VINTR], host.c_cc[VINTR]);
    EXPECT_EQ(t.c_cc[abi::DARWIN_VEOF], host.c_cc[VEOF]);
    EXPECT_EQ(t.c_ospeed, ::cfgetobaud(&host));

    fn<void (*)(abi::termios*)>("_probe_cfmakeraw")(&t);
    t.c_ospeed = t.c_ispeed = 9600;
    ASSERT_EQ(fn<Set>("_probe_tcsetattr")(slave, abi::DARWIN_TCSANOW, &t), 0);
    ASSERT_EQ(::tcgetattr(slave, &host), 0);
    EXPECT_EQ(host.c_lflag & (ECHO | ICANON | ISIG), 0u);
    EXPECT_EQ(host.c_oflag & OPOST, 0u);
    EXPECT_EQ(host.c_cflag & CSIZE, static_cast<tcflag_t>(CS8));
    EXPECT_EQ(host.c_cc[VMIN], 1);
    EXPECT_EQ(host.c_cc[VTIME], 0);
    EXPECT_EQ(::cfgetobaud(&host), 9600u);

    abi::termios back{};
    ASSERT_EQ(fn<Get>("_probe_tcgetattr")(slave, &back), 0);
    EXPECT_EQ(back.c_lflag, t.c_lflag);
    EXPECT_EQ(back.c_cflag & abi::DARWIN_CSIZE, static_cast<std::uint64_t>(abi::DARWIN_CS8));
    EXPECT_EQ(back.c_cc[abi::DARWIN_VMIN], 1);
    EXPECT_EQ(back.c_ospeed, 9600u);

    // TCSASOFT leaves c_cflag and the speeds alone.
    back.c_cflag = (back.c_cflag & ~static_cast<std::uint64_t>(abi::DARWIN_CSIZE)) | abi::DARWIN_CS7;
    back.c_ospeed = 19200;
    back.c_lflag |= abi::DARWIN_ECHO;
    ASSERT_EQ(fn<Set>("_probe_tcsetattr")(slave, abi::DARWIN_TCSANOW | abi::DARWIN_TCSASOFT, &back), 0);
    ASSERT_EQ(::tcgetattr(slave, &host), 0);
    EXPECT_EQ(host.c_cflag & CSIZE, static_cast<tcflag_t>(CS8));
    EXPECT_EQ(::cfgetobaud(&host), 9600u);
    EXPECT_NE(host.c_lflag & ECHO, 0u);

    EXPECT_EQ(fn<Set>("_probe_tcsetattr")(slave, 7, &back), -1);
    EXPECT_EQ(error(), abi::DARWIN_EINVAL);
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    EXPECT_EQ(fn<Get>("_probe_tcgetattr")(fds[0], &back), -1);
    EXPECT_EQ(error(), abi::DARWIN_ENOTTY);
    ::close(fds[0]);
    ::close(fds[1]);
    ::close(slave);
    ::close(master);
}

TEST_F(DarwinEvent, SendfileWithHeadersAndTrailers) {
    using Sendfile = int (*)(int, int, off_t, off_t*, abi::sf_hdtr*);
    char path[] = "/tmp/nightcap-sendfile-XXXXXX";
    const int file = ::mkstemp(path);
    ASSERT_GE(file, 0);
    ::unlink(path);
    ASSERT_EQ(::write(file, "abcdefghij", 10), 10);
    int pair[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
    char header[] = "HDR";
    char trailer[] = "TRL";
    iovec head{header, 3};
    iovec tail{trailer, 3};
    abi::sf_hdtr hdtr{&head, 1, &tail, 1};
    off_t len = 3 + 5;  // header bytes count toward len
    ASSERT_EQ(fn<Sendfile>("_probe_sendfile")(file, pair[0], 2, &len, &hdtr), 0);
    EXPECT_EQ(len, 11);
    char buffer[32] = {};
    ASSERT_EQ(::read(pair[1], buffer, sizeof buffer), 11);
    EXPECT_STREQ(buffer, "HDRcdefgTRL");

    len = 0;  // to the end of the file
    ASSERT_EQ(fn<Sendfile>("_probe_sendfile")(file, pair[0], 0, &len, nullptr), 0);
    EXPECT_EQ(len, 10);
    std::memset(buffer, 0, sizeof buffer);
    ASSERT_EQ(::read(pair[1], buffer, sizeof buffer), 10);
    EXPECT_STREQ(buffer, "abcdefghij");

    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    len = 1;
    EXPECT_EQ(fn<Sendfile>("_probe_sendfile")(file, fds[1], 0, &len, nullptr), -1);
    EXPECT_EQ(error(), abi::DARWIN_ENOTSOCK);
    for (const int fd : {fds[0], fds[1], pair[0], pair[1], file}) ::close(fd);
}

TEST_F(DarwinEvent, ConnectxOnLoopback) {
    using Connectx =
        int (*)(int, const abi::sa_endpoints*, unsigned, unsigned, const iovec*, unsigned, std::size_t*, unsigned*);
    const int server = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT_GE(server, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    ASSERT_EQ(::bind(server, reinterpret_cast<sockaddr*>(&address), sizeof address), 0);
    ASSERT_EQ(::listen(server, 4), 0);
    ASSERT_EQ(::getsockname(server, reinterpret_cast<sockaddr*>(&address), &length), 0);
    // Darwin's sockaddr_in: a length byte, then a one-byte family.
    std::uint8_t darwin[16] = {16, 2};
    std::memcpy(darwin + 2, &address.sin_port, 2);
    std::memcpy(darwin + 4, &address.sin_addr, 4);
    abi::sa_endpoints endpoints{};
    endpoints.sae_dstaddr = darwin;
    endpoints.sae_dstaddrlen = sizeof darwin;

    const int client = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    unsigned connid = 0;
    ASSERT_EQ(fn<Connectx>("_probe_connectx")(client, &endpoints, 0, 0, nullptr, 0, nullptr, &connid), 0);
    EXPECT_EQ(connid, 1u);
    const int accepted = ::accept(server, nullptr, nullptr);
    EXPECT_GE(accepted, 0);
    ::close(accepted);
    ::close(client);

    // The client's TFO call, with data.
    const int fast = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    char hello[] = "hi";
    iovec data{hello, 2};
    std::size_t sent = 0;
    const unsigned tfo = abi::DARWIN_CONNECT_RESUME_ON_READ_WRITE | abi::DARWIN_CONNECT_DATA_IDEMPOTENT;
    ASSERT_EQ(fn<Connectx>("_probe_connectx")(fast, &endpoints, 0, tfo, &data, 1, &sent, nullptr), 0);
    EXPECT_EQ(sent, 2u);
    const int peer = ::accept(server, nullptr, nullptr);
    ASSERT_GE(peer, 0);
    char buffer[4] = {};
    EXPECT_EQ(::recv(peer, buffer, 2, MSG_WAITALL), 2);
    EXPECT_STREQ(buffer, "hi");
    ::close(peer);
    ::close(fast);

    EXPECT_EQ(fn<Connectx>("_probe_connectx")(server, &endpoints, 5, 0, nullptr, 0, nullptr, nullptr), -1);
    EXPECT_EQ(error(), abi::DARWIN_EINVAL);
    ::close(server);
}

TEST_F(DarwinEvent, DeniedNetworkRefusesInternetSocketsOnly) {
    using Connect = int (*)(int, const void*, unsigned);
    using Connectx =
        int (*)(int, const abi::sa_endpoints*, unsigned, unsigned, const iovec*, unsigned, std::size_t*, unsigned*);
    const int server = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT_GE(server, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    ASSERT_EQ(::bind(server, reinterpret_cast<sockaddr*>(&address), sizeof address), 0);
    ASSERT_EQ(::listen(server, 4), 0);
    ASSERT_EQ(::getsockname(server, reinterpret_cast<sockaddr*>(&address), &length), 0);
    std::uint8_t darwin[16] = {16, 2};
    std::memcpy(darwin + 2, &address.sin_port, 2);
    std::memcpy(darwin + 4, &address.sin_addr, 4);
    abi::sa_endpoints endpoints{};
    endpoints.sae_dstaddr = darwin;
    endpoints.sae_dstaddrlen = sizeof darwin;

    set_network_denied(true);
    // An ASSERT below returns early; later tests in this process need the network back.
    struct Allow {
        ~Allow() { set_network_denied(false); }
    } allow;
    const int client = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    EXPECT_EQ(fn<Connect>("_probe_connect")(client, darwin, sizeof darwin), -1);
    EXPECT_EQ(error(), abi::DARWIN_EPERM);
    EXPECT_EQ(fn<Connectx>("_probe_connectx")(client, &endpoints, 0, 0, nullptr, 0, nullptr, nullptr), -1);
    EXPECT_EQ(error(), abi::DARWIN_EPERM);

    // A local socket still connects: Darwin's sockaddr_un is a length, the family 1, then the path.
    const std::string path =
        (std::filesystem::temp_directory_path() / ("nightcap-denied-" + std::to_string(::getpid()) + ".sock")).string();
    const int local_server = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un host_local{};
    host_local.sun_family = AF_UNIX;
    std::memcpy(host_local.sun_path, path.c_str(), path.size() + 1);
    ::unlink(path.c_str());
    ASSERT_EQ(::bind(local_server, reinterpret_cast<sockaddr*>(&host_local), sizeof host_local), 0);
    ASSERT_EQ(::listen(local_server, 1), 0);
    std::uint8_t darwin_local[106] = {106, 1};
    std::memcpy(darwin_local + 2, path.c_str(), path.size() + 1);
    const int local_client = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    EXPECT_EQ(fn<Connect>("_probe_connect")(local_client, darwin_local, sizeof darwin_local), 0);
    set_network_denied(false);

    EXPECT_EQ(fn<Connect>("_probe_connect")(client, darwin, sizeof darwin), 0);
    for (const int fd : {client, server, local_client, local_server}) ::close(fd);
    ::unlink(path.c_str());
}

TEST_F(DarwinEvent, DeniedNetworkResolvesOnlyLiteralAddresses) {
    using Resolve = int (*)(const char*);
    {
        set_network_denied(true);
        struct Allow {
            ~Allow() { set_network_denied(false); }
        } allow;
        EXPECT_NE(fn<Resolve>("_probe_getaddrinfo")("localhost"), 0);
        EXPECT_EQ(fn<Resolve>("_probe_getaddrinfo")("127.0.0.1"), 0);
        EXPECT_EQ(fn<Resolve>("_probe_gethostbyname")("localhost"), 0);
        EXPECT_EQ(fn<Resolve>("_probe_gethostbyname")("127.0.0.1"), 1);
    }
    EXPECT_EQ(fn<Resolve>("_probe_getaddrinfo")("localhost"), 0);
    EXPECT_EQ(fn<Resolve>("_probe_gethostbyname")("localhost"), 1);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
