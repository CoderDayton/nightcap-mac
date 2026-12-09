// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_FREER_H_
#define NIGHTCAP_SRC_METAL_FREER_H_

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace nightcap::metal {

// Frees GPU memory off the client's thread: freeing an allocation sleeps in the
// driver and the kernel's memory-map lock, mid-frame, as the client streams out.
class Freer final {
public:
    Freer();
    ~Freer();
    Freer(const Freer&) = delete;
    Freer& operator=(const Freer&) = delete;

    // Inline once stopped.
    void Push(std::function<void()> job);
    void Stop();

private:
    void Run();

    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> queue_;
    bool stopping_ = false;
    std::thread thread_;
};

}

#endif
