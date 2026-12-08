// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_RECORDER_H_
#define NIGHTCAP_SRC_METAL_RECORDER_H_

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

#include "nightcap/metal/command.h"

namespace nightcap::metal {

enum class Op : std::uint8_t {
    kSetBuffer,
    kSetBufferOffset,
    kSetTexture,
    kSetSampler,
    kSetPipeline,
    kSetDepthStencil,
    kSetViewport,
    kSetScissor,
    kSetCull,
    kSetWinding,
    kSetDepthBias,
    kSetDepthClamp,
    kSetWireframe,
    kSetStencilReference,
    kDraw,
    kDrawIndexed,
    kEndPass,
    kResetKernel,
    kCall,
};

struct Record {
    Op op = Op::kCall;
    std::uint8_t a = 0;
    std::uint8_t b = 0;
    std::uint8_t handle = 0;
    std::uint32_t u0 = 0;
    std::uint64_t wide = 0;
    std::uint32_t u1 = 0;
    std::uint32_t u2 = 0;
    std::uint32_t u3 = 0;
    std::uint32_t u4 = 0;
};
static_assert(sizeof(Record) == 32);

struct RecordedCall {
    const char* what = "";
    std::function<Result<void>(CommandBuffer&)> run;
};

bool HandleHooksInstalled();
void RetainHandle(void* handle);
void ReleaseHandle(void* handle);

template <class T>
struct Known {
    std::vector<std::shared_ptr<T>> objects{nullptr};
    std::vector<std::shared_ptr<T>> handles{nullptr};

    const std::shared_ptr<T>& operator()(const Record& record, std::uint32_t index) const {
        return record.handle != 0 ? handles[index] : objects[index];
    }
    void Clear() {
        objects.clear();
        handles.clear();
    }
};

template <class T>
struct Fresh {
    struct Handle {
        void* handle = nullptr;
        Lookup<T> lookup = nullptr;
        const std::shared_ptr<T>* stable = nullptr;
    };
    std::vector<std::shared_ptr<T>> objects;
    std::vector<Handle> handles;

    void MoveInto(Known<T>& known, std::vector<void*>& retained, bool resolve) {
        known.objects.insert(known.objects.end(), std::make_move_iterator(objects.begin()),
                             std::make_move_iterator(objects.end()));
        objects.clear();
        for (const Handle& held : handles) {
            if (resolve) {
                std::shared_ptr<T> keep;
                known.handles.push_back(held.stable != nullptr ? *held.stable : held.lookup(held.handle, keep));
            }
            retained.push_back(held.handle);
        }
        handles.clear();
    }
    void Clear() {
        objects.clear();
        for (const Handle& held : handles) ReleaseHandle(held.handle);
        handles.clear();
    }
};

struct Lane {
    std::unique_ptr<CommandBuffer> target;
    Known<Buffer> buffers;
    Known<Texture> textures;
    Known<Sampler> samplers;
    Known<RenderPipeline> pipelines;
    Known<const DepthStencil> depth_stencils;
    std::vector<void*> retained;

    Lane() = default;
    Lane(const Lane&) = delete;
    Lane& operator=(const Lane&) = delete;
    ~Lane() { Release(); }
    void Release();
};

struct Chunk {
    std::shared_ptr<Lane> lane;
    std::vector<Record> records;
    Fresh<Buffer> buffers;
    Fresh<Texture> textures;
    Fresh<Sampler> samplers;
    Fresh<RenderPipeline> pipelines;
    Fresh<const DepthStencil> depth_stencils;
    std::vector<Viewport> viewports;
    std::vector<RecordedCall> calls;
    bool commit = false;
    bool shows = false;
    bool drop = false;

    Chunk() = default;
    Chunk(const Chunk&) = delete;
    Chunk& operator=(const Chunk&) = delete;
    ~Chunk() { Clear(); }
    void Clear();
};

class Recorder {
public:
    static constexpr std::size_t kChunkRecords = 512;

