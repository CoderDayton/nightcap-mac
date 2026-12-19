// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <thread>

namespace nightcap::graphics::texture {

// Sleeps until a folder changes, so it costs nothing while the game runs.
class FolderWatch {
public:
    struct Calls {
        std::function<void()> changed;  // once writes have settled
        std::function<void()> timed;    // once, `timed_after` from the start
        std::chrono::milliseconds timed_after{0};
        std::chrono::milliseconds settle{300};
    };

    static std::unique_ptr<FolderWatch> Start(const std::filesystem::path& dir, Calls calls);
    ~FolderWatch();
    FolderWatch(const FolderWatch&) = delete;
    FolderWatch& operator=(const FolderWatch&) = delete;

private:
    FolderWatch(std::filesystem::path dir, int inotify, int watch, int stop, Calls calls);
    void Run();
    void Drain();

    std::filesystem::path dir_;
    int inotify_;
    int watch_;  // -1 while the folder is gone
    int stop_;
    Calls calls_;
    std::thread thread_;
};

}
