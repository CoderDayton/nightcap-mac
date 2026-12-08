// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "recorder.h"

#include <pthread.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>

#include "nightcap/graphics/pacing.h"
#include "nightcap/graphics/vulkan_swapchain.h"

namespace nightcap::metal {
namespace {

void Said(const char* what, const Result<void>& result) {
    if (result) return;
    static std::mutex lock;
    static std::set<std::string> said;
    const std::lock_guard guard(lock);
    if (said.insert(result.error().message).second) {
        std::fprintf(stderr, "  [metal] %s: %s\n", what, result.error().message.c_str());
    }
}

std::atomic<void (*)(void*)> g_retain{nullptr};
std::atomic<void (*)(void*)> g_release{nullptr};

void Replay(Chunk& chunk) {
    Lane& lane = *chunk.lane;
    CommandBuffer* const to = lane.target.get();
    const bool replays = to != nullptr && !chunk.drop;
    chunk.buffers.MoveInto(lane.buffers, lane.retained, replays);
    chunk.textures.MoveInto(lane.textures, lane.retained, replays);
    chunk.samplers.MoveInto(lane.samplers, lane.retained, replays);
    chunk.pipelines.MoveInto(lane.pipelines, lane.retained, replays);
    chunk.depth_stencils.MoveInto(lane.depth_stencils, lane.retained, replays);
    if (to == nullptr) return;
    if (chunk.drop) {
        lane.Release();
        return;
    }
    for (const Record& record : chunk.records) {
        const auto stage = static_cast<air::Stage>(record.a);
        switch (record.op) {
        case Op::kSetBuffer: to->SetBuffer(stage, record.u0, lane.buffers(record, record.u1), record.wide); break;
        case Op::kSetBufferOffset: to->SetBufferOffset(stage, record.u0, record.wide); break;
        case Op::kSetTexture: to->SetTexture(stage, record.u0, lane.textures(record, record.u1)); break;
        case Op::kSetSampler: to->SetSampler(stage, record.u0, lane.samplers(record, record.u1)); break;
        case Op::kSetPipeline: to->SetRenderPipeline(lane.pipelines(record, record.u1)); break;
        case Op::kSetDepthStencil: to->SetDepthStencil(lane.depth_stencils(record, record.u1)); break;
        case Op::kSetViewport: to->SetViewport(chunk.viewports[record.u0]); break;
        case Op::kSetScissor: to->SetScissor(record.u1, record.u2, record.u3, record.u4); break;
        case Op::kSetCull: to->SetCullMode(record.u0); break;
        case Op::kSetWinding: to->SetFrontFacing(record.u0); break;
        case Op::kSetDepthBias:
            to->SetDepthBias(std::bit_cast<float>(record.u1), std::bit_cast<float>(record.u2),
                             std::bit_cast<float>(record.u3));
            break;
        case Op::kSetDepthClamp: to->SetDepthClamp(record.u0 != 0); break;
        case Op::kSetWireframe: to->SetWireframe(record.u0 != 0); break;
        case Op::kSetStencilReference: to->SetStencilReference(record.u0); break;
        case Op::kDraw:
            Said("drawPrimitives",
                 to->Draw(static_cast<Primitive>(record.a), record.u0, record.u1, record.u2, record.u3));
            break;
        case Op::kDrawIndexed:
            Said("drawIndexedPrimitives", to->DrawIndexed(static_cast<Primitive>(record.a), record.u0, record.b != 0,
                                                          lane.buffers(record, record.u1), record.wide, record.u2,
                                                          std::bit_cast<std::int32_t>(record.u3), record.u4));
            break;
        case Op::kEndPass: to->EndRenderPass(); break;
        case Op::kResetKernel: to->ResetKernelBindings(); break;
        case Op::kCall: {
            RecordedCall& call = chunk.calls[record.u0];
            Said(call.what, call.run(*to));
            call.run = nullptr;
            break;
        }
        }
    }
    if (chunk.commit) {
        Said("commit", to->Commit());
        lane.Release();
    }
}

class EncodeThread final {
public:
    static EncodeThread& Get() {
        static auto* const thread = new EncodeThread();
        return *thread;
    }
    static EncodeThread* Started() { return started_.load(std::memory_order_acquire); }

    std::unique_ptr<Chunk> Fresh() {
        {
            const std::lock_guard guard(lock_);
            if (!spare_.empty()) {
                std::unique_ptr<Chunk> chunk = std::move(spare_.back());
                spare_.pop_back();
                return chunk;
            }
        }
        auto chunk = std::make_unique<Chunk>();
        chunk->records.reserve(Recorder::kChunkRecords);
        return chunk;
    }

