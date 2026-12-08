// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/server_info_overlay.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "hud_raster.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/session/hud_layout.h"
#include "nightcap/session/overlay_config.h"
#include "nightcap/session/ping.h"
#include "nightcap/session/session_stats.h"

namespace nightcap::session {
namespace {

constexpr auto kIdleTick = std::chrono::milliseconds(250);
constexpr auto kFadeTick = std::chrono::milliseconds(16);
constexpr std::int64_t kFadeTickUs = 16'000;
constexpr int kDebounceMs = 50;

std::int64_t NowUs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return std::int64_t{now.tv_sec} * 1'000'000 + now.tv_nsec / 1000;
}

struct Sink {
    std::atomic<std::uint64_t> target{0};
    PacketRing ring{NowUs()};
    std::mutex quic_lock;
    QuicRttTracker quic;
};

std::atomic<Sink*> g_sink{nullptr};
std::atomic<int> g_in_flight{0};
thread_local std::uint64_t t_last_peer = 0;

class SinkUse {
public:
    SinkUse() {
        g_in_flight.fetch_add(1, std::memory_order_seq_cst);
        sink_ = g_sink.load(std::memory_order_seq_cst);
    }
    ~SinkUse() { g_in_flight.fetch_sub(1, std::memory_order_release); }
    SinkUse(const SinkUse&) = delete;
    SinkUse& operator=(const SinkUse&) = delete;
    Sink* get() const { return sink_; }

private:
    Sink* sink_ = nullptr;
};

bool Bind(Sink* sink) {
    Sink* expected = nullptr;
    return g_sink.compare_exchange_strong(expected, sink, std::memory_order_seq_cst);
}

void Unbind(Sink* sink) {
    Sink* expected = sink;
    g_sink.compare_exchange_strong(expected, nullptr, std::memory_order_seq_cst);
    while (g_in_flight.load(std::memory_order_acquire) != 0) std::this_thread::yield();
}

struct Signal {
    std::mutex lock;
    std::condition_variable changed;
    bool woken = false;

    void Wake() {
        {
            const std::lock_guard guard(lock);
            woken = true;
        }
        changed.notify_all();
    }
};

class Source final : public graphics::OverlaySource {
public:
    explicit Source(std::shared_ptr<Signal> signal) : signal_(std::move(signal)) {}

    void NoteView(std::uint32_t width, std::uint32_t height, float scale) override {
        presented_.fetch_add(1, std::memory_order_relaxed);
        const std::uint64_t packed = (std::uint64_t{width} << 32) | height;
        const std::uint32_t scale_bits = std::bit_cast<std::uint32_t>(hud::QuantizeScale(scale));
        const bool moved = view_.exchange(packed, std::memory_order_relaxed) != packed;
        const bool rescaled = scale_.exchange(scale_bits, std::memory_order_relaxed) != scale_bits;
        if (moved || rescaled) signal_->Wake();
    }

    std::shared_ptr<const graphics::OverlayFrame> Frame() const override { return frame_.load(); }

    void Publish(std::shared_ptr<const graphics::OverlayFrame> frame) { frame_.store(std::move(frame)); }
    std::uint64_t presented() const { return presented_.load(std::memory_order_relaxed); }
    std::uint32_t width() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed) >> 32); }
    std::uint32_t height() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed)); }
    float scale() const { return std::bit_cast<float>(scale_.load(std::memory_order_relaxed)); }

private:
    std::shared_ptr<Signal> signal_;
    std::atomic<std::uint64_t> presented_{0};
    std::atomic<std::uint64_t> view_{0};
    std::atomic<std::uint32_t> scale_{std::bit_cast<std::uint32_t>(1.0F)};
    std::atomic<std::shared_ptr<const graphics::OverlayFrame>> frame_;
};

struct Shown {
    std::string place;
    float scale = 0;
    float room = 0;
    hud::HudReading reading;
};

}

struct ServerInfoOverlay::State {
    explicit State(OverlayOptions given) : options(std::move(given)), settings(options.settings) {}

