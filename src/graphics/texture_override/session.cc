// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "bc_decode.h"
#include "catalog.h"
#include "dump_worker.h"
#include "folder_watch.h"
#include "nightcap/graphics/texture_override.h"
#include "resample.h"

namespace nightcap::graphics {
namespace {

std::uint64_t NowNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

std::uint32_t ReplacementLevels(const TextureShape& shape, const RgbaImage& image) {
    const std::uint32_t declared = std::max(shape.mip_levels, 1u);
    const std::uint32_t png_levels = texture::FullMipCount(image.width, image.height);
    if (declared >= texture::FullMipCount(shape.width, shape.height)) return png_levels;
    return std::min(declared, png_levels);
}

}

struct TextureOverrides::Engine {
    Engine(const std::filesystem::path& override_dir, const std::filesystem::path& dump_dir,
           const TextureOverrideOptions& options)
        : catalog(override_dir, options.decode_cache_bytes),
          dumps(dump_dir, options.pending_dump_bytes),
          wait_per_frame(options.first_use_wait_per_frame.count()),
          frame_budget_ns(wait_per_frame) {
        if (!catalog.empty() || dumps.enabled()) {
            matcher.emplace("nightcap-texture", options.pending_match_bytes, [this] { DrainOverflow(); });
        }
    }

    struct Deferred {
        const void* session;
        std::function<void()> job;
        std::size_t bytes;
    };

    void Match(const void* session, std::function<void()> job, std::size_t bytes) {
        if (matcher->Post(job, bytes, texture::BackgroundWorker::WhenFull::kDrop)) return;
        {
            const std::lock_guard guard(overflow_lock);
            const auto same = std::find_if(overflow.begin(), overflow.end(),
                                           [&](const Deferred& each) { return each.session == session; });
            if (same != overflow.end()) {
                same->job = std::move(job);
                same->bytes = bytes;
            } else {
                overflow.push_back({session, std::move(job), bytes});
            }
        }
        DrainOverflow();
    }

    void DrainOverflow() {
        const std::lock_guard guard(overflow_lock);
        while (!overflow.empty() && matcher->Post(overflow.front().job, overflow.front().bytes,
                                                  texture::BackgroundWorker::WhenFull::kDrop)) {
            overflow.pop_front();
        }
    }

    void StartWatch(std::chrono::milliseconds report_after) {
        watch = texture::FolderWatch::Start(
            catalog.dir(), {.changed = [this] { Reload(); },
                            .timed = [this] { matcher->Post([this] { ReportUnused(nullptr); }, 0, kWait); },
                            .timed_after = report_after});
    }

    void Reload() {
        texture::CatalogChange change = catalog.Rescan();
        if (change.empty()) return;
        std::fprintf(stderr, "  [texture] textures folder changed: %zu added, %zu changed, %zu removed\n",
                     change.added.size(), change.changed.size(), change.removed.size());
        matcher->Post([this, change = std::move(change)] { Rematch(change); }, 0, kWait);
    }

    void Track(const std::shared_ptr<TextureOverrideSession::State>& state) {
        const std::lock_guard guard(live_lock);
        live.push_back(state);
        if (live.size() < live_prune_at) return;
        std::erase_if(live, [](const auto& each) { return each.expired(); });
        live_prune_at = std::max<std::size_t>(64, live.size() * 2);
    }

    // These run on the matcher thread, the only one that shows or hides a replacement.
    std::vector<std::shared_ptr<TextureOverrideSession::State>> Live();
    void Rematch(const texture::CatalogChange& change);
    void ReportUnused(const std::vector<OverrideKey>* only);

    void StartPrefetch() {
        prefetch_done = false;
        prefetcher = std::jthread([this](std::stop_token stop) { Prefetch(stop); });
    }

    void Prefetch(const std::stop_token& stop) {
        pthread_setname_np(pthread_self(), "tex-prefetch");
        setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
        const std::uint64_t start = NowNs();
        std::size_t done = 0;
        for (const OverrideKey& key : catalog.prefetch_order()) {
            if (stop.stop_requested() || !catalog.has_room()) break;
            if (catalog.Prefetch(key)) ++done;
        }
        std::fprintf(stderr, "  [texture] prefetched %zu of %zu overrides (%.1f MiB) in %.0f ms\n", done,
                     catalog.size(), static_cast<double>(catalog.cached_bytes()) / (1 << 20),
                     static_cast<double>(NowNs() - start) / 1e6);
        {
            const std::lock_guard guard(prefetch_lock);
            prefetch_done = true;
        }
        prefetch_cv.notify_all();
    }