    explicit Recorder(std::unique_ptr<CommandBuffer> target);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    void SetBuffer(air::Stage stage, std::uint64_t slot, const std::shared_ptr<Buffer>& buffer, std::uint64_t offset) {
        const std::uint32_t ref = Ref(buffer, chunk_->buffers, buffers_);
        Record& record = Put(Op::kSetBuffer, stage);
        record.u0 = Narrow(slot);
        record.u1 = ref;
        record.wide = offset;
    }
    void SetBufferOffset(air::Stage stage, std::uint64_t slot, std::uint64_t offset) {
        Record& record = Put(Op::kSetBufferOffset, stage);
        record.u0 = Narrow(slot);
        record.wide = offset;
    }
    void SetTexture(air::Stage stage, std::uint64_t slot, const std::shared_ptr<Texture>& texture) {
        const std::uint32_t ref = Ref(texture, chunk_->textures, textures_);
        Record& record = Put(Op::kSetTexture, stage);
        record.u0 = Narrow(slot);
        record.u1 = ref;
    }
    void SetSampler(air::Stage stage, std::uint64_t slot, const std::shared_ptr<Sampler>& sampler) {
        const std::uint32_t ref = Ref(sampler, chunk_->samplers, samplers_);
        Record& record = Put(Op::kSetSampler, stage);
        record.u0 = Narrow(slot);
        record.u1 = ref;
    }
    void SetBuffer(air::Stage stage, std::uint64_t slot, void* handle, Lookup<Buffer> lookup, std::uint64_t offset) {
        std::uint8_t space = 0;
        const std::uint32_t ref = Ref(handle, lookup, chunk_->buffers, buffers_, space);
        Record& record = Put(Op::kSetBuffer, stage);
        record.handle = space;
        record.u0 = Narrow(slot);
        record.u1 = ref;
        record.wide = offset;
    }
    void SetTexture(air::Stage stage, std::uint64_t slot, void* handle, Lookup<Texture> lookup) {
        std::uint8_t space = 0;
        const std::uint32_t ref = RefHere(handle, lookup, chunk_->textures, textures_, space);
        Record& record = Put(Op::kSetTexture, stage);
        record.handle = space;
        record.u0 = Narrow(slot);
        record.u1 = ref;
    }
    void SetSampler(air::Stage stage, std::uint64_t slot, void* handle, Lookup<Sampler> lookup) {
        std::uint8_t space = 0;
        const std::uint32_t ref = Ref(handle, lookup, chunk_->samplers, samplers_, space);
        Record& record = Put(Op::kSetSampler, stage);
        record.handle = space;
        record.u0 = Narrow(slot);
        record.u1 = ref;
    }
    void SetRenderPipeline(void* handle, Lookup<RenderPipeline> lookup) {
        std::uint8_t space = 0;
        const std::uint32_t ref = Ref(handle, lookup, chunk_->pipelines, pipelines_, space);
        Record& record = Put(Op::kSetPipeline);
        record.handle = space;
        record.u1 = ref;
    }
    void SetDepthStencil(void* handle, Lookup<const DepthStencil> lookup) {
        std::uint8_t space = 0;
        const std::uint32_t ref = Ref(handle, lookup, chunk_->depth_stencils, depth_stencils_, space);
        Record& record = Put(Op::kSetDepthStencil);
        record.handle = space;
        record.u1 = ref;
    }
    void SetRenderPipeline(const std::shared_ptr<RenderPipeline>& pipeline) {
        const std::uint32_t ref = Ref(pipeline, chunk_->pipelines, pipelines_);
        Put(Op::kSetPipeline).u1 = ref;
    }
    void SetDepthStencil(const std::shared_ptr<const DepthStencil>& state) {
        const std::uint32_t ref = Ref(state, chunk_->depth_stencils, depth_stencils_);
        Put(Op::kSetDepthStencil).u1 = ref;
    }
    void SetViewport(const Viewport& viewport) {
        Record& record = Put(Op::kSetViewport);
        record.u0 = static_cast<std::uint32_t>(chunk_->viewports.size());
        chunk_->viewports.push_back(viewport);
    }
    void SetScissor(std::uint64_t x, std::uint64_t y, std::uint64_t width, std::uint64_t height) {
        Record& record = Put(Op::kSetScissor);
        record.u1 = Narrow(x);
        record.u2 = Narrow(y);
        record.u3 = Narrow(width);
        record.u4 = Narrow(height);
    }
    void SetWhole(Op op, std::uint64_t value) { Put(op).u0 = Narrow(value); }
    void SetDepthBias(float bias, float slope_scale, float clamp) {
        Record& record = Put(Op::kSetDepthBias);
        record.u1 = std::bit_cast<std::uint32_t>(bias);
        record.u2 = std::bit_cast<std::uint32_t>(slope_scale);
        record.u3 = std::bit_cast<std::uint32_t>(clamp);
    }
    void Mark(Op op) { Put(op); }
    void Draw(Primitive primitive, std::uint32_t first, std::uint32_t count, std::uint32_t instances,
              std::uint32_t base_instance) {
        Record& record = Put(Op::kDraw);
        record.a = Small(static_cast<std::uint64_t>(primitive));
        record.u0 = first;
        record.u1 = count;
        record.u2 = instances;
        record.u3 = base_instance;
    }
    void DrawIndexed(Primitive primitive, std::uint32_t count, bool wide, const std::shared_ptr<Buffer>& indices,
                     std::uint64_t offset, std::uint32_t instances, std::int32_t base_vertex,
                     std::uint32_t base_instance) {
        const std::uint32_t ref = Ref(indices, chunk_->buffers, buffers_);
        Record& record = Put(Op::kDrawIndexed);
        record.a = Small(static_cast<std::uint64_t>(primitive));
        record.b = wide ? 1 : 0;
        record.u0 = count;
        record.wide = offset;
        record.u1 = ref;
        record.u2 = instances;
        record.u3 = std::bit_cast<std::uint32_t>(base_vertex);
        record.u4 = base_instance;
    }
    void DrawIndexed(Primitive primitive, std::uint32_t count, bool wide, void* indices, Lookup<Buffer> lookup,
                     std::uint64_t offset, std::uint32_t instances, std::int32_t base_vertex,
                     std::uint32_t base_instance) {
        std::uint8_t space = 0;
        const std::uint32_t ref = Ref(indices, lookup, chunk_->buffers, buffers_, space);
        Record& record = Put(Op::kDrawIndexed);
        record.a = Small(static_cast<std::uint64_t>(primitive));
        record.b = wide ? 1 : 0;
        record.handle = space;
        record.u0 = count;
        record.wide = offset;
        record.u1 = ref;
        record.u2 = instances;
        record.u3 = std::bit_cast<std::uint32_t>(base_vertex);
        record.u4 = base_instance;
    }