    void Wake() { signal->Wake(); }

    void Run();
    void Watch();
    void Apply(const config::OverlaySettings& next, bool log);
    void OnPlace(const GeoResult& result);
    bool Render(hud::Raster& raster, const StatsView& view, Shown& shown, float scale, float room, bool want_popup,
                bool want_hud);

    OverlayOptions options;
    std::mutex control;
    std::shared_ptr<Signal> signal = std::make_shared<Signal>();
    std::mutex& lock = signal->lock;
    config::OverlaySettings settings;
    SessionStats stats{&NowUs};
    bool stopping = false;
    std::thread worker;
    std::shared_ptr<Source> source;
    std::unique_ptr<Sink> sink;
    bool started = false;
    std::atomic<bool> hooked{false};
    std::atomic<bool> running{false};
    std::unique_ptr<GeoLookup> geo;
    std::thread watcher;
    UniqueFd watcher_stop;
    std::unique_ptr<OverlayConfigReloader> reloader;
    std::unique_ptr<FileWatch> watch;
    std::uint64_t bitmap_ids = 0;
    std::shared_ptr<const graphics::OverlayBitmap> popup_bitmap;
    std::shared_ptr<const graphics::OverlayBitmap> hud_bitmap;
    hud::Size popup_size;
    hud::Size hud_size;
};

namespace {

std::shared_ptr<const graphics::OverlayBitmap> ToBitmap(hud::Image image, std::uint64_t id) {
    auto bitmap = std::make_shared<graphics::OverlayBitmap>();
    bitmap->id = id;
    bitmap->width = image.width;
    bitmap->height = image.height;
    bitmap->rgba = std::move(image.rgba);
    return bitmap;
}

bool SameFrame(const graphics::OverlayFrame* a, const graphics::OverlayFrame* b) {
    if (a == nullptr || b == nullptr) return a == b;
    if (a->count != b->count) return false;
    for (std::size_t i = 0; i < a->count; ++i) {
        const graphics::OverlayLayer& x = a->layers[i];
        const graphics::OverlayLayer& y = b->layers[i];
        if (x.bitmap != y.bitmap || x.x != y.x || x.y != y.y || x.opacity != y.opacity) return false;
    }
    return true;
}

}

bool ServerInfoOverlay::State::Render(hud::Raster& raster, const StatsView& view, Shown& shown, float scale, float room,
                                      bool want_popup, bool want_hud) {
    if (scale != shown.scale) {
        popup_bitmap.reset();
        hud_bitmap.reset();
        shown.place.clear();
        shown.scale = scale;
    }
    if (want_popup && !view.place.empty() &&
        (view.place != shown.place || room != shown.room || popup_bitmap == nullptr)) {
        std::optional<hud::Image> image = raster.Popup(view.place, scale, room);
        if (!image) return false;
        popup_size = {image->width, image->height};
        popup_bitmap = ToBitmap(std::move(*image), ++bitmap_ids);
        shown.place = view.place;
        shown.room = room;
    }
    if (want_hud && hud_bitmap == nullptr) {
        std::optional<hud::Image> image = raster.Hud(shown.reading, scale);
        if (!image) return false;
        hud_size = {image->width, image->height};
        hud_bitmap = ToBitmap(std::move(*image), ++bitmap_ids);
    }
    shown.scale = scale;
    return true;
}

