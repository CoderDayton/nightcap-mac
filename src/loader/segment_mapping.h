// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>

#include "nightcap/base/result.h"
#include "nightcap/macho/image.h"

namespace nightcap::loader::detail {

// An image's segments mapped at one slide, writable until protect() so
// fixups can be applied. __PAGEZERO is not mapped.
class SegmentMapping {
public:
    static Result<SegmentMapping> map(const macho::Image& image, int fd, std::uint64_t slice_offset);

    SegmentMapping() = default;
    SegmentMapping(SegmentMapping&& other) noexcept;
    SegmentMapping& operator=(SegmentMapping&& other) noexcept;
    SegmentMapping(const SegmentMapping&) = delete;
    SegmentMapping& operator=(const SegmentMapping&) = delete;
    ~SegmentMapping();

    // Applies each segment's initial protection, dropping write access from
    // segments marked read-only after fixups (__DATA_CONST).
    Result<void> protect(const macho::Image& image) const;

    std::intptr_t slide() const { return slide_; }

    std::uintptr_t live(std::uint64_t vm_address) const {
        return static_cast<std::uintptr_t>(vm_address + static_cast<std::uint64_t>(slide_));
    }

    bool contains(std::uintptr_t address, std::size_t length) const {
        const auto start = reinterpret_cast<std::uintptr_t>(base_);
        return address >= start && length <= size_ && address - start <= size_ - length;
    }

private:
    void reset();

    void* base_ = nullptr;
    std::size_t size_ = 0;
    std::intptr_t slide_ = 0;
};

}  // namespace nightcap::loader::detail