    void Note(std::uint64_t waited_ns, bool ready) {
        const std::lock_guard guard(stats_lock);
        ++stats.waits;
        stats.timeouts += ready ? 0 : 1;
        stats.waited_ns += waited_ns;
        stats.max_wait_ns = std::max(stats.max_wait_ns, waited_ns);
    }

    texture::Catalog catalog;
    texture::DumpWorker dumps;
    std::mutex overflow_lock;
    std::deque<Deferred> overflow;
    std::mutex live_lock;
    std::vector<std::weak_ptr<TextureOverrideSession::State>> live;
    std::size_t live_prune_at = 64;
    std::optional<texture::BackgroundWorker> matcher;
    const std::int64_t wait_per_frame;
    std::atomic<std::int64_t> frame_budget_ns;
    std::mutex stats_lock;
    FirstUseStats stats;
    std::mutex prefetch_lock;
    std::condition_variable prefetch_cv;
    bool prefetch_done = true;
    std::jthread prefetcher;
    std::unique_ptr<texture::FolderWatch> watch;

    static constexpr auto kWait = texture::BackgroundWorker::WhenFull::kWait;
};

struct TextureOverrideSession::State : std::enable_shared_from_this<TextureOverrideSession::State> {
    std::shared_ptr<TextureOverrides::Engine> engine;
    TextureShape shape;
    std::shared_ptr<OverrideTarget> target;
    bool matchable = false;
    std::atomic<bool> detached{false};
    std::atomic<std::uint64_t> latest{0};
    std::atomic<std::uint64_t> finished{0};
    std::atomic<bool> warned{false};
    std::mutex lock;
    std::condition_variable ready;
    std::optional<OverrideKey> shown;
    std::optional<OverrideKey> last;

    bool Current(std::uint64_t generation) const {
        return !detached.load(std::memory_order_acquire) && latest.load(std::memory_order_acquire) == generation;
    }
    bool Pending() const {
        return matchable && finished.load(std::memory_order_acquire) < latest.load(std::memory_order_acquire);
    }

    void Hide() {
        if (!shown) return;
        target->Hide();
        shown.reset();
    }

    void Process(const LevelSnapshot& level, std::uint64_t generation, std::uint64_t uploaded_ns) {
        Match(level, generation, uploaded_ns);
        Finish(generation);
    }

    // Only forward: a late older job must not mark a newer upload pending again.
    void Finish(std::uint64_t generation) {
        {
            const std::lock_guard guard(lock);
            if (finished.load(std::memory_order_relaxed) < generation) {
                finished.store(generation, std::memory_order_release);
            }
        }
        ready.notify_all();
    }

    void Match(const LevelSnapshot& level, std::uint64_t generation, std::uint64_t uploaded_ns) {
        if (detached.load(std::memory_order_acquire)) return;
        const std::uint64_t hash =
            texture::HashRows(level.bytes, level.pitch, texture::RowBytes(shape.layout, shape.width),
                              texture::Rows(shape.layout, shape.height));
        const OverrideKey key{hash, shape.width, shape.height};
        engine->dumps.Submit(key, shape.layout, level);
        if (target == nullptr || !Current(generation)) return;
        last = key;
        Apply(key, generation, uploaded_ns);
    }

    // After the folder changed: show what now matches the texture's last upload.
    void Rematch(const std::set<OverrideKey>& changed) {
        if (target == nullptr || !last || detached.load(std::memory_order_acquire)) return;
        Apply(*last, std::nullopt, 0, changed.contains(*last));
    }

