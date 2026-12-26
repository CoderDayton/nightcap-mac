// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bindings.h"

#include "copy_order.h"
#include "nightcap/perf/trace.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <string>
#include <utility>

namespace nightcap::metal {
namespace {

using graphics::VulkanFail;

Error Unbound(const char* what, const ShaderLayout::Slot& slot) {
    constexpr const char* kStages[] = {"vertex", "fragment", "kernel"};
    return Error{
        std::string("the ") + kStages[static_cast<std::size_t>(slot.stage)] + " function reads " + what + " " +
        std::to_string(slot.index) + ", which has nothing usable bound"};
}

std::uint64_t Mix(std::span<const std::uint64_t> words) {
    std::uint64_t hash = 0x9e3779b97f4a7c15ULL;
    for (const std::uint64_t word : words) {
        hash ^= word + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
    }
    return hash;
}

}  // namespace

struct DescriptorCache::Pools {
    std::shared_ptr<Device> device;
    VkDevice vk = VK_NULL_HANDLE;
    std::mutex lock;
    std::vector<VkDescriptorPool> pools;
    std::size_t current = 0;

    ~Pools() {
        for (const VkDescriptorPool pool : pools) vkDestroyDescriptorPool(vk, pool, nullptr);
    }

    Result<std::pair<VkDescriptorPool, VkDescriptorSet>> Allocate(VkDescriptorSetLayout layout) {
        const std::lock_guard guard(lock);
        for (std::size_t tried = 0; tried < pools.size(); ++tried, current = (current + 1) % pools.size()) {
            VkDescriptorSetAllocateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            info.descriptorPool = pools[current];
            info.descriptorSetCount = 1;
            info.pSetLayouts = &layout;
            VkDescriptorSet set = VK_NULL_HANDLE;
            const VkResult result = vkAllocateDescriptorSets(vk, &info, &set);
            if (result == VK_SUCCESS) return std::pair{pools[current], set};
            if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL) {
                return VulkanFail("vkAllocateDescriptorSets", result);
            }
        }
        constexpr VkDescriptorPoolSize kSizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1024},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1024},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2048},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64},
            {VK_DESCRIPTOR_TYPE_SAMPLER, 1024}};
        VkDescriptorPoolCreateInfo create{};
        create.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        create.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        create.maxSets = 768;
        create.poolSizeCount = static_cast<std::uint32_t>(std::size(kSizes));
        create.pPoolSizes = kSizes;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        const perf::TraceScope zone(perf::ActiveProfileTrace(), "grow descriptor pool", "metal");
        if (const VkResult result = vkCreateDescriptorPool(vk, &create, nullptr, &pool); result != VK_SUCCESS) {
            return VulkanFail("vkCreateDescriptorPool", result);
        }
        pools.push_back(pool);
        current = pools.size() - 1;
        VkDescriptorSetAllocateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        info.descriptorPool = pool;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (const VkResult result = vkAllocateDescriptorSets(vk, &info, &set); result != VK_SUCCESS) {
            return VulkanFail("vkAllocateDescriptorSets", result);
        }
        return std::pair{pool, set};
    }

    void Free(VkDescriptorPool pool, VkDescriptorSet set) {
        const std::lock_guard guard(lock);
        vkFreeDescriptorSets(vk, pool, 1, &set);
    }
};

namespace {

std::int64_t SteadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::atomic<std::uint64_t>& LiveSets() {
    static std::atomic<std::uint64_t> live{0};
    return live;
}

}

std::uint64_t CachedDescriptorSets() { return LiveSets().load(std::memory_order_relaxed); }

struct DescriptorCache::Held {
    std::shared_ptr<const void> resource;
    bool dead = false;
};

struct DescriptorCache::Entry {
    std::shared_ptr<Pools> pools;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    static constexpr std::size_t kInline = 32;
    std::array<std::uint64_t, kInline> inline_contents{};
    std::vector<std::uint64_t> spilled;
    std::size_t length = 0;
    std::uint64_t hash = 0;
    std::vector<std::shared_ptr<Held>> holds;
    std::uint64_t used = 0;
    std::uint64_t stamp = 0;
    std::uint64_t kept_by = 0;

