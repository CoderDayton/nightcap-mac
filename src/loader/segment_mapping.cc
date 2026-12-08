// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "segment_mapping.h"

#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace nightcap::loader::detail {
namespace {

constexpr std::uint64_t kPageSize = 4096;

static_assert(PROT_READ == macho::protection::kRead && PROT_WRITE == macho::protection::kWrite &&
                  PROT_EXEC == macho::protection::kExecute,
              "Mach-O VM_PROT bits are used directly as mmap protections");

std::uint64_t round_up(std::uint64_t value) { return (value + kPageSize - 1) & ~(kPageSize - 1); }

bool is_mapped(const macho::Segment& segment) {
    if (segment.vm_size == 0) return false;
    // __PAGEZERO: a no-access guard covering the low 4 GB in executables.
    return !(segment.max_protection == 0 && segment.initial_protection == 0 && segment.file_size == 0);
}

std::string errno_text() { return std::strerror(errno); }

}  // namespace

Result<SegmentMapping> SegmentMapping::map(const macho::Image& image, int fd, std::uint64_t slice_offset) {
    if (static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE)) != kPageSize) {
        return fail("host page size is not 4 KiB");
    }
    std::uint64_t low = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t high = 0;
    for (const macho::Segment& segment : image.segments) {
        if (!is_mapped(segment)) continue;
        if (segment.vm_address % kPageSize != 0 || segment.file_offset % kPageSize != 0) {
            return fail("segment " + segment.name + " is not page-aligned");
        }
        if (segment.vm_size > std::numeric_limits<std::uint64_t>::max() - segment.vm_address) {
            return fail("segment " + segment.name + " wraps the address space");
        }
        low = std::min(low, segment.vm_address);
        high = std::max(high, round_up(segment.vm_address + segment.vm_size));
    }
    if (low >= high) return fail("image has no segments to map");

    SegmentMapping mapping;
    mapping.size_ = static_cast<std::size_t>(high - low);
    mapping.base_ = ::mmap(nullptr, mapping.size_, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mapping.base_ == MAP_FAILED) {
        mapping.base_ = nullptr;
        return fail("reserving " + std::to_string(mapping.size_) + " bytes: " + errno_text());
    }
    mapping.slide_ =
        static_cast<std::intptr_t>(reinterpret_cast<std::uintptr_t>(mapping.base_) - static_cast<std::uintptr_t>(low));

    for (const macho::Segment& segment : image.segments) {
        if (!is_mapped(segment)) continue;
        auto* start = reinterpret_cast<std::byte*>(mapping.live(segment.vm_address));
        const std::uint64_t vm_span = round_up(segment.vm_size);
        const std::uint64_t file_span = std::min(round_up(segment.file_size), vm_span);
        if (file_span > 0) {
            void* at = ::mmap(start, file_span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd,
                              static_cast<off_t>(slice_offset + segment.file_offset));
            if (at == MAP_FAILED) return fail("mapping segment " + segment.name + ": " + errno_text());
            // The rest of the last file page belongs to the next part of the file,
            // not this segment: zero it when the segment continues in memory.
            if (segment.vm_size > segment.file_size) {
                std::memset(start + segment.file_size, 0, file_span - segment.file_size);
            }
        }
        if (vm_span > file_span) {
            void* at = ::mmap(start + file_span, vm_span - file_span, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0);
            if (at == MAP_FAILED) return fail("zero-filling segment " + segment.name + ": " + errno_text());
        }
    }
    return mapping;
}

Result<void> SegmentMapping::protect(const macho::Image& image) const {
    for (const macho::Segment& segment : image.segments) {
        if (!is_mapped(segment)) continue;
        int protection = static_cast<int>(segment.initial_protection & 7u);
        if ((segment.flags & macho::segment_flag::kReadOnlyAfterFixups) != 0) protection &= ~PROT_WRITE;
        if (::mprotect(reinterpret_cast<void*>(live(segment.vm_address)),
                       static_cast<std::size_t>(round_up(segment.vm_size)), protection) != 0) {
            return fail("protecting segment " + segment.name + ": " + errno_text());
        }
    }
    return {};
}

SegmentMapping::SegmentMapping(SegmentMapping&& other) noexcept
    : base_(std::exchange(other.base_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      slide_(std::exchange(other.slide_, 0)) {}

SegmentMapping& SegmentMapping::operator=(SegmentMapping&& other) noexcept {
    if (this != &other) {
        reset();
        base_ = std::exchange(other.base_, nullptr);
        size_ = std::exchange(other.size_, 0);
        slide_ = std::exchange(other.slide_, 0);
    }
    return *this;
}

SegmentMapping::~SegmentMapping() { reset(); }

void SegmentMapping::reset() {
    if (base_ != nullptr) ::munmap(base_, size_);
    base_ = nullptr;
    size_ = 0;
}

}  // namespace nightcap::loader::detail