    // `reload`: the file behind `key` changed, so a shown copy is stale and a failed reload hides it.
    void Apply(const OverrideKey& key, std::optional<std::uint64_t> generation, std::uint64_t uploaded_ns,
               bool reload = false) {
        const std::optional<std::filesystem::path> path = engine->catalog.Find(key);
        if (!path) return Hide();
        if (shown == key && !reload) return;
        const texture::Catalog::Chain chain = engine->catalog.Load(key);
        if (chain == nullptr || chain->empty()) return Hide();
        const std::size_t levels = std::min<std::size_t>(ReplacementLevels(shape, chain->front()), chain->size());
        const Replacement replacement{key, *path, chain, std::span<const RgbaImage>(*chain).first(levels)};
        if (generation ? !Current(*generation) : detached.load(std::memory_order_acquire)) return;
        if (const Result<void> shown_now = target->Show(replacement); !shown_now) {
            std::fprintf(stderr, "  [texture] override skipped: %s: %s\n", path->c_str(),
                         shown_now.error().message.c_str());
            return Hide();
        }
        shown = key;
        if (!generation) {
            std::fprintf(stderr, "  [texture] override applied: %s on a %ux%u texture already loaded\n", path->c_str(),
                         shape.width, shape.height);
            return;
        }
        std::fprintf(stderr, "  [texture] override applied: %s on a %ux%u texture, %.1f ms after its upload\n",
                     path->c_str(), shape.width, shape.height, static_cast<double>(NowNs() - uploaded_ns) / 1e6);
    }
};

std::vector<std::shared_ptr<TextureOverrideSession::State>> TextureOverrides::Engine::Live() {
    std::vector<std::shared_ptr<TextureOverrideSession::State>> states;
    const std::lock_guard guard(live_lock);
    std::erase_if(live, [&](const auto& each) {
        std::shared_ptr<TextureOverrideSession::State> state = each.lock();
        if (state == nullptr || state->detached.load(std::memory_order_acquire)) return true;
        states.push_back(std::move(state));
        return false;
    });
    return states;
}

void TextureOverrides::Engine::Rematch(const texture::CatalogChange& change) {
    const std::set<OverrideKey> changed(change.changed.begin(), change.changed.end());
    for (const auto& state : Live()) state->Rematch(changed);
    std::vector<OverrideKey> touched = change.added;
    touched.insert(touched.end(), change.changed.begin(), change.changed.end());
    if (!touched.empty()) ReportUnused(&touched);
}

// Says, per file, why nothing shows it; `only` limits it to the files that just changed.
void TextureOverrides::Engine::ReportUnused(const std::vector<OverrideKey>* only) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> loaded;
    std::set<OverrideKey> uploaded;
    std::map<OverrideKey, std::size_t> showing;
    for (const auto& state : Live()) {
        if (state->last) {
            ++loaded[{state->last->width, state->last->height}];
            uploaded.insert(*state->last);
        }
        if (state->shown) ++showing[*state->shown];
    }
    const std::vector<OverrideKey> keys = only != nullptr ? *only : catalog.keys();
    std::size_t unused = 0;
    for (const OverrideKey& key : keys) {
        const std::optional<std::filesystem::path> path = catalog.Find(key);
        if (!path) continue;
        if (const auto in_use = showing.find(key); in_use != showing.end()) {
            if (only != nullptr) {
                std::fprintf(stderr, "  [texture] %s shows on %zu textures\n", path->c_str(), in_use->second);
            }
            continue;
        }
        ++unused;
        const std::size_t same_size = loaded[{key.width, key.height}];
        if (catalog.Unreadable(key)) {
            std::fprintf(stderr, "  [texture] unused: %s cannot be read as a PNG\n", path->c_str());
        } else if (uploaded.contains(key)) {
            std::fprintf(stderr, "  [texture] unused: %s matches a loaded texture that could not take it\n",
                         path->c_str());
        } else if (same_size == 0) {
            std::fprintf(stderr,
                         "  [texture] unused: %s: no %ux%u texture is loaded. The name must keep the size of the "
                         "original texture, even when the image is larger\n",
                         path->c_str(), key.width, key.height);
        } else {
            std::fprintf(stderr,
                         "  [texture] unused: %s: %zu %ux%u textures are loaded, none with hash %s. It may load "
                         "later or in another place\n",
                         path->c_str(), same_size, key.width, key.height, texture::HashName(key.hash).c_str());
        }
    }
    if (only == nullptr && unused == 0) std::fprintf(stderr, "  [texture] all %zu overrides show\n", keys.size());
}

TextureOverrides::TextureOverrides(const std::filesystem::path& override_dir, const std::filesystem::path& dump_dir,
                                   TextureOverrideOptions options)
    : engine_(std::make_shared<Engine>(override_dir, dump_dir, options)) {
    if (!engine_->catalog.empty()) {
        std::fprintf(stderr, "  [texture] %zu overrides; decoded images cached up to %zu MiB\n",
                     engine_->catalog.size(), options.decode_cache_bytes >> 20);
        if (options.prefetch) engine_->StartPrefetch();
        if (options.watch) engine_->StartWatch(options.unused_report_after);
    }
}

TextureOverrides::~TextureOverrides() {
    engine_->watch.reset();
    const std::lock_guard guard(engine_->overflow_lock);
    engine_->overflow.clear();
}