    Entry() { LiveSets().fetch_add(1, std::memory_order_relaxed); }
    ~Entry() {
        pools->Free(pool, set);
        LiveSets().fetch_sub(1, std::memory_order_relaxed);
    }
    Entry(const Entry&) = delete;
    Entry& operator=(const Entry&) = delete;

    std::span<const std::uint64_t> contents() const {
        return length <= kInline ? std::span<const std::uint64_t>(inline_contents.data(), length)
                                 : std::span<const std::uint64_t>(spilled);
    }
    void Hold(std::span<const std::uint64_t> words) {
        length = words.size();
        if (length <= kInline) {
            std::ranges::copy(words, inline_contents.begin());
        } else {
            spilled.assign(words.begin(), words.end());
        }
    }
};

namespace {

std::size_t Spread(std::uint64_t hash) {
    hash ^= hash >> 33;
    hash *= 0xff51afd7ed558ccdULL;
    hash ^= hash >> 33;
    return static_cast<std::size_t>(hash);
}

}

DescriptorCache::DescriptorCache(std::shared_ptr<Device> device) : pools_(std::make_shared<Pools>()) {
    pools_->vk = device->vulkan().device();
    pools_->device = std::move(device);
}

DescriptorCache::~DescriptorCache() {
    std::vector<std::shared_ptr<Entry>> entries;
    {
        const std::lock_guard guard(lock_);
        entries.swap(entries_);
        index_.clear();
    }
}

const DescriptorCache::Index* DescriptorCache::Lookup(std::uint64_t hash,
                                                      std::span<const std::uint64_t> contents) const {
    if (index_.empty()) return nullptr;
    const std::size_t mask = index_.size() - 1;
    for (std::size_t i = Spread(hash) & mask;; i = (i + 1) & mask) {
        const Index& slot = index_[i];
        if (slot.entry == nullptr) return nullptr;
        if (slot.hash == hash && std::ranges::equal(slot.entry->contents(), contents)) return &slot;
    }
}

void DescriptorCache::Place(std::size_t at) {
    const std::size_t mask = index_.size() - 1;
    Entry* entry = entries_[at].get();
    std::size_t i = Spread(entry->hash) & mask;
    while (index_[i].entry != nullptr) i = (i + 1) & mask;
    index_[i] = {entry->hash, entry, at};
}

void DescriptorCache::Reindex() {
    index_.assign(std::max<std::size_t>(1024, std::bit_ceil(entries_.size() * 2 + 1)), Index{});
    for (std::size_t at = 0; at < entries_.size(); ++at) Place(at);
}

template <class Drop>
void DescriptorCache::Evict(Drop drop, std::vector<std::shared_ptr<Entry>>& evicted) {
    std::size_t kept = 0;
    for (std::size_t at = 0; at < entries_.size(); ++at) {
        if (drop(*entries_[at])) {
            evicted.push_back(std::move(entries_[at]));
        } else {
            if (kept != at) entries_[kept] = std::move(entries_[at]);
            ++kept;
        }
    }
    if (kept == entries_.size()) return;
    entries_.resize(kept);
    Reindex();
}

std::size_t DescriptorCache::size() {
    const std::lock_guard guard(lock_);
    return entries_.size();
}

DescriptorCache::Local& DescriptorCache::ThisThread() {
    thread_local Local local;
    return local;
}

void DescriptorCache::Remember(Local* local, std::uint64_t hash, std::uint64_t submission, const Entry* entry) {
    if (local != nullptr) local->slots[hash % local->slots.size()] = {hash, submission, entry};
}

VkDescriptorSet DescriptorCache::Find(std::span<const std::uint64_t> contents, std::uint64_t submission,
                                      std::vector<std::shared_ptr<const void>>& keep, Local* local) {
    const std::uint64_t hash = Mix(contents);
    if (local != nullptr) {
        const Local::Slot& slot = local->slots[hash % local->slots.size()];
        if (slot.entry != nullptr && slot.hash == hash && slot.submission == submission &&
            std::ranges::equal(slot.entry->contents(), contents)) {
            return slot.entry->set;
        }
    }
    std::vector<std::shared_ptr<Entry>> evicted;
    const std::lock_guard guard(lock_);
    if ((++lookups_ & 1023U) == 0) Maintain(false, evicted);
    const Index* found = Lookup(hash, contents);
    if (found == nullptr) return VK_NULL_HANDLE;
    Entry& entry = *found->entry;
    entry.used = generation_;
    entry.stamp = lookups_;
    if (entry.kept_by != submission) {
        keep.push_back(entries_[found->at]);
        entry.kept_by = submission;
    }
    Remember(local, hash, submission, &entry);
    return entry.set;
}

