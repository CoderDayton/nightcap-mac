// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_RECORDER_H_
#define NIGHTCAP_SRC_METAL_RECORDER_H_

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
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
  std::uint8_t unused = 0;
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

struct Lane {
  std::unique_ptr<CommandBuffer> target;
  std::vector<std::shared_ptr<Buffer>> buffers{nullptr};
  std::vector<std::shared_ptr<Texture>> textures{nullptr};
  std::vector<std::shared_ptr<Sampler>> samplers{nullptr};
  std::vector<std::shared_ptr<RenderPipeline>> pipelines{nullptr};
  std::vector<std::shared_ptr<const DepthStencil>> depth_stencils{nullptr};

  void Release();
};

struct Chunk {
  std::shared_ptr<Lane> lane;
  std::vector<Record> records;
  std::vector<std::shared_ptr<Buffer>> buffers;
  std::vector<std::shared_ptr<Texture>> textures;
  std::vector<std::shared_ptr<Sampler>> samplers;
  std::vector<std::shared_ptr<RenderPipeline>> pipelines;
  std::vector<std::shared_ptr<const DepthStencil>> depth_stencils;
  std::vector<Viewport> viewports;
  std::vector<RecordedCall> calls;
  bool commit = false;
  bool shows = false;
  bool drop = false;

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

  void Call(const char* what, std::function<Result<void>(CommandBuffer&)> run);
  void Present(std::shared_ptr<Layer::Drawable> drawable);
  void Commit();
  void Drop();

 private:
  class Seen {
   public:
    Seen();
    std::uint32_t Find(const void* key) const {
      const std::size_t mask = slots_.size() - 1;
      for (std::size_t at = Spot(key) & mask;; at = (at + 1) & mask) {
        const Slot& slot = slots_[at];
        if (slot.key == key) return slot.index;
        if (slot.key == nullptr) return 0;
      }
    }
    void Add(const void* key, std::uint32_t index);

   private:
    struct Slot {
      const void* key = nullptr;
      std::uint32_t index = 0;
    };
    static std::size_t Spot(const void* key) {
      return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(key) >> 4) * 0x9E3779B97F4A7C15ULL >> 32);
    }
    void Place(const void* key, std::uint32_t index);

    std::vector<Slot> slots_;
    std::size_t used_ = 0;
  };

  static std::uint32_t Narrow(std::uint64_t value) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, UINT32_MAX));
  }
  static std::uint8_t Small(std::uint64_t value) {
    return static_cast<std::uint8_t>(std::min<std::uint64_t>(value, UINT8_MAX));
  }

  template <class T>
  std::uint32_t Ref(const std::shared_ptr<T>& object, std::vector<std::shared_ptr<T>>& fresh, std::uint32_t& count) {
    if (object == nullptr) return 0;
    if (const std::uint32_t known = seen_.Find(object.get())) return known;
    fresh.push_back(object);
    seen_.Add(object.get(), ++count);
    return count;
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

  std::shared_ptr<Lane> lane_;
  std::unique_ptr<Chunk> chunk_;
  Seen seen_;
  std::uint32_t buffers_ = 0;
  std::uint32_t textures_ = 0;
  std::uint32_t samplers_ = 0;
  std::uint32_t pipelines_ = 0;
  std::uint32_t depth_stencils_ = 0;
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
