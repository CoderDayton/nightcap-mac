// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "buffer_twin.h"

#include <vk_mem_alloc.h>

#include <algorithm>
#include <utility>

#include "host_memory.h"

namespace nightcap::metal {
namespace {

constexpr std::uint64_t kMostBudget = std::uint64_t{512} << 20;

class Hold {
public:
    explicit Hold(std::atomic_flag& flag) : flag_(flag) {
        while (flag_.test_and_set(std::memory_order_acquire)) {
        }
    }
    ~Hold() { flag_.clear(std::memory_order_release); }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

private:
    std::atomic_flag& flag_;
};

bool Touch(const TwinSpan& a, const TwinSpan& b) { return a.begin <= b.end && b.begin <= a.end; }

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 after, VkAccessFlags2 written,
             VkPipelineStageFlags2 before, VkAccessFlags2 used) {
    VkMemoryBarrier2 memory{};
    memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    memory.srcStageMask = after;
    memory.srcAccessMask = written;
    memory.dstStageMask = before;
    memory.dstAccessMask = used;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &memory;
    vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

void ChangedSpans::Add(std::uint64_t begin, std::uint64_t end) {
    TwinSpan added{begin, end};
    // A ring's next write follows the last span.
    if (!spans_.empty() && Touch(spans_.back(), added)) {
        const TwinSpan merged{std::min(spans_.back().begin, begin), std::max(spans_.back().end, end)};
        if (std::none_of(spans_.begin(), spans_.end() - 1, [&](const TwinSpan& s) { return Touch(s, merged); })) {
            spans_.back() = merged;
            return;
        }
    }
    // Copy regions may not overlap, so a span takes in every span it touches,
    // as often as growing makes it touch another.
    std::size_t place = spans_.size();
    for (auto at = std::find_if(spans_.begin(), spans_.end(), [&](const TwinSpan& s) { return Touch(s, added); });
         at != spans_.end();
         at = std::find_if(spans_.begin(), spans_.end(), [&](const TwinSpan& s) { return Touch(s, added); })) {
        place = std::min(place, static_cast<std::size_t>(at - spans_.begin()));
        added = {std::min(at->begin, added.begin), std::max(at->end, added.end)};
        spans_.erase(at);
    }
    spans_.insert(spans_.begin() + static_cast<std::ptrdiff_t>(std::min(place, spans_.size())), added);
    if (spans_.size() <= kMost) return;
    // One span too many: the two nearest neighbours join, so the copy takes in
    // only the smallest gap the client didn't write.
    std::ranges::sort(spans_, {}, &TwinSpan::begin);
    std::size_t nearest = 0;
    for (std::size_t i = 1; i + 1 < spans_.size(); ++i) {
        if (spans_[i + 1].begin - spans_[i].end < spans_[nearest + 1].begin - spans_[nearest].end) nearest = i;
    }
    spans_[nearest].end = spans_[nearest + 1].end;
    spans_.erase(spans_.begin() + static_cast<std::ptrdiff_t>(nearest) + 1);
}

std::vector<TwinSpan> ChangedSpans::Take() { return std::exchange(spans_, {}); }

bool TwinBook::Reserve(std::uint64_t bytes) {
    const std::uint64_t budget = budget_.load(std::memory_order_relaxed);
    std::uint64_t used = used_.load(std::memory_order_relaxed);
    do {
        if (bytes > budget || used > budget - bytes) return false;
    } while (!used_.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed));
    return true;
}

void TwinBook::Wait(std::weak_ptr<const Buffer> buffer) {
    const std::lock_guard guard(lock_);
    waiting_.push_back(std::move(buffer));
}

std::vector<TwinUpload> TwinBook::Take(std::vector<std::shared_ptr<const void>>& keep) {
    // No twin alive: nothing waits, so commits skip the lock.
    if (used() == 0) return {};
    std::vector<std::weak_ptr<const Buffer>> waiting;
    {
        const std::lock_guard guard(lock_);
        waiting.swap(waiting_);
    }
    std::vector<TwinUpload> uploads;
    for (const std::weak_ptr<const Buffer>& weak : waiting) {
        std::shared_ptr<const Buffer> buffer = weak.lock();
        if (buffer == nullptr) continue;
        BufferTwin& twin = *buffer->twin_state_;
        std::vector<TwinSpan> spans;
        {
            const Hold hold(twin.busy);
            spans = twin.changed.Take();
            twin.waiting = false;
        }
        if (spans.empty()) continue;
        TwinUpload upload{buffer, buffer->host_handle(), buffer->twin_.load(std::memory_order_acquire), {}};
        for (const TwinSpan& span : spans) upload.regions.push_back({span.begin, span.begin, span.end - span.begin});
        keep.push_back(std::move(buffer));
        uploads.push_back(std::move(upload));
    }
    return uploads;
}

void TwinBook::GiveBack(std::span<const TwinUpload> uploads) {
    for (const TwinUpload& upload : uploads) {
        for (const VkBufferCopy& region : upload.regions) upload.buffer->Modified(region.dstOffset, region.size);
    }
}

std::uint64_t TwinBudget(const DeviceCapabilities& capabilities) {
    if (capabilities.unified_memory) return 0;
    return std::min(capabilities.recommended_working_set / 8, kMostBudget);
}

void RecordTwinUploads(VkCommandBuffer commands, std::span<const TwinUpload> uploads) {
    if (uploads.empty()) return;
    // No barrier before the copies, so they overlap earlier work. Metal lets
    // the client rewrite a range only once the GPU is done with it, so no
    // earlier command still uses the spans; a new twin has no users yet.
    for (const TwinUpload& upload : uploads) {
        vkCmdCopyBuffer(commands, upload.from, upload.to, static_cast<std::uint32_t>(upload.regions.size()),
                        upload.regions.data());
    }
    Barrier(commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
}

VkBuffer Buffer::Twin() const {
    // Once per managed buffer the GPU uses.
    static std::mutex making;
    const std::lock_guard guard(making);
    if (const VkBuffer made = twin_.load(std::memory_order_acquire); made != VK_NULL_HANDLE) return made;
    if (!wants_twin_.load(std::memory_order_relaxed)) return VK_NULL_HANDLE;
    // Settled either way below; until then, other threads wait on `making`.
    struct Settle {
        std::atomic<bool>& wants;
        ~Settle() { wants.store(false, std::memory_order_release); }
    } settle{wants_twin_};
    TwinBook& book = device_->twins();
    // Without budget a host-backed buffer stays off the GPU, so copies out of it are still staged.
    if (!book.Reserve(length_)) return VK_NULL_HANDLE;
    if (host_handle() == VK_NULL_HANDLE) {
        book.Release(length_);
        return VK_NULL_HANDLE;
    }
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = length_;
    info.usage = kBufferUsage;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocation.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VkBuffer made = VK_NULL_HANDLE;
    VmaAllocation allocated = nullptr;
    if (vmaCreateBuffer(device_->vulkan().allocator(), &info, &allocation, &made, &allocated, nullptr) != VK_SUCCESS) {
        book.Release(length_);
        return VK_NULL_HANDLE;
    }
    auto twin = std::make_unique<BufferTwin>();
    twin->allocation = allocated;
    twin->bytes = length_;
    twin->changed.Add(0, length_);
    twin->waiting = true;
    twin_state_ = std::move(twin);
    twin_.store(made, std::memory_order_release);
    book.Wait(weak_from_this());
    return made;
}

void Buffer::Modified(std::uint64_t offset, std::uint64_t bytes) const {
    if (twin_.load(std::memory_order_acquire) == VK_NULL_HANDLE || bytes == 0 || offset >= length_) return;
    BufferTwin& twin = *twin_state_;
    bool newly_waiting = false;
    {
        const Hold hold(twin.busy);
        twin.changed.Add(offset, offset + std::min(bytes, length_ - offset));
        newly_waiting = !std::exchange(twin.waiting, true);
    }
    if (newly_waiting) device_->twins().Wait(weak_from_this());
}

void Buffer::DropTwin() {
    if (twin_state_ == nullptr) return;
    vmaDestroyBuffer(device_->vulkan().allocator(), twin_.load(std::memory_order_relaxed), twin_state_->allocation);
    device_->twins().Release(twin_state_->bytes);
}

}