    void Call(const char* what, std::function<Result<void>(CommandBuffer&)> run);
    void Present(std::shared_ptr<Layer::Drawable> drawable);
    void Commit();
    void Drop();

private:
    // What this buffer has referenced so far. The table is borrowed from the
    // recording thread and handed back at commit or drop, emptied by moving
    // to its next era: a slot written in an earlier era reads as empty.
    class Seen {
    public:
        Seen() = default;
        Seen(const Seen&) = delete;
        Seen& operator=(const Seen&) = delete;
        ~Seen() { Free(); }

        std::uint32_t Find(const void* key) const {
            if (table_ == nullptr) return 0;
            const std::size_t mask = table_->slots.size() - 1;
            for (std::size_t at = Spot(key) & mask;; at = (at + 1) & mask) {
                const Slot& slot = table_->slots[at];
                if (slot.era != table_->era) return 0;
                if (slot.key == key) return slot.index;
            }
        }
        void Add(const void* key, std::uint32_t index);
        // Client threads without an autorelease pool leak committed buffers,
        // so a committed recorder keeps no table.
        void Free();

        struct Slot {
            const void* key = nullptr;
            std::uint32_t index = 0;
            std::uint32_t era = 0;
        };
        struct Table {
            std::vector<Slot> slots;
            std::size_t used = 0;
            std::uint32_t era = 1;
        };