    void Push(std::unique_ptr<Chunk> chunk) {
        {
            std::unique_lock guard(lock_);
            if (!stopped_ && queue_.size() >= kMostQueued && MayWait()) {
                const std::uint64_t start = graphics::SteadyNowNs();
                settled_.wait(guard, [&] { return queue_.size() < kMostQueued || stopped_; });
                throttled_ns_ += graphics::SteadyNowNs() - start;
            }
            if (!stopped_) {
                queue_.push_back(std::move(chunk));
                peak_backlog_ = std::max<std::uint64_t>(peak_backlog_, queue_.size());
                ++pushed_;
                guard.unlock();
                wake_.notify_one();
                return;
            }
        }
        const std::lock_guard serial(inline_lock_);
        const bool shows = chunk->shows;
        Replay(*chunk);
        chunk.reset();
        {
            const std::lock_guard guard(lock_);
            ++pushed_;
            ++done_;
            if (shows) ++shows_done_;
        }
        settled_.notify_all();
    }

    void Drain() {
        if (std::this_thread::get_id() == thread_.get_id()) return;
        std::unique_lock guard(lock_);
        const std::uint64_t upto = pushed_;
        settled_.wait(guard, [&] { return done_ >= upto; });
    }

    struct Showing {
        std::vector<std::weak_ptr<Layer::Drawable>> earlier;
        std::uint64_t before = 0;
    };
    Showing Show(std::vector<std::weak_ptr<Layer::Drawable>> drawables) {
        const std::lock_guard guard(lock_);
        Showing showing{std::exchange(shown_, std::move(drawables)), shows_pushed_};
        ++shows_pushed_;
        return showing;
    }
    void AwaitShows(std::uint64_t upto) {
        std::unique_lock guard(lock_);
        settled_.wait(guard, [&] { return shows_done_ >= upto; });
    }

    EncodeThreadCost TakeCost() {
        const std::lock_guard guard(lock_);
        return {std::exchange(replay_ns_, 0), std::exchange(throttled_ns_, 0), std::exchange(peak_backlog_, 0)};
    }

private:
    EncodeThread() {
        thread_ = std::thread([this] { Run(); });
        started_.store(this, std::memory_order_release);
        std::atexit([] { Get().Stop(); });
    }

    bool MayWait() const { return std::this_thread::get_id() != thread_.get_id() && !Layer::OnPresentThread(); }