void ServerInfoOverlay::State::Run() {
    hud::Raster raster(options.font_folder);
    AckPingEstimator ack;
    std::vector<PacketEvent> events;
    std::uint64_t ack_generation = 0;
    double popup_opacity = 0.0;
    double hud_opacity = 0.0;
    bool fading = false;
    std::int64_t last_tick = NowUs();
    Shown shown;
    hud::HudReading drawn;
    PingRating rating = PingRating::kGood;
    hud::RenderRetry retry;
    std::shared_ptr<const graphics::OverlayFrame> published;
    std::unique_lock guard(lock);
    while (!stopping) {
        const std::int64_t now = NowUs();
        const config::OverlaySettings current = settings;
        if (sink != nullptr && current.ping) {
            if (stats.generation() != ack_generation) {
                ack.Reset();
                ack_generation = stats.generation();
            }
            events.clear();
            sink->ring.Drain(&events);
            bool heard = false;
            for (const PacketEvent& event : events) {
                if (event.outgoing) {
                    ack.OnSend(event.time_us);
                } else {
                    ack.OnReceive(event.time_us, event.bytes);
                    heard = true;
                }
            }
            if (heard) stats.OnPacket();
            std::optional<int> quic;
            {
                const std::lock_guard quic_guard(sink->quic_lock);
                quic = sink->quic.EstimateMs(now);
            }
            stats.OnPing(quic ? quic : ack.EstimateMs(now));
        }
        stats.OnFrames(source->presented(), current.update_interval_ms);
        const StatsView view = stats.View(current);
        if (view.log_line) std::fprintf(stderr, "%s\n", view.log_line->c_str());
        const std::uint32_t width = source->width();
        const std::uint32_t height = source->height();
        const float scale = source->scale();
        const bool can_show = width > 0 && height > 0 && retry.Allowed(now, scale);
        const bool want_popup = can_show && view.popup;
        const bool want_hud = can_show && view.hud;
        if (view.ping >= 0) rating = RatePing(view.ping, rating);
        if (current.fps || current.ping) drawn = {current.fps, view.fps, current.ping, view.ping, rating};
        const std::int64_t elapsed = fading ? now - last_tick : kFadeTickUs;
        last_tick = now;
        popup_opacity = hud::StepFade(popup_opacity, want_popup, elapsed);
        hud_opacity = hud::StepFade(hud_opacity, want_hud, elapsed);
        fading = popup_opacity != (want_popup ? 1.0 : 0.0) || hud_opacity != (want_hud ? 1.0 : 0.0);
        guard.unlock();

        const bool hud_changed = !(drawn == shown.reading);
        shown.reading = drawn;
        if (hud_changed) hud_bitmap.reset();
        const float room = hud::PopupTextRoom(width, scale);
        const bool drawing = popup_opacity > 0.0 || hud_opacity > 0.0;
        if (!Render(raster, view, shown, scale, room, popup_opacity > 0.0, hud_opacity > 0.0)) {
            popup_opacity = 0.0;
            hud_opacity = 0.0;
            fading = false;
            retry.Failed(now, scale);
        } else if (drawing) {
            retry.Succeeded();
        }
        std::shared_ptr<graphics::OverlayFrame> frame;
        if ((popup_opacity > 0.0 && popup_bitmap != nullptr) || (hud_opacity > 0.0 && hud_bitmap != nullptr)) {
            const bool popup_on = popup_opacity > 0.0 && popup_bitmap != nullptr;
            const bool hud_on = hud_opacity > 0.0 && hud_bitmap != nullptr;
            const hud::Placement placed = hud::LayOut(
                current.position, width, height, popup_on ? popup_size : hud::Size{}, hud_on ? hud_size : hud::Size{},
                scale, hud::Smoothstep(popup_opacity), current.location_offset);
            frame = std::make_shared<graphics::OverlayFrame>();
            frame->count = 2;
            if (popup_on) {
                frame->layers[0] = {
                    popup_bitmap, placed.popup.x, placed.popup.y, static_cast<float>(hud::Smoothstep(popup_opacity))};
            }
            if (hud_on) {
                frame->layers[1] = {
                    hud_bitmap, placed.hud.x, placed.hud.y, static_cast<float>(hud::Smoothstep(hud_opacity))};
            }
        }
        if (!SameFrame(frame.get(), published.get())) {
            published = frame;
            source->Publish(std::move(frame));
        }

        guard.lock();
        const bool visible = published != nullptr;
        const bool ticking = fading || visible || (view.in_game && (current.fps || current.ping));
        const auto ready = [this] { return stopping || signal->woken; };
        if (ticking) {
            signal->changed.wait_for(guard, fading ? kFadeTick : kIdleTick, ready);
        } else {
            signal->changed.wait(guard, ready);
        }
        signal->woken = false;
    }
    guard.unlock();
    source->Publish(nullptr);
}

