// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "foundation/fnd.h"

namespace nightcap::darwin {

void* cf_allocator_null();
// The allocator when the client made it with CFAllocatorCreate, else nullptr.
fnd::Id cf_client_allocator(void* allocator);
void* cf_allocator_allocate(fnd::Id allocator, std::size_t size);
void cf_allocator_deallocate(fnd::Id allocator, void* pointer);
// free() as the client sees it: blocks from its own libmimalloc go back there.
void free_client_block(void* pointer);

namespace media {

constexpr std::uint32_t fourcc(const char (&code)[5]) {
    return static_cast<std::uint32_t>(code[0]) << 24 | static_cast<std::uint32_t>(code[1]) << 16 |
           static_cast<std::uint32_t>(code[2]) << 8 | static_cast<std::uint32_t>(code[3]);
}

constexpr std::uint32_t kCodecH264 = fourcc("avc1"), kCodecHevc = fourcc("hvc1"), kCodecHevcInBand = fourcc("hev1");
constexpr std::uint32_t kPixelNv12Video = fourcc("420v"), kPixelNv12Full = fourcc("420f"), kPixelI420 = fourcc("y420"),
                        kPixelI420Full = fourcc("f420"), kPixelBgra = fourcc("BGRA"), kPixelRgba = fourcc("RGBA"),
                        kPixelArgb = 32;

struct Time {
    std::int64_t value;
    std::int32_t timescale;
    std::uint32_t flags;
    std::int64_t epoch;
};
static_assert(sizeof(Time) == 24);
constexpr std::uint32_t kTimeValid = 1;

struct Plane {
    std::uint8_t* data = nullptr;
    std::size_t width = 0, height = 0, stride = 0;
};

struct PixelBuffer {
    std::uint32_t format = 0;
    std::size_t width = 0, height = 0;
    std::vector<Plane> planes;
    std::uint8_t* memory = nullptr;
    std::size_t size = 0;
    fnd::Id attachments = nullptr;
};

// nullptr unless the object is a CVPixelBuffer.
PixelBuffer* pixel_buffer(fnd::Id object);
// A new owned buffer, or nullptr for a format we do not hold or a failed allocation.
fnd::Id pixel_buffer_new(std::uint32_t format, std::size_t width, std::size_t height);
bool pixel_format_known(std::uint32_t format);
fnd::Id pixel_pool_new(std::uint32_t format, std::size_t width, std::size_t height);

struct FormatDescription {
    std::uint32_t codec = 0;
    std::int32_t width = 0, height = 0;
    int nal_length_size = 4;
    std::vector<std::vector<std::uint8_t>> parameter_sets;  // H.264: SPS, PPS. HEVC: VPS, SPS, PPS.
    fnd::Id extensions = nullptr;
};
FormatDescription* format_description(fnd::Id object);
fnd::Id format_description_new(FormatDescription description);

struct SampleTiming {
    Time duration, presentation, decode;
};
static_assert(sizeof(SampleTiming) == 72);

struct SampleBuffer {
    fnd::Id data = nullptr;
    fnd::Id format = nullptr;
    fnd::Id image = nullptr;
    bool ready = true;
    long count = 0;
    std::vector<SampleTiming> timing;
    std::vector<std::size_t> sizes;
    fnd::Id attachments = nullptr;
};
SampleBuffer* sample_buffer(fnd::Id object);

bool block_bytes(fnd::Id object, const std::uint8_t** data, std::size_t* size);
fnd::Id block_buffer_copy(const std::uint8_t* data, std::size_t size);
fnd::Id sample_buffer_new(fnd::Id data, fnd::Id format, Time presentation, Time duration, std::size_t size);
fnd::Id sample_attachments(fnd::Id sample, bool create);

fnd::Id key_not_sync();
fnd::Id key_pixel_format();

}  // namespace media
}  // namespace nightcap::darwin
