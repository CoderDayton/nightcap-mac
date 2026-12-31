// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/process/quit.h"

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <thread>

namespace nightcap::runtime {
namespace {

constexpr std::chrono::seconds kQuitGrace{15};

int g_quit_signal_write = -1;

void on_quit_signal(int) {
    const int saved = errno;
    const char byte = 'q';
    (void)!::write(g_quit_signal_write, &byte, 1);
    errno = saved;
}

}

void QuitClient(void (*ask)()) {
    static std::atomic<bool> asked{false};
    if (asked.exchange(true)) return;
    ask();
    std::thread([] {
        std::this_thread::sleep_for(kQuitGrace);
        std::fprintf(stderr, "[nightcap] the client did not quit within %llds, so Nightcap ends it\n",
                     static_cast<long long>(kQuitGrace.count()));
        std::fflush(nullptr);
        ::_exit(0);
    }).detach();
}

void InstallQuitSignals(void (*quit)(), void (*installed)(int signal)) {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return;
    ::fcntl(ends[1], F_SETFL, O_NONBLOCK);
    g_quit_signal_write = ends[1];
    std::thread([read_end = ends[0], quit] {
        for (int seen = 0;;) {
            char byte;
            const ssize_t n = ::read(read_end, &byte, 1);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return;
            if (++seen == 1) {
                std::fputs("[nightcap] quitting on a signal\n", stderr);
                quit();
            } else {
                std::fputs("[nightcap] a second signal, so Nightcap ends now\n", stderr);
                std::fflush(nullptr);
                ::_exit(0);
            }
        }
    }).detach();
    struct sigaction action{};
    action.sa_handler = on_quit_signal;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) {
        ::sigaction(sig, &action, nullptr);
        if (installed != nullptr) installed(sig);
    }
}

}