void ServerInfoOverlay::State::OnPlace(const GeoResult& result) {
    {
        const std::lock_guard guard(lock);
        if (result.generation != stats.generation()) return;
        stats.OnPlace(result.generation, result.place);
        const std::string place = result.place.empty() ? "unknown (" + result.error + ")" : result.place;
        std::fprintf(stderr, "  [server-info] server=%s location=%s%s\n", result.server.RedactedAddress().c_str(),
                     place.c_str(), result.cached ? " (cached)" : "");
        signal->woken = true;
    }
    signal->changed.notify_all();
    if (options.on_place && !result.place.empty()) options.on_place(result.place);
}

void ServerInfoOverlay::State::Apply(const config::OverlaySettings& next, bool log) {
    const std::lock_guard control_guard(control);
    std::unique_ptr<GeoLookup> retired_geo;
    {
        const std::lock_guard guard(lock);
        settings = next;
        if (log) std::fprintf(stderr, "%s\n", DescribeOverlay(next).c_str());
    }
    if (next.location && geo == nullptr && options.fetch) {
        auto made = std::make_unique<GeoLookup>(options.fetch, options.geo_cache_file,
                                                [this](const GeoResult& result) { OnPlace(result); });
        const std::lock_guard guard(lock);
        geo = std::move(made);
        if (stats.waiting_for_place() && stats.server()) geo->Request(stats.generation(), *stats.server());
    } else if (!next.location && geo != nullptr) {
        const std::lock_guard guard(lock);
        retired_geo = std::move(geo);
    }
    if (next.ping && !hooked) {
        auto made = std::make_unique<Sink>();
        {
            const std::lock_guard guard(lock);
            if (stats.server()) {
                made->target = stats.server()->Key();
                made->quic.SetTarget(stats.server()->Key());
            }
        }
        if (Bind(made.get())) {
            {
                const std::lock_guard guard(lock);
                sink = std::move(made);
            }
            if (options.install_datagram_hook) options.install_datagram_hook(&ServerInfoOverlay::ObserveDatagram);
            if (options.install_quic_hook) options.install_quic_hook(&ServerInfoOverlay::ObserveQuicRtt);
            hooked = true;
        } else {
            std::fprintf(stderr, "  [server-info] ping off: another overlay owns the packet hooks\n");
        }
    } else if (!next.ping && hooked) {
        if (options.install_datagram_hook) options.install_datagram_hook(nullptr);
        if (options.install_quic_hook) options.install_quic_hook(nullptr);
        Unbind(sink.get());
        const std::lock_guard guard(lock);
        sink.reset();
        hooked = false;
    }
    if (AnyOverlay(next) && !worker.joinable()) {
        {
            const std::lock_guard guard(lock);
            stopping = false;
        }
        source = std::make_shared<Source>(signal);
        worker = std::thread([this] { Run(); });
        running = true;
        graphics::SetOverlaySource(source);
    } else if (!AnyOverlay(next) && worker.joinable()) {
        graphics::SetOverlaySource(nullptr);
        {
            const std::lock_guard guard(lock);
            stopping = true;
        }
        signal->changed.notify_all();
        worker.join();
        running = false;
        source.reset();
        popup_bitmap.reset();
        hud_bitmap.reset();
    } else if (worker.joinable()) {
        Wake();
    }
}

