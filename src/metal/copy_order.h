// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_COPY_ORDER_H_
#define NIGHTCAP_SRC_METAL_COPY_ORDER_H_

#include <algorithm>
#include <cstdint>
#include <vector>

#include "nightcap/metal/device.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {

// Metal runs a queue's blits before what is committed after them; Vulkan
// overlaps them unless a barrier sits between. Each buffer carries the place
// in submission order of the last copies into and out of it, and a command
// buffer that uses one not yet ordered starts with a barrier. Those using none
// get no barrier at all.
struct CopyOrder {
    static constexpr std::uint64_t kRecording = UINT64_MAX;

    Device* device = nullptr;
    // The latest copies these commands use that no barrier orders yet.
    std::uint64_t after = 0;
    // What this buffer's own copies touch; given their place when submitted.
    std::vector<const Buffer*> wrote, read;

    void Use(const Buffer& buffer, bool writes) {
        std::uint64_t last = buffer.copy_wrote().load(std::memory_order_relaxed);
        if (writes) last = std::max(last, buffer.copy_read().load(std::memory_order_relaxed));
        if (last <= after || last <= device->copies_ordered()) return;
        // This buffer's own copies are ordered as it records (see OrderCopy).
        const auto own = [&](const std::vector<const Buffer*>& list) {
            return std::ranges::find(list, &buffer) != list.end();
        };
        if (last == kRecording && (own(wrote) || own(read))) return;
        after = last;
    }

    void Copied(const Buffer* from, const Buffer* to) {
        if (from != nullptr) {
            from->copy_read().store(kRecording, std::memory_order_relaxed);
            read.push_back(from);
        }
        if (to != nullptr) {
            to->copy_wrote().store(kRecording, std::memory_order_relaxed);
            wrote.push_back(to);
        }
    }

    // Under the device's queue lock, once the commands have their place.
    void Submitted(std::uint64_t place) {
        for (const Buffer* buffer : wrote) buffer->copy_wrote().store(place, std::memory_order_relaxed);
        for (const Buffer* buffer : read) buffer->copy_read().store(place, std::memory_order_relaxed);
        wrote.clear();
        read.clear();
    }
};

}

#endif
