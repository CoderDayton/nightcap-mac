// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_BUFFER_RECYCLER_H_
#define NIGHTCAP_METAL_BUFFER_RECYCLER_H_

#include <vk_mem_alloc.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "nightcap/metal/resources.h"

namespace nightcap::metal {

class BufferRecycler final {
public:
    struct Held {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        void* contents = nullptr;
        std::uint64_t length = 0;
        std::uint64_t allocated = 0;
        StorageMode storage = StorageMode::kShared;
        std::chrono::steady_clock::time_point ready{};
    };

    static constexpr std::uint64_t kSmallest = std::uint64_t{4} << 20;
    static constexpr std::uint64_t kBudget = std::uint64_t{128} << 20;
    static constexpr std::chrono::seconds kIdle{10};

    explicit BufferRecycler(VmaAllocator allocator);
    ~BufferRecycler();
    BufferRecycler(const BufferRecycler&) = delete;
    BufferRecycler& operator=(const BufferRecycler&) = delete;

    bool Give(const Held& held);
    std::optional<Held> Take(std::uint64_t length, StorageMode storage);
    std::uint64_t held_bytes() const;
    void Stop();

private:
    void Zero();
    void DropIdle(std::vector<Held>& doomed);
    bool MakeRoom(std::uint64_t bytes, std::vector<Held>& doomed);
    void Destroy(const std::vector<Held>& doomed);

    VmaAllocator allocator_;
    mutable std::mutex lock_;
    std::condition_variable wake_;
    std::deque<Held> dirty_;
    std::vector<Held> clean_;
    std::uint64_t bytes_ = 0;
    bool stopping_ = false;
    std::thread worker_;
};

}

#endif