    private:
        static std::size_t Spot(const void* key) {
            return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(key) >> 4) * 0x9E3779B97F4A7C15ULL >> 32);
        }
        static constexpr std::size_t kSpareTables = 4;
        static constexpr std::size_t kLargestSpare = std::size_t{1} << 14;
        // The calling thread's spare tables, or null once the thread is ending.
        static std::vector<std::unique_ptr<Table>>* Spares();
        static void Place(Table& table, const void* key, std::uint32_t index);

        std::unique_ptr<Table> table_;
    };

    static std::uint32_t Narrow(std::uint64_t value) {
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, UINT32_MAX));
    }
    static std::uint8_t Small(std::uint64_t value) {
        return static_cast<std::uint8_t>(std::min<std::uint64_t>(value, UINT8_MAX));
    }

    struct Tally {
        std::uint32_t objects = 0;
        std::uint32_t handles = 0;
        std::uintptr_t tag = 0;
    };

    template <class T>
    std::uint32_t Ref(const std::shared_ptr<T>& object, Fresh<T>& fresh, Tally& tally) {
        if (object == nullptr) return 0;
        if (const std::uint32_t known = seen_.Find(object.get())) return known;
        fresh.objects.push_back(object);
        seen_.Add(object.get(), ++tally.objects);
        return tally.objects;
    }
    template <class T>
    std::uint32_t Ref(void* handle, Lookup<T> lookup, Fresh<T>& fresh, Tally& tally, std::uint8_t& space) {
        space = 0;
        if (handle == nullptr) return 0;
        const void* const key = static_cast<const char*>(handle) + tally.tag;
        if (const std::uint32_t known = seen_.Find(key)) {
            space = 1;
            return known;
        }
        if (!HandleHooksInstalled()) {
            std::shared_ptr<T> keep;
            return Ref(lookup(handle, keep), fresh, tally);
        }
        RetainHandle(handle);
        fresh.handles.push_back({handle, lookup});
        seen_.Add(key, ++tally.handles);
        space = 1;
        return tally.handles;
    }
    template <class T>
    std::uint32_t RefHere(void* handle, Lookup<T> lookup, Fresh<T>& fresh, Tally& tally, std::uint8_t& space) {
        space = 0;
        if (handle == nullptr) return 0;
        const void* const key = static_cast<const char*>(handle) + tally.tag;
        if (const std::uint32_t known = seen_.Find(key)) {
            space = 1;
            return known;
        }
        std::shared_ptr<T> keep;
        const std::shared_ptr<T>& found = lookup(handle, keep);
        if (&found == &keep || found == nullptr || !HandleHooksInstalled()) return Ref(found, fresh, tally);
        RetainHandle(handle);
        fresh.handles.push_back({handle, nullptr, &found});
        seen_.Add(key, ++tally.handles);
        space = 1;
        return tally.handles;
    }

    Record& Put(Op op) {
        if (chunk_->records.size() >= kChunkRecords) Flush();
        Record& record = chunk_->records.emplace_back();
        record.op = op;
        return record;
    }
    Record& Put(Op op, air::Stage stage) {
        Record& record = Put(op);
        record.a = static_cast<std::uint8_t>(stage);
        return record;
    }

    void Send();
    void Flush();
    void Finish();

    std::shared_ptr<Lane> lane_;
    std::unique_ptr<Chunk> chunk_;
    Seen seen_;
    Tally buffers_{0, 0, 1};
    Tally textures_{0, 0, 2};
    Tally samplers_{0, 0, 3};
    Tally pipelines_{0, 0, 4};
    Tally depth_stencils_{0, 0, 5};
    std::vector<std::weak_ptr<Layer::Drawable>> presents_;
};

void DrainEncodeThread();

struct EncodeThreadCost {
    std::uint64_t replay_ns = 0;
    std::uint64_t throttled_ns = 0;
    std::uint64_t peak_backlog = 0;
};
std::optional<EncodeThreadCost> TakeEncodeThreadCost();

}

#endif