void DescriptorCache::Maintain(bool crowded, std::vector<std::shared_ptr<Entry>>& evicted) {
    const std::int64_t now_ns = SteadyNs();
    if (crowded || now_ns >= next_sweep_ns_) {
        next_sweep_ns_ = now_ns + kSweepNs;
        Sweep(crowded, evicted);
    }
    if (now_ns >= next_orphan_ns_) {
        next_orphan_ns_ = now_ns + kOrphanNs;
        DropOrphans(evicted);
    }
}

void DescriptorCache::DropOrphansNow() {
    std::vector<std::shared_ptr<Entry>> evicted;
    const std::lock_guard guard(lock_);
    DropOrphans(evicted);
}

void DescriptorCache::DropOrphans(std::vector<std::shared_ptr<Entry>>& evicted) {
    bool any = false;
    for (auto it = held_.begin(); it != held_.end();) {
        if (it->second->resource.use_count() > 1) {
            ++it;
            continue;
        }
        it->second->dead = true;
        any = true;
        it = held_.erase(it);
    }
    if (!any) return;
    Evict(
        [](const Entry& entry) {
            return std::ranges::any_of(entry.holds, [](const std::shared_ptr<Held>& held) { return held->dead; });
        },
        evicted);
}

Result<VkDescriptorSet> DescriptorCache::Add(std::span<const std::uint64_t> contents, VkDescriptorSetLayout layout,
                                             std::span<VkWriteDescriptorSet> writes,
                                             std::vector<std::shared_ptr<const void>> holds, std::uint64_t submission,
                                             std::vector<std::shared_ptr<const void>>& keep, Local* local) {
    NIGHTCAP_TRY(made, pools_->Allocate(layout));
    auto entry = std::make_shared<Entry>();
    entry->pools = pools_;
    entry->pool = made.first;
    entry->set = made.second;
    for (VkWriteDescriptorSet& write : writes) write.dstSet = entry->set;
    vkUpdateDescriptorSets(pools_->vk, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    entry->Hold(contents);
    entry->kept_by = submission;
    keep.push_back(entry);
    const std::uint64_t hash = Mix(contents);
    entry->hash = hash;
    Remember(local, hash, submission, entry.get());

    std::vector<std::shared_ptr<Entry>> evicted;
    const std::lock_guard guard(lock_);
    entry->holds.reserve(holds.size());
    for (std::shared_ptr<const void>& resource : holds) {
        std::shared_ptr<Held>& held = held_[resource.get()];
        if (held == nullptr) held = std::make_shared<Held>(Held{std::move(resource)});
        entry->holds.push_back(held);
    }
    entry->used = generation_;
    entry->stamp = ++lookups_;
    entries_.push_back(std::move(entry));
    if (entries_.size() * 2 > index_.size()) {
        Reindex();
    } else {
        Place(entries_.size() - 1);
    }
    const VkDescriptorSet set = entries_.back()->set;
    Maintain(entries_.size() > kMostEntries, evicted);
    return set;
}

void DescriptorCache::Sweep(bool crowded, std::vector<std::shared_ptr<Entry>>& evicted) {
    std::uint64_t oldest_kept = 0;
    if (crowded) {
        std::vector<std::uint64_t> stamps;
        stamps.reserve(entries_.size());
        for (const auto& entry : entries_) stamps.push_back(entry->stamp);
        const auto middle = stamps.begin() + static_cast<std::ptrdiff_t>(stamps.size() / 2);
        std::nth_element(stamps.begin(), middle, stamps.end());
        oldest_kept = *middle;
    }
    const std::uint64_t generation = generation_;
    Evict([&](const Entry& entry) { return crowded ? entry.stamp < oldest_kept : entry.used + 1 < generation; },
          evicted);
    ++generation_;
}

namespace {

std::size_t PointerSpot(const void* pointer) {
    return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(pointer) >> 4) * 0x9E3779B97F4A7C15ULL >> 32);
}

}

void TextureReads::Place(const Texture* texture) {
    const std::size_t mask = slots_.size() - 1;
    std::size_t at = PointerSpot(texture) & mask;
    while (slots_[at] != nullptr) at = (at + 1) & mask;
    slots_[at] = texture;
}