    void Stop() {
        {
            const std::lock_guard guard(lock_);
            stopping_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }

    void Run() {
        pthread_setname_np(pthread_self(), "nightcap-encode");
        std::unique_lock guard(lock_);
        for (;;) {
            wake_.wait(guard, [&] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                stopped_ = true;
                return;
            }
            std::unique_ptr<Chunk> chunk = std::move(queue_.front());
            queue_.pop_front();
            guard.unlock();
            const bool shows = chunk->shows;
            const std::uint64_t start = graphics::SteadyNowNs();
            Replay(*chunk);
            chunk->Clear();
            const std::uint64_t spent = graphics::SteadyNowNs() - start;
            guard.lock();
            replay_ns_ += spent;
            ++done_;
            if (shows) ++shows_done_;
            if (spare_.size() < kSpareChunks) spare_.push_back(std::move(chunk));
            settled_.notify_all();
        }
    }

    static constexpr std::size_t kSpareChunks = 64;
    static constexpr std::size_t kMostQueued = 256;
    static inline std::atomic<EncodeThread*> started_{nullptr};

    std::mutex lock_;
    std::condition_variable wake_;
    std::condition_variable settled_;
    std::deque<std::unique_ptr<Chunk>> queue_;
    std::vector<std::unique_ptr<Chunk>> spare_;
    std::vector<std::weak_ptr<Layer::Drawable>> shown_;
    std::uint64_t pushed_ = 0;
    std::uint64_t done_ = 0;
    std::uint64_t shows_pushed_ = 0;
    std::uint64_t shows_done_ = 0;
    std::uint64_t replay_ns_ = 0;
    std::uint64_t throttled_ns_ = 0;
    std::uint64_t peak_backlog_ = 0;
    bool stopping_ = false;
    bool stopped_ = false;
    std::mutex inline_lock_;
    std::thread thread_;
};

}

void SetHandleHooks(HandleHooks hooks) {
    g_retain.store(hooks.retain, std::memory_order_release);
    g_release.store(hooks.release, std::memory_order_release);
}

bool HandleHooksInstalled() {
    if (g_retain.load(std::memory_order_acquire) != nullptr && g_release.load(std::memory_order_acquire) != nullptr) {
        return true;
    }
    static std::once_flag warned;
    std::call_once(warned, [] {
        std::fprintf(stderr,
                     "[metal] no handle hooks installed: objects bound by handle are looked up while recording\n");
    });
    return false;
}

void RetainHandle(void* handle) {
    if (void (*const retain)(void*) = g_retain.load(std::memory_order_acquire)) retain(handle);
}

void ReleaseHandle(void* handle) {
    if (void (*const release)(void*) = g_release.load(std::memory_order_acquire)) release(handle);
}

void Lane::Release() {
    target.reset();
    buffers.Clear();
    textures.Clear();
    samplers.Clear();
    pipelines.Clear();
    depth_stencils.Clear();
    for (void* const handle : retained) ReleaseHandle(handle);
    retained.clear();
}

void Chunk::Clear() {
    lane.reset();
    records.clear();
    buffers.Clear();
    textures.Clear();
    samplers.Clear();
    pipelines.Clear();
    depth_stencils.Clear();
    viewports.clear();
    calls.clear();
    commit = false;
    shows = false;
    drop = false;
}

namespace {
thread_local bool t_spares_gone = false;
}

std::vector<std::unique_ptr<Recorder::Seen::Table>>* Recorder::Seen::Spares() {
    struct Kept {
        std::vector<std::unique_ptr<Table>> tables;
        ~Kept() { t_spares_gone = true; }
    };
    if (t_spares_gone) return nullptr;
    thread_local Kept kept;
    return &kept.tables;
}

void Recorder::Seen::Place(Table& table, const void* key, std::uint32_t index) {
    const std::size_t mask = table.slots.size() - 1;
    std::size_t at = Spot(key) & mask;
    while (table.slots[at].era == table.era) at = (at + 1) & mask;
    table.slots[at] = {key, index, table.era};
}

void Recorder::Seen::Add(const void* key, std::uint32_t index) {
    if (table_ == nullptr) {
        if (std::vector<std::unique_ptr<Table>>* const spares = Spares(); spares != nullptr && !spares->empty()) {
            table_ = std::move(spares->back());
            spares->pop_back();
        } else {
            table_ = std::make_unique<Table>();
            table_->slots.resize(1024);
        }
    }
    Table& table = *table_;
    if ((table.used + 1) * 2 > table.slots.size()) {
        std::vector<Slot> old(table.slots.size() * 2);
        old.swap(table.slots);
        for (const Slot& slot : old) {
            if (slot.era == table.era) Place(table, slot.key, slot.index);
        }
    }
    Place(table, key, index);
    ++table.used;
}

void Recorder::Seen::Free() {
    if (table_ == nullptr) return;
    table_->used = 0;
    if (++table_->era == 0) {
        std::ranges::fill(table_->slots, Slot{});
        table_->era = 1;
    }
    // A table grown by one huge buffer is not kept for the thread's lifetime.
    if (std::vector<std::unique_ptr<Table>>* const spares = Spares();
        spares != nullptr && spares->size() < kSpareTables && table_->slots.size() <= kLargestSpare) {
        spares->push_back(std::move(table_));
    }
    table_.reset();
}

Recorder::Recorder(std::unique_ptr<CommandBuffer> target)
    : lane_(std::make_shared<Lane>()), chunk_(EncodeThread::Get().Fresh()) {
    lane_->target = std::move(target);
}

Recorder::~Recorder() = default;

void Recorder::Send() {
    chunk_->lane = lane_;
    EncodeThread::Get().Push(std::move(chunk_));
}

void Recorder::Flush() {
    Send();
    chunk_ = EncodeThread::Get().Fresh();
}

void Recorder::Finish() {
    seen_.Free();
    lane_.reset();
    presents_ = {};
}

void Recorder::Call(const char* what, std::function<Result<void>(CommandBuffer&)> run) {
    Record& record = Put(Op::kCall);
    record.u0 = static_cast<std::uint32_t>(chunk_->calls.size());
    chunk_->calls.push_back({what, std::move(run)});
}

void Recorder::Present(std::shared_ptr<Layer::Drawable> drawable) {
    presents_.push_back(drawable);
    Call("presentDrawable", [drawable = std::move(drawable)](CommandBuffer& to) {
        to.PresentDrawable(drawable);
        return Result<void>{};
    });
}

void Recorder::Commit() {
    chunk_->commit = true;
    if (presents_.empty()) {
        Send();
        Finish();
        return;
    }
    chunk_->shows = true;
    const bool shows_a_frame = std::ranges::any_of(presents_, [](const std::weak_ptr<Layer::Drawable>& held) {
        const std::shared_ptr<Layer::Drawable> drawable = held.lock();
        return drawable != nullptr && drawable->texture->IsLive();
    });
    EncodeThread& thread = EncodeThread::Get();
    const EncodeThread::Showing showing = thread.Show(std::move(presents_));
    Send();
    {
        const graphics::pacing::Timed timed(graphics::pacing::Wait::kPresentQueue);
        thread.AwaitShows(showing.before);
        for (const std::weak_ptr<Layer::Drawable>& earlier : showing.earlier) {
            if (const std::shared_ptr<Layer::Drawable> drawable = earlier.lock()) Layer::AwaitTaken(*drawable);
        }
    }
    if (shows_a_frame) graphics::pacing::EndFrame();
    Finish();
}

void Recorder::Drop() {
    if (chunk_ == nullptr) return;
    chunk_->drop = true;
    Send();
    Finish();
}

void DrainEncodeThread() {
    if (EncodeThread* const thread = EncodeThread::Started()) thread->Drain();
}

std::optional<EncodeThreadCost> TakeEncodeThreadCost() {
    EncodeThread* const thread = EncodeThread::Started();
    if (thread == nullptr) return std::nullopt;
    return thread->TakeCost();
}

}
