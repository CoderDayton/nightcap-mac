// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>

#include "media_types.h"
#include "nightcap/darwin/media.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;
using media::FormatDescription;
using media::SampleBuffer;
using media::SampleTiming;
using media::Time;

constexpr std::int32_t kNoErr = 0;
constexpr std::int32_t kBlockAllocationFailed = -12701, kBlockBadOffset = -12703, kBlockBadLength = -12704,
                       kBlockBadPointer = -12705;
constexpr std::int32_t kFormatInvalidParameter = -12710;
constexpr std::int32_t kSampleAllocationFailed = -12730, kSampleParameterMissing = -12731;
constexpr std::uint32_t kAlwaysCopyData = 2;

struct BlockSource {
    std::uint32_t version;
    void* (*allocate)(void* refcon, std::size_t size);
    void (*release)(void* refcon, void* block, std::size_t size);
    void* refcon;
};

struct Block {
    std::uint8_t* data = nullptr;  // start of the data region
    std::size_t length = 0;
    void* memory = nullptr;  // what is freed
    std::size_t memory_size = 0;
    enum class Owner { kNone, kHost, kClient, kAllocator, kCustom, kParent } owner = Owner::kNone;
    BlockSource source{};
    Id parent = nullptr;  // the buffer viewed, or the client allocator that frees the memory
};

fnd::Class g_block_class, g_format_class, g_sample_class;
Id g_key_atoms, g_key_not_sync;
Time g_time_invalid{};