void TextureReads::Add(const std::shared_ptr<Texture>& texture) {
    const Texture* const key = texture.get();
    if (!slots_.empty()) {
        const std::size_t mask = slots_.size() - 1;
        for (std::size_t at = PointerSpot(key) & mask; slots_[at] != nullptr; at = (at + 1) & mask) {
            if (slots_[at] == key) return;
        }
    }
    items_.push_back(texture);
    if (items_.size() * 2 > slots_.size()) {
        slots_.assign(std::max<std::size_t>(64, slots_.size() * 2), nullptr);
        for (const std::shared_ptr<Texture>& item : items_) Place(item.get());
    } else {
        Place(key);
    }
}

void TextureReads::Clear() {
    if (items_.empty()) return;
    items_.clear();
    std::ranges::fill(slots_, nullptr);
}

VkImageLayout ShaderImageLayout(const Texture& texture) {
    return (texture.descriptor().usage & kTextureUsageShaderWrite) != 0 ? VK_IMAGE_LAYOUT_GENERAL
                                                                        : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void EncodeTotals::Add(const EncodeCounts& counts) {
    constexpr auto kRelaxed = std::memory_order_relaxed;
    draws.fetch_add(counts.draws, kRelaxed);
    passes.fetch_add(counts.passes, kRelaxed);
    splits.fetch_add(counts.splits, kRelaxed);
    state_calls.fetch_add(counts.state_calls, kRelaxed);
    state_skipped.fetch_add(counts.state_skipped, kRelaxed);
    set_binds.fetch_add(counts.set_binds, kRelaxed);
    set_skipped.fetch_add(counts.set_skipped, kRelaxed);
    set_writes.fetch_add(counts.set_writes, kRelaxed);
    pushes.fetch_add(counts.pushes, kRelaxed);
    push_skipped.fetch_add(counts.push_skipped, kRelaxed);
    depth_passes.fetch_add(counts.depth_passes, kRelaxed);
    depth_draws.fetch_add(counts.depth_draws, kRelaxed);
    buffer_set_binds.fetch_add(counts.buffer_set_binds, kRelaxed);
    pushes_with_buffer_set.fetch_add(counts.pushes_with_buffer_set, kRelaxed);
}

EncodeCounts EncodeTotals::Take() {
    constexpr auto kRelaxed = std::memory_order_relaxed;
    return {
        draws.exchange(0, kRelaxed),
        passes.exchange(0, kRelaxed),
        splits.exchange(0, kRelaxed),
        state_calls.exchange(0, kRelaxed),
        state_skipped.exchange(0, kRelaxed),
        set_binds.exchange(0, kRelaxed),
        set_skipped.exchange(0, kRelaxed),
        set_writes.exchange(0, kRelaxed),
        pushes.exchange(0, kRelaxed),
        push_skipped.exchange(0, kRelaxed),
        depth_passes.exchange(0, kRelaxed),
        depth_draws.exchange(0, kRelaxed),
        buffer_set_binds.exchange(0, kRelaxed),
        pushes_with_buffer_set.exchange(0, kRelaxed)};
}

EncodeTotals& EncodeTotalsNow() {
    static EncodeTotals totals;
    return totals;
}

namespace {

BoundSets* BoundFor(const ShaderResources& resources) {
    BoundSets* bound = resources.bound;
    if (bound != nullptr && bound->layout != resources.layout->layout) {
        bound->layout = resources.layout->layout;
        bound->sets = {};
        for (std::vector<std::uint64_t>& contents : bound->contents) contents.clear();
    }
    return bound;
}

Result<VkDescriptorSet> WriteSet(const ShaderResources& resources, std::uint32_t set,
                                 std::span<const std::uint64_t> contents) {
    const ShaderLayout& layout = *resources.layout;
    const std::vector<std::uint32_t>& members = layout.by_set[set];
    std::vector<VkDescriptorBufferInfo> buffers(members.size());
    std::vector<VkDescriptorImageInfo> images(members.size());
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(members.size());
    std::vector<std::shared_ptr<const void>> holds;
    holds.reserve(members.size() + 1);
    if (resources.render_owner != nullptr) holds.push_back(*resources.render_owner);
    if (resources.compute_owner != nullptr) holds.push_back(*resources.compute_owner);
    for (std::size_t n = 0; n < members.size(); ++n) {
        const ShaderLayout::Slot& slot = layout.slots[members[n]];
        const StageBindings& bound = (*resources.bindings)[static_cast<std::size_t>(slot.stage)];
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstBinding = slot.binding;
        write.descriptorCount = 1;
        if (slot.kind == air::SlotKind::kBuffer) {
            const std::shared_ptr<Buffer>& buffer = bound.buffers[slot.index].buffer;
            const bool uniform = slot.uniform_bytes != 0;
            write.descriptorType =
                uniform ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            buffers[n] = {buffer->handle(), 0, uniform ? slot.uniform_bytes : VK_WHOLE_SIZE};
            write.pBufferInfo = &buffers[n];
            holds.push_back(buffer);
        } else if (slot.kind == air::SlotKind::kTexture) {
            const std::shared_ptr<Texture>& texture = bound.textures[slot.index];
            write.descriptorType = slot.storage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            images[n] = {VK_NULL_HANDLE, texture->view(), ShaderImageLayout(*texture)};
            write.pImageInfo = &images[n];
            holds.push_back(texture);
        } else {
            const std::shared_ptr<Sampler>& sampler = bound.samplers[slot.index];
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            images[n] = {sampler->Biased(resources.mip_bias), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
            write.pImageInfo = &images[n];
            holds.push_back(sampler);
        }
        writes.push_back(write);
    }
    return resources.cache->Add(contents, layout.sets[set], writes, std::move(holds), resources.submission,
                                *resources.keep, resources.local);
}

}

bool UniformsFit(const ShaderLayout& layout, const Bindings& bindings) {
    return std::ranges::all_of(layout.uniforms, [&](std::uint32_t member) {
        const ShaderLayout::Slot& slot = layout.slots[member];
        const StageBindings::BufferBinding& bound = bindings[static_cast<std::size_t>(slot.stage)].buffers[slot.index];
        if (bound.buffer == nullptr) return true;
        const std::uint64_t length = bound.buffer->length();
        return bound.offset % layout.device->capabilities().uniform_alignment == 0 && bound.offset <= 0xFFFFFFFFU &&
               bound.offset <= length && length - bound.offset >= slot.uniform_bytes;
    });
}

Result<void> BindSets(const ShaderResources& resources, std::uint32_t kinds, bool moved) {
    const ShaderLayout& layout = *resources.layout;
    BoundSets* given = BoundFor(resources);
    constexpr std::uint32_t kBuffers = air::DescriptorSet(air::SlotKind::kBuffer);
    const auto uniform_count = static_cast<std::uint32_t>(layout.uniforms.size());
    std::array<std::uint32_t, kMostUniformBlocks> uniforms{};
    for (std::uint32_t i = 0; i < uniform_count; ++i) {
        const ShaderLayout::Slot& slot = layout.slots[layout.uniforms[i]];
        uniforms[i] = static_cast<std::uint32_t>(
            (*resources.bindings)[static_cast<std::size_t>(slot.stage)].buffers[slot.index].offset);
    }
    const auto bind = [&](std::uint32_t set, VkDescriptorSet to) {
        const bool offsets = set == kBuffers && uniform_count != 0;
        if (given != nullptr && given->sets[set] == to && (!offsets || given->uniforms == uniforms)) {
            if (resources.counts != nullptr) ++resources.counts->set_skipped;
            return;
        }
        vkCmdBindDescriptorSets(resources.commands, resources.bind_point, layout.layout, set, 1, &to,
                                offsets ? uniform_count : 0, offsets ? uniforms.data() : nullptr);
        if (given != nullptr) {
            given->sets[set] = to;
            if (offsets) given->uniforms = uniforms;
        }
        if (resources.counts != nullptr) {
            ++resources.counts->set_binds;
            if (set == kBuffers) ++resources.counts->buffer_set_binds;
        }
    };
    if (moved && uniform_count != 0 && (kinds & (1U << kBuffers)) == 0) {
        if (given != nullptr && given->sets[kBuffers] != VK_NULL_HANDLE) {
            bind(kBuffers, given->sets[kBuffers]);
        } else {
            kinds |= 1U << kBuffers;
        }
    }
    thread_local std::vector<std::uint64_t> contents;
    for (std::uint32_t set = 0; set < layout.sets.size(); ++set) {
        const std::vector<std::uint32_t>& members = layout.by_set[set];
        if ((kinds & (1U << set)) == 0 || members.empty()) continue;
        contents.assign(1, reinterpret_cast<std::uint64_t>(layout.sets[set]));
        for (const std::uint32_t member : members) {
            const ShaderLayout::Slot& slot = layout.slots[member];
            const StageBindings& bound = (*resources.bindings)[static_cast<std::size_t>(slot.stage)];
            VkDescriptorType type =
                slot.uniform_bytes != 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            if (slot.kind == air::SlotKind::kBuffer) {
                const std::shared_ptr<Buffer>& buffer = bound.buffers[slot.index].buffer;
                if (buffer == nullptr) return std::unexpected(Unbound("buffer", slot));
                if (resources.copies != nullptr) resources.copies->Use(*buffer, true);
                contents.push_back(reinterpret_cast<std::uint64_t>(buffer->handle()));
            } else if (slot.kind == air::SlotKind::kTexture) {
                const std::shared_ptr<Texture>& texture = bound.textures[slot.index];
                const bool usable = texture != nullptr && !texture->is_drawable() &&
                                    (!slot.storage || (texture->descriptor().usage & kTextureUsageShaderWrite) != 0);
                if (!usable) return std::unexpected(Unbound("texture", slot));
                type = slot.storage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                contents.push_back(reinterpret_cast<std::uint64_t>(texture->view()));
                contents.push_back(static_cast<std::uint32_t>(ShaderImageLayout(*texture)));
                resources.textures->Add(texture);
            } else {
                const std::shared_ptr<Sampler>& sampler = bound.samplers[slot.index];
                if (sampler == nullptr) return std::unexpected(Unbound("sampler", slot));
                type = VK_DESCRIPTOR_TYPE_SAMPLER;
                contents.push_back(reinterpret_cast<std::uint64_t>(sampler->Biased(resources.mip_bias)));
            }
            contents.push_back((std::uint64_t{slot.binding} << 32) | static_cast<std::uint32_t>(type));
        }
        if (given != nullptr && given->sets[set] != VK_NULL_HANDLE && given->contents[set] == contents) {
            bind(set, given->sets[set]);
            continue;
        }
        VkDescriptorSet allocated =
            resources.cache->Find(contents, resources.submission, *resources.keep, resources.local);
        if (allocated == VK_NULL_HANDLE) {
            NIGHTCAP_TRY(made, WriteSet(resources, set, contents));
            allocated = made;
            if (resources.counts != nullptr) ++resources.counts->set_writes;
        }
        if (given != nullptr) given->contents[set].swap(contents);
        bind(set, allocated);
    }
    return {};
}

Result<void> PushBufferOffsets(const ShaderResources& resources) {
    const ShaderLayout& layout = *resources.layout;
    if (layout.push_bytes == 0) return {};
    std::array<std::uint32_t, 2 * air::kMostBuffersPerStage> offsets{};
    for (const std::uint32_t member : layout.by_set[air::DescriptorSet(air::SlotKind::kBuffer)]) {
        const ShaderLayout::Slot& slot = layout.slots[member];
        if (slot.uniform_bytes != 0) continue;
        const std::uint64_t offset =
            (*resources.bindings)[static_cast<std::size_t>(slot.stage)].buffers[slot.index].offset;
        if (offset % 4 != 0 || offset > 0xFFFFFFFFU) return std::unexpected(Unbound("buffer", slot));
        offsets[slot.push_offset / 4] = static_cast<std::uint32_t>(offset);
    }
    if (layout.position_scale) {
        offsets[air::kScaledTexturesPushConstant / 4] = resources.scaled_textures;
        std::memcpy(&offsets[air::kTextureScalePushConstant / 4], resources.texture_scale.data(),
                    sizeof resources.texture_scale);
        std::memcpy(&offsets[air::kPositionScalePushConstant / 4], resources.position_scale.data(),
                    sizeof resources.position_scale);
    }
    if (resources.counts != nullptr) ++resources.counts->pushes;
    vkCmdPushConstants(resources.commands, layout.layout, layout.push_stages, 0, layout.push_bytes, offsets.data());
    return {};
}

}  // namespace nightcap::metal
