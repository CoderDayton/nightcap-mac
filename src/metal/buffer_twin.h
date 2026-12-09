// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_BUFFER_TWIN_H_
#define NIGHTCAP_SRC_METAL_BUFFER_TWIN_H_

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "nightcap/metal/capabilities.h"
#include "nightcap/metal/resources.h"

struct VmaAllocation_T;

namespace nightcap::metal {

// A GPU with its own memory reads a managed buffer's pages across the bus each
// time it uses them. The first time the GPU uses one, the buffer gets a twin in
// video memory, and every binding and copy names the twin from then on. What
// the client writes and names with didModifyRange: reaches the twin at the
// start of the next submission: the GPU copies it straight from the client's
// pages, so the thread that commits copies nothing.

struct TwinSpan {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    bool operator==(const TwinSpan&) const = default;
};

class ChangedSpans {
public:
    static constexpr std::size_t kMost = 32;

    void Add(std::uint64_t begin, std::uint64_t end);
    std::vector<TwinSpan> Take();

private:
    std::vector<TwinSpan> spans_;
};

struct BufferTwin {
    VmaAllocation_T* allocation = nullptr;
    std::uint64_t bytes = 0;
    // Guards `changed` and `waiting`: held for a few instructions, on the
    // client's thread for each write it names.
    std::atomic_flag busy;
    ChangedSpans changed;
    bool waiting = false;
};

struct TwinUpload {
    std::shared_ptr<const Buffer> buffer;
    VkBuffer from = VK_NULL_HANDLE;
    VkBuffer to = VK_NULL_HANDLE;
    std::vector<VkBufferCopy> regions;
};

class TwinBook {
public:
    explicit TwinBook(std::uint64_t budget) : budget_(budget) {}

    bool enabled() const { return budget_.load(std::memory_order_relaxed) != 0; }
    std::uint64_t used() const { return used_.load(std::memory_order_relaxed); }
    void SetBudget(std::uint64_t bytes) { budget_.store(bytes, std::memory_order_relaxed); }

    bool Reserve(std::uint64_t bytes);
    void Release(std::uint64_t bytes) { used_.fetch_sub(bytes, std::memory_order_relaxed); }

    void Wait(std::weak_ptr<const Buffer> buffer);
    // Under the device's queue lock: what the next submission copies first.
    // The buffers go into `keep` until it is done.
    std::vector<TwinUpload> Take(std::vector<std::shared_ptr<const void>>& keep);
    // Uploads a submission never ran wait for the next one.
    void GiveBack(std::span<const TwinUpload> uploads);

private:
    std::atomic<std::uint64_t> budget_;
    std::atomic<std::uint64_t> used_{0};
    std::mutex lock_;
    std::vector<std::weak_ptr<const Buffer>> waiting_;
};

std::uint64_t TwinBudget(const DeviceCapabilities& capabilities);

void RecordTwinUploads(VkCommandBuffer commands, std::span<const TwinUpload> uploads);

}

#endif