bool TextureOverrides::overriding() const { return !engine_->catalog.empty(); }
bool TextureOverrides::dumping() const { return engine_->dumps.enabled(); }

std::unique_ptr<TextureOverrideSession> TextureOverrides::Attach(const TextureShape& shape,
                                                                 std::shared_ptr<OverrideTarget> target) const {
    if (shape.width == 0 || shape.height == 0) return nullptr;
    const bool named = engine_->catalog.HasSize(shape.width, shape.height);
    if (!dumping() && !named) return nullptr;
    auto state = std::make_shared<TextureOverrideSession::State>();
    state->engine = engine_;
    state->shape = shape;
    state->matchable = named && target != nullptr;
    state->target = std::move(target);
    if (engine_->watch != nullptr && state->target != nullptr) engine_->Track(state);
    return std::unique_ptr<TextureOverrideSession>(new TextureOverrideSession(std::move(state)));
}

void TextureOverrides::WaitIdle() const {
    if (engine_->matcher) engine_->matcher->WaitIdle();
    engine_->dumps.WaitIdle();
}

void TextureOverrides::WaitPrefetched() const {
    std::unique_lock guard(engine_->prefetch_lock);
    engine_->prefetch_cv.wait(guard, [&] { return engine_->prefetch_done; });
}

void TextureOverrides::NewFrame() const {
    engine_->frame_budget_ns.store(engine_->wait_per_frame, std::memory_order_release);
}

FirstUseStats TextureOverrides::first_use_stats() const {
    const std::lock_guard guard(engine_->stats_lock);
    return engine_->stats;
}

std::size_t TextureOverrides::decoded_cache_bytes() const { return engine_->catalog.cached_bytes(); }
std::uint64_t TextureOverrides::dropped_dumps() const { return engine_->dumps.dropped(); }

TextureOverrideSession::TextureOverrideSession(std::shared_ptr<State> state) : state_(std::move(state)) {}

TextureOverrideSession::~TextureOverrideSession() { state_->detached.store(true, std::memory_order_release); }

const TextureShape& TextureOverrideSession::shape() const { return state_->shape; }

bool TextureOverrideSession::IsWholeLevelZero(std::uint64_t level, std::uint64_t x, std::uint64_t y,
                                              std::uint64_t width, std::uint64_t height) const {
    return level == 0 && x == 0 && y == 0 && width == state_->shape.width && height == state_->shape.height;
}

std::size_t TextureOverrideSession::tight_row_bytes() const {
    return texture::RowBytes(state_->shape.layout, state_->shape.width);
}

std::uint32_t TextureOverrideSession::rows() const { return texture::Rows(state_->shape.layout, state_->shape.height); }

void TextureOverrideSession::LevelZeroUploaded(LevelSnapshot snapshot) {
    if (snapshot.bytes == nullptr || snapshot.pitch < tight_row_bytes()) return;
    const std::uint64_t generation = state_->latest.fetch_add(1, std::memory_order_acq_rel) + 1;
    const std::size_t bytes = snapshot.pitch * rows();
    const std::uint64_t uploaded_ns = NowNs();
    state_->engine->Match(
        state_.get(),
        [state = state_, snapshot = std::move(snapshot), generation, uploaded_ns] {
            state->Process(snapshot, generation, uploaded_ns);
        },
        bytes);
}

bool TextureOverrideSession::MatchPending() const { return state_->Pending(); }

bool TextureOverrideSession::ResolveBeforeUse() {
    State& state = *state_;
    if (!state.Pending()) return true;
    TextureOverrides::Engine& engine = *state.engine;
    const std::int64_t budget = engine.frame_budget_ns.load(std::memory_order_acquire);
    const auto start = std::chrono::steady_clock::now();
    bool ready = false;
    if (budget > 0) {
        std::unique_lock guard(state.lock);
        ready = state.ready.wait_for(guard, std::chrono::nanoseconds(budget), [&] { return !state.Pending(); });
    }
    const auto waited = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    engine.frame_budget_ns.fetch_sub(static_cast<std::int64_t>(waited), std::memory_order_acq_rel);
    engine.Note(waited, ready);
    if (!ready && !state.warned.exchange(true)) {
        std::fprintf(stderr,
                     "  [texture] a %ux%u texture was drawn %.1f ms into its override match; the frame's %.0f ms wait "
                     "budget ran out, so the override shows when the match finishes\n",
                     state.shape.width, state.shape.height, static_cast<double>(waited) / 1e6,
                     static_cast<double>(engine.wait_per_frame) / 1e6);
    }
    return ready;
}

}
