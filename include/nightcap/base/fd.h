// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <unistd.h>

#include <utility>

namespace nightcap {

class UniqueFd final {
public:
    explicit UniqueFd(int descriptor = -1) : descriptor_(descriptor) {}
    UniqueFd(UniqueFd&& other) noexcept : descriptor_(other.release()) {}
    UniqueFd(const UniqueFd&) = delete;
    ~UniqueFd() { Close(); }

    UniqueFd& operator=(const UniqueFd&) = delete;
    UniqueFd& operator=(UniqueFd&& other) noexcept {
        if (this != &other) {
            Close();
            descriptor_ = other.release();
        }
        return *this;
    }

    int get() const { return descriptor_; }
    int release() { return std::exchange(descriptor_, -1); }

private:
    void Close() {
        if (descriptor_ >= 0) ::close(descriptor_);
    }

    int descriptor_;
};

}
