// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_BINDINGS_H_
#define NIGHTCAP_SRC_METAL_BINDINGS_H_

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {

struct StageBindings {
    struct BufferBinding {
        std::shared_ptr<Buffer> buffer;
        std::uint64_t offset = 0;
    };
    std::array<BufferBinding, kBufferSlots> buffers;
    std::array<std::shared_ptr<Texture>, kTextureSlots> textures;
    std::array<std::shared_ptr<Sampler>, kSamplerSlots> samplers;

    // Writes go through these, so Clear knows how far slots were used.
    BufferBinding& WriteBuffer(std::size_t slot) { return Mark(buffers, buffers_end_, slot); }
    std::shared_ptr<Texture>& WriteTexture(std::size_t slot) { return Mark(textures, textures_end_, slot); }
    std::shared_ptr<Sampler>& WriteSampler(std::size_t slot) { return Mark(samplers, samplers_end_, slot); }

    // Every pass starts from nothing bound. Resetting all 175 slots took about
    // 275 ns a pass against 55 ns for the few a game uses (-O2, Nov 2026).
    void Clear() {
        std::fill_n(buffers.begin(), buffers_end_, BufferBinding{});
        std::fill_n(textures.begin(), textures_end_, nullptr);
        std::fill_n(samplers.begin(), samplers_end_, nullptr);
        buffers_end_ = textures_end_ = samplers_end_ = 0;
    }

private:
    template <class Slots>
    static typename Slots::value_type& Mark(Slots& slots, std::size_t& end, std::size_t slot) {
        end = std::max(end, slot + 1);
        return slots[slot];
    }

    std::size_t buffers_end_ = 0;
    std::size_t textures_end_ = 0;
    std::size_t samplers_end_ = 0;
};
// Indexed by air::Stage.
using Bindings = std::array<StageBindings, 3>;

std::uint64_t CachedDescriptorSets();

class DescriptorCache {
public:
    explicit DescriptorCache(std::shared_ptr<Device> device);
    ~DescriptorCache();
    DescriptorCache(const DescriptorCache&) = delete;
    DescriptorCache& operator=(const DescriptorCache&) = delete;

    struct Entry;
    struct Local {
        struct Slot {
            std::uint64_t hash = 0;
            std::uint64_t submission = 0;
            const Entry* entry = nullptr;
        };
        std::array<Slot, 1024> slots{};
    };
    static Local& ThisThread();

    VkDescriptorSet Find(std::span<const std::uint64_t> contents, std::uint64_t submission,
                         std::vector<std::shared_ptr<const void>>& keep, Local* local = nullptr);
    Result<VkDescriptorSet> Add(std::span<const std::uint64_t> contents, VkDescriptorSetLayout layout,
                                std::span<VkWriteDescriptorSet> writes, std::vector<std::shared_ptr<const void>> holds,
                                std::uint64_t submission, std::vector<std::shared_ptr<const void>>& keep,
                                Local* local = nullptr);
    std::size_t size();
    void DropOrphansNow();

    static constexpr std::size_t kMostEntries = 16384;
    static constexpr std::int64_t kSweepNs = 1'000'000'000;
    static constexpr std::int64_t kOrphanNs = 100'000'000;

private:
    struct Pools;
    struct Held;
    struct Index {
        std::uint64_t hash = 0;
        Entry* entry = nullptr;
        std::size_t at = 0;
    };
    void Maintain(bool crowded, std::vector<std::shared_ptr<Entry>>& evicted);
    void Sweep(bool crowded, std::vector<std::shared_ptr<Entry>>& evicted);
    void DropOrphans(std::vector<std::shared_ptr<Entry>>& evicted);
    template <class Drop>
    void Evict(Drop drop, std::vector<std::shared_ptr<Entry>>& evicted);
    const Index* Lookup(std::uint64_t hash, std::span<const std::uint64_t> contents) const;
    void Place(std::size_t at);
    void Reindex();
    static void Remember(Local* local, std::uint64_t hash, std::uint64_t submission, const Entry* entry);

    std::shared_ptr<Pools> pools_;
    std::mutex lock_;
    std::vector<std::shared_ptr<Entry>> entries_;
    std::vector<Index> index_;
    std::unordered_map<const void*, std::shared_ptr<Held>> held_;
    std::uint64_t generation_ = 0;
    std::uint64_t lookups_ = 0;
    std::int64_t next_sweep_ns_ = 0;
    std::int64_t next_orphan_ns_ = 0;
};

struct EncodeCounts {
    std::uint64_t draws = 0;
    std::uint64_t passes = 0;
    std::uint64_t splits = 0;
    std::uint64_t state_calls = 0;
    std::uint64_t state_skipped = 0;
    std::uint64_t set_binds = 0;
    std::uint64_t set_skipped = 0;
    std::uint64_t set_writes = 0;
    std::uint64_t pushes = 0;
    std::uint64_t push_skipped = 0;
    std::uint64_t depth_passes = 0;
    std::uint64_t depth_draws = 0;
    std::uint64_t buffer_set_binds = 0;
    std::uint64_t pushes_with_buffer_set = 0;
};

struct EncodeTotals {
    std::atomic<std::uint64_t> draws{0}, passes{0}, splits{0}, state_calls{0}, state_skipped{0}, set_binds{0},
        set_skipped{0}, set_writes{0}, pushes{0}, push_skipped{0}, depth_passes{0}, depth_draws{0}, buffer_set_binds{0},
        pushes_with_buffer_set{0};
    void Add(const EncodeCounts& counts);
    EncodeCounts Take();
};
EncodeTotals& EncodeTotalsNow();

struct BoundSets {
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 3> sets{};
    std::array<std::vector<std::uint64_t>, 3> contents;
    std::array<std::uint32_t, kMostUniformBlocks> uniforms{};
};

// The textures a pass or dispatch reads, each once, in the order first read.
class TextureReads {
public:
    void Add(const std::shared_ptr<Texture>& texture);
    std::vector<std::shared_ptr<Texture>>& items() { return items_; }
    const std::vector<std::shared_ptr<Texture>>& items() const { return items_; }
    void Clear();

private:
    void Place(const Texture* texture);

    std::vector<std::shared_ptr<Texture>> items_;
    // Open addressing on the pointer; at most half full.
    std::vector<const Texture*> slots_;
};

// The layout a texture is in while shaders use it: one a shader may write
// stays writable, as a draw's layout cannot change inside a render pass.
VkImageLayout ShaderImageLayout(const Texture& texture);

struct CopyOrder;

struct ShaderResources {
    VkDevice device = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkPipelineBindPoint bind_point = VK_PIPELINE_BIND_POINT_GRAPHICS;
    const ShaderLayout* layout = nullptr;
    const std::shared_ptr<RenderPipeline>* render_owner = nullptr;
    const std::shared_ptr<ComputePipeline>* compute_owner = nullptr;
    const Bindings* bindings = nullptr;
    DescriptorCache* cache = nullptr;
    DescriptorCache::Local* local = nullptr;
    std::uint64_t submission = 0;
    std::vector<std::shared_ptr<const void>>* keep = nullptr;
    TextureReads* textures = nullptr;
    BoundSets* bound = nullptr;
    EncodeCounts* counts = nullptr;
    CopyOrder* copies = nullptr;
    // The upscaler's passes sample textures for the size shown, not the size drawn.
    float mip_bias = 0.0F;
    // Asked over made per axis: 3440 / 2305 at 67% on a 3440-wide screen, 1 unscaled.
    std::array<float, 2> position_scale{1.0F, 1.0F};
    // Fragment texture slots below air::kMostScaledTextureSlots made smaller, and made over asked per axis.
    std::uint32_t scaled_textures = 0;
    std::array<float, 2> texture_scale{1.0F, 1.0F};
};

// Whether Vulkan can bind every uniform buffer of `layout` where Metal's offsets put it. True when one is unbound.
bool UniformsFit(const ShaderLayout& layout, const Bindings& bindings);
// `kinds` has a bit per air::SlotKind; `moved` says uniform buffers' offsets changed. Fails for a slot the
// shaders read unbound.
Result<void> BindSets(const ShaderResources& resources, std::uint32_t kinds, bool moved);
// Fails for an offset a shader cannot address: not a multiple of 4, or 4 GiB on.
Result<void> PushBufferOffsets(const ShaderResources& resources);

}

#endif