void ServerInfoOverlay::State::Watch() {
    pollfd ends[2] = {{watch->fd(), POLLIN, 0}, {watcher_stop.get(), POLLIN, 0}};
    for (;;) {
        if (::poll(ends, 2, -1) < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (ends[1].revents != 0) return;
        if (!watch->Drain()) continue;
        if (::poll(&ends[1], 1, kDebounceMs) > 0) return;
        watch->Drain();
        config::OverlaySettings current;
        {
            const std::lock_guard guard(lock);
            current = settings;
        }
        std::string error;
        if (const std::optional<config::OverlaySettings> next = reloader->Reload(current, &error)) {
            Apply(*next, true);
        } else if (!error.empty()) {
            std::fprintf(stderr, "  [server-info] config not applied: %s\n", error.c_str());
        }
    }
}

ServerInfoOverlay::ServerInfoOverlay(OverlayOptions options) : state_(std::make_unique<State>(std::move(options))) {}

ServerInfoOverlay::~ServerInfoOverlay() { Stop(); }

void ServerInfoOverlay::Start() {
    if (state_->started) return;
    state_->started = true;
    if (!state_->options.config_file.empty()) {
        Result<std::unique_ptr<FileWatch>> watch = FileWatch::Create(state_->options.config_file);
        state_->watcher_stop = UniqueFd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        if (watch && state_->watcher_stop.get() >= 0) {
            state_->watch = std::move(*watch);
            state_->reloader =
                std::make_unique<OverlayConfigReloader>(state_->options.config_file, state_->options.settings);
        } else {
            std::fprintf(stderr, "  [server-info] config changes not followed: %s\n",
                         watch ? "no eventfd" : watch.error().message.c_str());
        }
    }
    state_->Apply(state_->options.settings, true);
    if (state_->watch != nullptr) state_->watcher = std::thread([state = state_.get()] { state->Watch(); });
}

void ServerInfoOverlay::Stop() {
    if (state_->watcher.joinable()) {
        const std::uint64_t one = 1;
        if (::write(state_->watcher_stop.get(), &one, sizeof one) < 0) std::perror("  [server-info] stop");
        state_->watcher.join();
    }
    config::OverlaySettings off = state_->options.settings;
    off.location = off.fps = off.ping = false;
    state_->Apply(off, false);
}

void ServerInfoOverlay::Apply(const config::OverlaySettings& settings) { state_->Apply(settings, true); }

void ServerInfoOverlay::OnGameEvent(const GameEvent& event) {
    {
        const std::lock_guard guard(state_->lock);
        const std::optional<Join> join = state_->stats.OnGameEvent(event);
        if (join) {
            const std::uint64_t key = join->server.Key();
            if (state_->sink != nullptr) {
                state_->sink->target.store(key, std::memory_order_relaxed);
                const std::lock_guard quic_guard(state_->sink->quic_lock);
                state_->sink->quic.Reset();
                state_->sink->quic.SetTarget(key);
            }
            if (state_->geo != nullptr && state_->settings.location)
                state_->geo->Request(join->generation, join->server);
        }
        if (event.kind == GameEvent::Kind::kLeft && state_->geo != nullptr) state_->geo->Drop();
        state_->signal->woken = true;
    }
    state_->signal->changed.notify_all();
}

bool ServerInfoOverlay::worker_running() const { return state_->running; }

bool ServerInfoOverlay::hooks_installed() const { return state_->hooked; }

void ServerInfoOverlay::ObserveDatagram(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes) {
    if (bytes < 0) return;
    const SinkUse use;
    Sink* const sink = use.get();
    if (sink == nullptr) return;
    const std::optional<Endpoint> endpoint = EndpointFromSockaddr(peer, peer_length);
    if (!endpoint) return;
    const std::uint64_t key = endpoint->Key();
    if (!outgoing) t_last_peer = key;
    if (key != sink->target.load(std::memory_order_relaxed)) return;
    sink->ring.Push(NowUs(), outgoing, static_cast<std::size_t>(bytes));
}

void ServerInfoOverlay::ObserveQuicRtt(std::uintptr_t connection, std::uint64_t smoothed_ns) {
    const SinkUse use;
    Sink* const sink = use.get();
    if (sink == nullptr) return;
    const std::lock_guard guard(sink->quic_lock);
    sink->quic.OnSample(connection, smoothed_ns, NowUs(), t_last_peer);
}

}