void block_dealloc(Id self, objc::Sel) {
    if (auto* block = fnd::state<Block>(self)) {
        switch (block->owner) {
        case Block::Owner::kHost: std::free(block->memory); break;
        case Block::Owner::kClient: free_client_block(block->memory); break;
        case Block::Owner::kAllocator:
            cf_allocator_deallocate(block->parent, block->memory);
            objc::release(block->parent);
            break;
        case Block::Owner::kCustom:
            if (block->source.release != nullptr)
                block->source.release(block->source.refcon, block->memory, block->memory_size);
            break;
        case Block::Owner::kParent: objc::release(block->parent); break;
        case Block::Owner::kNone: break;
        }
        delete block;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void format_dealloc(Id self, objc::Sel) {
    if (auto* format = fnd::state<FormatDescription>(self)) {
        if (format->extensions != nullptr) objc::release(format->extensions);
        delete format;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void sample_dealloc(Id self, objc::Sel) {
    if (auto* sample = fnd::state<SampleBuffer>(self)) {
        for (Id held : {sample->data, sample->format, sample->image, sample->attachments}) {
            if (held != nullptr) objc::release(held);
        }
        delete sample;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void define_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        ensure_foundation_defined();
        g_block_class = fnd::Builder("CMBlockBuffer", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("dealloc", block_dealloc)
                            .finish();
        g_format_class = fnd::Builder("CMFormatDescription", &objc::g_nsobject_class)
                             .ivar("_impl")
                             .method("dealloc", format_dealloc)
                             .finish();
        g_sample_class = fnd::Builder("CMSampleBuffer", &objc::g_nsobject_class)
                             .ivar("_impl")
                             .method("dealloc", sample_dealloc)
                             .finish();
        g_key_atoms = fnd::constant_string("SampleDescriptionExtensionAtoms");
        g_key_not_sync = fnd::constant_string("NotSync");
    });
}

Block* block_of(Id object) {
    define_classes();
    return fnd::is_kind(object, g_block_class) ? fnd::state<Block>(object) : nullptr;
}

Id block_new(Block block) {
    define_classes();
    Id object = fnd::make_instance(g_block_class);
    fnd::state_slot(object) = new Block(block);
    return object;
}

// ---- Parameter sets.

class Bits {
public:
    // Drops the emulation-prevention bytes (the 03 in 00 00 03).
    Bits(const std::uint8_t* data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) {
            if (i >= 2 && data[i] == 3 && data[i - 1] == 0 && data[i - 2] == 0) continue;
            bytes_.push_back(data[i]);
        }
    }
    std::uint32_t u(int count) {
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) {
            if (at_ >= bytes_.size() * 8) {
                failed_ = true;
                return 0;
            }
            value = value << 1 | ((bytes_[at_ / 8] >> (7 - at_ % 8)) & 1u);
            ++at_;
        }
        return value;
    }
    void skip(std::size_t count) {
        at_ += count;
        if (at_ > bytes_.size() * 8) failed_ = true;
    }
    std::uint32_t ue() {
        int zeros = 0;
        while (!failed_ && u(1) == 0) {
            if (++zeros > 31) failed_ = true;
        }
        return failed_ ? 0 : (1u << zeros) - 1 + u(zeros);
    }
    std::int32_t se() {
        const std::uint32_t code = ue();
        return (code & 1) != 0 ? static_cast<std::int32_t>((code + 1) / 2) : -static_cast<std::int32_t>(code / 2);
    }
    bool failed() const { return failed_; }

private:
    std::vector<std::uint8_t> bytes_;
    std::size_t at_ = 0;
    bool failed_ = false;
};

struct Dimensions {
    std::int32_t width, height;
};

std::optional<Dimensions> h264_dimensions(const std::uint8_t* sps, std::size_t size) {
    if (size < 4) return std::nullopt;
    Bits bits(sps + 1, size - 1);
    const std::uint32_t profile = bits.u(8);
    bits.skip(16);
    bits.ue();
    std::uint32_t chroma = 1;
    bool separate_planes = false;
    for (const std::uint32_t high : {100u, 110u, 122u, 244u, 44u, 83u, 86u, 118u, 128u, 138u, 139u, 134u, 135u}) {
        if (profile != high) continue;
        chroma = bits.ue();
        if (chroma == 3) separate_planes = bits.u(1) != 0;
        bits.ue();
        bits.ue();
        bits.skip(1);
        if (bits.u(1) != 0) {
            for (int list = 0; list < (chroma != 3 ? 8 : 12); ++list) {
                if (bits.u(1) == 0) continue;
                int last = 8, next = 8;
                for (int j = 0; j < (list < 6 ? 16 : 64); ++j) {
                    if (next != 0) next = (last + bits.se() + 256) % 256;
                    last = next == 0 ? last : next;
                }
            }
        }
        break;
    }
    bits.ue();
    const std::uint32_t poc_type = bits.ue();
    if (poc_type == 0) {
        bits.ue();
    } else if (poc_type == 1) {
        bits.skip(1);
        bits.se();
        bits.se();
        const std::uint32_t cycle = bits.ue();
        if (cycle > 255) return std::nullopt;
        for (std::uint32_t i = 0; i < cycle; ++i) bits.se();
    }
    bits.ue();
    bits.skip(1);
    const std::uint32_t width_mbs = bits.ue() + 1;
    const std::uint32_t height_units = bits.ue() + 1;
    const std::uint32_t frame_mbs_only = bits.u(1);
    if (frame_mbs_only == 0) bits.skip(1);
    bits.skip(1);
    std::uint32_t left = 0, right = 0, top = 0, bottom = 0;
    if (bits.u(1) != 0) {
        left = bits.ue();
        right = bits.ue();
        top = bits.ue();
        bottom = bits.ue();
    }
    if (bits.failed() || width_mbs > 1024 || height_units > 1024) return std::nullopt;
    const bool monochrome = chroma == 0 || separate_planes;
    const std::uint32_t unit_x = monochrome || chroma == 3 ? 1 : 2;
    const std::uint32_t unit_y = (monochrome || chroma != 1 ? 1 : 2) * (2 - frame_mbs_only);
    const std::int64_t width =
        static_cast<std::int64_t>(width_mbs) * 16 - static_cast<std::int64_t>(unit_x) * (left + right);
    const std::int64_t height = static_cast<std::int64_t>(2 - frame_mbs_only) * height_units * 16 -
                                static_cast<std::int64_t>(unit_y) * (top + bottom);
    if (width <= 0 || height <= 0) return std::nullopt;
    return Dimensions{static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
}

std::optional<Dimensions> hevc_dimensions(const std::uint8_t* sps, std::size_t size) {
    if (size < 4) return std::nullopt;
    Bits bits(sps + 2, size - 2);
    bits.skip(4);
    const std::uint32_t sub_layers = bits.u(3);
    bits.skip(1);
    bits.skip(96);  // general profile (88 bits) and level (8)
    bool profile_present[8] = {}, level_present[8] = {};
    for (std::uint32_t i = 0; i < sub_layers; ++i) {
        profile_present[i] = bits.u(1) != 0;
        level_present[i] = bits.u(1) != 0;
    }
    if (sub_layers > 0) bits.skip(2 * (8 - sub_layers));
    for (std::uint32_t i = 0; i < sub_layers; ++i) {
        if (profile_present[i]) bits.skip(88);
        if (level_present[i]) bits.skip(8);
    }
    bits.ue();
    const std::uint32_t chroma = bits.ue();
    if (chroma == 3) bits.skip(1);
    std::int64_t width = bits.ue();
    std::int64_t height = bits.ue();
    if (bits.u(1) != 0) {
        const std::uint32_t unit_x = chroma == 1 || chroma == 2 ? 2 : 1, unit_y = chroma == 1 ? 2 : 1;
        const std::uint32_t left = bits.ue(), right = bits.ue(), top = bits.ue(), bottom = bits.ue();
        width -= static_cast<std::int64_t>(unit_x) * (left + right);
        height -= static_cast<std::int64_t>(unit_y) * (top + bottom);
    }
    if (bits.failed() || width <= 0 || height <= 0 || width > 16384 || height > 16384) return std::nullopt;
    return Dimensions{static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
}

bool is_hevc(std::uint32_t codec) { return codec == media::kCodecHevc || codec == media::kCodecHevcInBand; }

std::optional<Dimensions> dimensions_of(std::uint32_t codec, const std::vector<std::vector<std::uint8_t>>& sets) {
    for (const auto& set : sets) {
        if (set.empty()) continue;
        if (!is_hevc(codec) && (set[0] & 0x1f) == 7) return h264_dimensions(set.data(), set.size());
        if (is_hevc(codec) && ((set[0] >> 1) & 0x3f) == 33) return hevc_dimensions(set.data(), set.size());
    }
    return std::nullopt;
}

// The parameter sets inside an avcC or hvcC box body.
bool sets_from_atom(std::uint32_t codec, std::string_view atom, FormatDescription& out) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(atom.data());
    const std::size_t size = atom.size();
    std::size_t at = 0;
    const auto take = [&](std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            if (at + 2 > size) return false;
            const std::size_t length = static_cast<std::size_t>(p[at]) << 8 | p[at + 1];
            at += 2;
            if (at + length > size) return false;
            out.parameter_sets.emplace_back(p + at, p + at + length);
            at += length;
        }
        return true;
    };
    if (!is_hevc(codec)) {
        if (size < 7) return false;
        out.nal_length_size = (p[4] & 3) + 1;
        at = 6;
        if (!take(p[5] & 0x1f) || at >= size) return false;
        const std::size_t pps = p[at++];
        return take(pps);
    }
    if (size < 23) return false;
    out.nal_length_size = (p[21] & 3) + 1;
    at = 23;
    for (std::size_t arrays = p[22]; arrays > 0; --arrays) {
        if (at + 3 > size) return false;
        const std::size_t count = static_cast<std::size_t>(p[at + 1]) << 8 | p[at + 2];
        at += 3;
        if (!take(count)) return false;
    }
    return true;
}

}  // namespace

namespace media {

FormatDescription* format_description(Id object) {
    define_classes();
    return fnd::is_kind(object, g_format_class) ? fnd::state<FormatDescription>(object) : nullptr;
}

Id format_description_new(FormatDescription description) {
    define_classes();
    Id object = fnd::make_instance(g_format_class);
    fnd::state_slot(object) = new FormatDescription(std::move(description));
    return object;
}

SampleBuffer* sample_buffer(Id object) {
    define_classes();
    return fnd::is_kind(object, g_sample_class) ? fnd::state<SampleBuffer>(object) : nullptr;
}

bool block_bytes(Id object, const std::uint8_t** data, std::size_t* size) {
    const Block* block = block_of(object);
    if (block == nullptr) return false;
    *data = block->data;
    *size = block->length;
    return true;
}

Id block_buffer_copy(const std::uint8_t* data, std::size_t size) {
    Block block;
    block.memory = std::malloc(size > 0 ? size : 1);
    if (block.memory == nullptr) return nullptr;
    if (size > 0) std::memcpy(block.memory, data, size);
    block.memory_size = size;
    block.data = static_cast<std::uint8_t*>(block.memory);
    block.length = size;
    block.owner = Block::Owner::kHost;
    return block_new(block);
}

Id sample_buffer_new(Id data, Id format, Time presentation, Time duration, std::size_t size) {
    define_classes();
    auto* sample = new SampleBuffer;
    sample->data = data != nullptr ? objc::retain(data) : nullptr;
    sample->format = format != nullptr ? objc::retain(format) : nullptr;
    sample->count = 1;
    sample->timing = {{duration, presentation, Time{}}};
    sample->sizes = {size};
    Id object = fnd::make_instance(g_sample_class);
    fnd::state_slot(object) = sample;
    return object;
}

Id sample_attachments(Id object, bool create) {
    SampleBuffer* sample = sample_buffer(object);
    if (sample == nullptr) return nullptr;
    if (sample->attachments == nullptr && create) {
        std::vector<Id> entries;
        for (long i = 0; i < std::max(1L, sample->count); ++i)
            entries.push_back(fnd::msg(fnd::cmsg(fnd::g_classes.mutable_dictionary, "alloc"), "init"));
        sample->attachments = fnd::new_array(entries);
        for (Id entry : entries) objc::release(entry);
    }
    if (sample->attachments == nullptr) return nullptr;
    const std::vector<Id>* items = fnd::array_items(sample->attachments);
    return items != nullptr && !items->empty() ? items->front() : nullptr;
}

Id key_not_sync() { return define_classes(), g_key_not_sync; }

}  // namespace media

namespace {

// ---- CMBlockBuffer.

std::int32_t block_create(void*, void* memory, std::size_t block_length, void* block_allocator,
                          const BlockSource* source, std::size_t offset, std::size_t data_length, std::uint32_t,
                          Id* out) {
    if (out == nullptr) return kBlockBadPointer;
    *out = nullptr;
    if (block_length == 0 || data_length > block_length) return kBlockBadLength;
    if (offset > block_length - data_length) return kBlockBadOffset;
    Block block;
    block.memory_size = block_length;
    const Id client = cf_client_allocator(block_allocator);
    if (source != nullptr) {
        block.source = *source;
        block.owner = Block::Owner::kCustom;
        block.memory = memory != nullptr
                           ? memory
                           : (source->allocate != nullptr ? source->allocate(source->refcon, block_length) : nullptr);
    } else if (memory != nullptr) {
        block.memory = memory;
        block.owner = block_allocator == cf_allocator_null() ? Block::Owner::kNone
                      : client != nullptr                    ? Block::Owner::kAllocator
                                                             : Block::Owner::kClient;
    } else if (client != nullptr) {
        block.memory = cf_allocator_allocate(client, block_length);
        block.owner = Block::Owner::kAllocator;
    } else {
        block.memory = std::malloc(block_length);
        block.owner = Block::Owner::kHost;
    }
    if (block.memory == nullptr) return kBlockAllocationFailed;
    if (block.owner == Block::Owner::kAllocator) block.parent = objc::retain(client);
    block.data = static_cast<std::uint8_t*>(block.memory) + offset;
    block.length = data_length;
    *out = block_new(block);
    return kNoErr;
}

std::int32_t block_create_contiguous(void*, Id source, void*, const BlockSource*, std::size_t offset,
                                     std::size_t data_length, std::uint32_t flags, Id* out) {
    if (out == nullptr) return kBlockBadPointer;
    *out = nullptr;
    const Block* from = block_of(source);
    if (from == nullptr) return kBlockBadPointer;
    if (offset > from->length) return kBlockBadOffset;
    if (data_length == 0) data_length = from->length - offset;
    if (data_length > from->length - offset) return kBlockBadLength;
    if ((flags & kAlwaysCopyData) != 0) {
        *out = media::block_buffer_copy(from->data + offset, data_length);
        return *out != nullptr ? kNoErr : kBlockAllocationFailed;
    }
    Block block;
    block.data = from->data + offset;
    block.length = data_length;
    block.owner = Block::Owner::kParent;
    block.parent = objc::retain(source);
    *out = block_new(block);
    return kNoErr;
}

std::int32_t block_data_pointer(Id buffer, std::size_t offset, std::size_t* length_at_offset, std::size_t* total_length,
                                char** pointer) {
    const Block* block = block_of(buffer);
    if (block == nullptr) return kBlockBadPointer;
    if (offset >= block->length) return kBlockBadOffset;
    if (length_at_offset != nullptr) *length_at_offset = block->length - offset;
    if (total_length != nullptr) *total_length = block->length;
    if (pointer != nullptr) *pointer = reinterpret_cast<char*>(block->data + offset);
    return kNoErr;
}

std::int32_t block_replace(const void* bytes, Id buffer, std::size_t offset, std::size_t length) {
    const Block* block = block_of(buffer);
    if (block == nullptr || bytes == nullptr) return kBlockBadPointer;
    if (offset > block->length) return kBlockBadOffset;
    if (length > block->length - offset) return kBlockBadLength;
    std::memcpy(block->data + offset, bytes, length);
    return kNoErr;
}

// ---- CMFormatDescription.

std::int32_t format_from_sets(std::uint32_t codec, std::size_t minimum, std::size_t count,
                              const std::uint8_t* const* pointers, const std::size_t* sizes, int nal_length_size,
                              Id extensions, Id* out) {
    if (out == nullptr) return kFormatInvalidParameter;
    *out = nullptr;
    if (count < minimum || pointers == nullptr || sizes == nullptr) return kFormatInvalidParameter;
    if (nal_length_size != 1 && nal_length_size != 2 && nal_length_size != 4) return kFormatInvalidParameter;
    FormatDescription format;
    format.codec = codec;
    format.nal_length_size = nal_length_size;
    for (std::size_t i = 0; i < count; ++i) {
        if (pointers[i] == nullptr || sizes[i] == 0) return kFormatInvalidParameter;
        format.parameter_sets.emplace_back(pointers[i], pointers[i] + sizes[i]);
    }
    const auto size = dimensions_of(codec, format.parameter_sets);
    if (!size) return kFormatInvalidParameter;
    format.width = size->width;
    format.height = size->height;
    format.extensions = extensions != nullptr ? objc::retain(extensions) : nullptr;
    *out = media::format_description_new(std::move(format));
    return kNoErr;
}

std::int32_t format_from_h264(void*, std::size_t count, const std::uint8_t* const* pointers, const std::size_t* sizes,
                              int nal_length_size, Id* out) {
    return format_from_sets(media::kCodecH264, 2, count, pointers, sizes, nal_length_size, nullptr, out);
}

std::int32_t format_from_hevc(void*, std::size_t count, const std::uint8_t* const* pointers, const std::size_t* sizes,
                              int nal_length_size, Id extensions, Id* out) {
    return format_from_sets(media::kCodecHevc, 3, count, pointers, sizes, nal_length_size, extensions, out);
}

std::int32_t format_create(void*, std::uint32_t codec, std::int32_t width, std::int32_t height, Id extensions,
                           Id* out) {
    if (out == nullptr) return kFormatInvalidParameter;
    FormatDescription format;
    format.codec = codec;
    format.width = width;
    format.height = height;
    if (extensions != nullptr) {
        const Id atoms = fnd::msg(extensions, "objectForKey:", g_key_atoms);
        const Id atom = atoms != nullptr
                            ? fnd::msg(atoms, "objectForKey:", fnd::constant_string(is_hevc(codec) ? "hvcC" : "avcC"))
                            : nullptr;
        if (atom != nullptr && fnd::is_kind(atom, fnd::g_classes.data) &&
            !sets_from_atom(codec, fnd::data_view(atom), format)) {
            format.parameter_sets.clear();
        }
        format.extensions = objc::retain(extensions);
    }
    *out = media::format_description_new(std::move(format));
    return kNoErr;
}

std::int32_t parameter_set_at(Id object, bool hevc, std::size_t index, const std::uint8_t** pointer, std::size_t* size,
                              std::size_t* count, int* nal_length_size) {
    const FormatDescription* format = media::format_description(object);
    if (format == nullptr || is_hevc(format->codec) != hevc) return kFormatInvalidParameter;
    if (count != nullptr) *count = format->parameter_sets.size();
    if (nal_length_size != nullptr) *nal_length_size = format->nal_length_size;
    if (index >= format->parameter_sets.size()) {
        // Callers ask for the count with no out-pointers before they index.
        return pointer == nullptr && size == nullptr ? kNoErr : kFormatInvalidParameter;
    }
    if (pointer != nullptr) *pointer = format->parameter_sets[index].data();
    if (size != nullptr) *size = format->parameter_sets[index].size();
    return kNoErr;
}
std::int32_t h264_parameter_set(Id format, std::size_t index, const std::uint8_t** pointer, std::size_t* size,
                                std::size_t* count, int* nal) {
    return parameter_set_at(format, false, index, pointer, size, count, nal);
}
std::int32_t hevc_parameter_set(Id format, std::size_t index, const std::uint8_t** pointer, std::size_t* size,
                                std::size_t* count, int* nal) {
    return parameter_set_at(format, true, index, pointer, size, count, nal);
}

Dimensions format_dimensions(Id object) {
    const FormatDescription* format = media::format_description(object);
    return format != nullptr ? Dimensions{format->width, format->height} : Dimensions{0, 0};
}
std::uint32_t format_subtype(Id object) {
    const FormatDescription* format = media::format_description(object);
    return format != nullptr ? format->codec : 0;
}

// ---- CMSampleBuffer.

std::int32_t sample_create(void*, Id data, unsigned char ready, void*, void*, Id format, long count, long timing_count,
                           const SampleTiming* timing, long size_count, const std::size_t* sizes, Id* out) {
    if (out == nullptr) return kSampleParameterMissing;
    *out = nullptr;
    if (count < 0 || timing_count < 0 || size_count < 0 || (timing_count > 0 && timing == nullptr) ||
        (size_count > 0 && sizes == nullptr)) {
        return kSampleParameterMissing;
    }
    auto* sample = new (std::nothrow) SampleBuffer;
    if (sample == nullptr) return kSampleAllocationFailed;
    sample->data = data != nullptr ? objc::retain(data) : nullptr;
    sample->format = format != nullptr ? objc::retain(format) : nullptr;
    sample->ready = ready != 0;
    sample->count = count;
    if (timing_count > 0) sample->timing.assign(timing, timing + timing_count);
    if (size_count > 0) sample->sizes.assign(sizes, sizes + size_count);
    Id object = fnd::make_instance(g_sample_class);
    fnd::state_slot(object) = sample;
    *out = object;
    return kNoErr;
}

unsigned char sample_is_valid(Id object) { return media::sample_buffer(object) != nullptr ? 1 : 0; }
unsigned char sample_is_ready(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr && sample->ready ? 1 : 0;
}
Id sample_data(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr ? sample->data : nullptr;
}
Id sample_format(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr ? sample->format : nullptr;
}
Id sample_image(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr ? sample->image : nullptr;
}
long sample_count(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr ? sample->count : 0;
}
Time sample_presentation(Id object) {
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr && !sample->timing.empty() ? sample->timing.front().presentation : Time{};
}
Id sample_attachments_array(Id object, unsigned char create) {
    media::sample_attachments(object, create != 0);
    const SampleBuffer* sample = media::sample_buffer(object);
    return sample != nullptr ? sample->attachments : nullptr;
}

// Only pixel buffers carry attachments here; the copy is the caller's to release.
Id copy_attachments(void*, Id target, std::uint32_t) {
    const media::PixelBuffer* buffer = media::pixel_buffer(target);
    if (buffer == nullptr || buffer->attachments == nullptr) return nullptr;
    return fnd::msg(buffer->attachments, "copy");
}

Time time_make(std::int64_t value, std::int32_t timescale) { return Time{value, timescale, media::kTimeValid, 0}; }
double time_seconds(Time time) {
    if ((time.flags & media::kTimeValid) == 0 || time.timescale == 0) return std::numeric_limits<double>::quiet_NaN();
    return static_cast<double>(time.value) / time.timescale;
}

}  // namespace

loader::HostLibrary make_coremedia() {
    define_classes();
    loader::HostLibrary library{std::string(kCoreMediaInstallName)};
    define(library, "_CMBlockBufferCreateWithMemoryBlock", &block_create);
    define(library, "_CMBlockBufferCreateContiguous", &block_create_contiguous);
    define(library, "_CMBlockBufferGetDataPointer", &block_data_pointer);
    define(library, "_CMBlockBufferReplaceDataBytes", &block_replace);
    define(library, "_CMVideoFormatDescriptionCreate", &format_create);
    define(library, "_CMVideoFormatDescriptionCreateFromH264ParameterSets", &format_from_h264);
    define(library, "_CMVideoFormatDescriptionCreateFromHEVCParameterSets", &format_from_hevc);
    define(library, "_CMVideoFormatDescriptionGetH264ParameterSetAtIndex", &h264_parameter_set);
    define(library, "_CMVideoFormatDescriptionGetHEVCParameterSetAtIndex", &hevc_parameter_set);
    define(library, "_CMVideoFormatDescriptionGetDimensions", &format_dimensions);
    define(library, "_CMFormatDescriptionGetMediaSubType", &format_subtype);
    define(library, "_CMSampleBufferCreate", &sample_create);
    define(library, "_CMSampleBufferIsValid", &sample_is_valid);
    define(library, "_CMSampleBufferDataIsReady", &sample_is_ready);
    define(library, "_CMSampleBufferGetDataBuffer", &sample_data);
    define(library, "_CMSampleBufferGetFormatDescription", &sample_format);
    define(library, "_CMSampleBufferGetImageBuffer", &sample_image);
    define(library, "_CMSampleBufferGetNumSamples", &sample_count);
    define(library, "_CMSampleBufferGetPresentationTimeStamp", &sample_presentation);
    define(library, "_CMSampleBufferGetSampleAttachmentsArray", &sample_attachments_array);
    define(library, "_CMCopyDictionaryOfAttachments", &copy_attachments);
    define(library, "_CMTimeMake", &time_make);
    define(library, "_CMTimeGetSeconds", &time_seconds);
    define(library, "_kCMTimeInvalid", &g_time_invalid);
    define(library, "_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms", &g_key_atoms);
    define(library, "_kCMSampleAttachmentKey_NotSync", &g_key_not_sync);
    return library;
}

}  // namespace nightcap::darwin
