// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/server_info_overlay.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "hud_raster.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/overlay/slot.h"
#include "nightcap/overlay/stack.h"
#include "nightcap/session/hud_layout.h"
#include "nightcap/session/overlay_config.h"
#include "nightcap/session/overlay_switches.h"
#include "nightcap/session/overlay_text.h"
#include "nightcap/session/ping.h"
#include "nightcap/session/server_ping.h"
#include "nightcap/session/session_stats.h"

namespace nightcap::session {
namespace {

constexpr auto kIdleTick = std::chrono::milliseconds(250);
constexpr auto kFadeTick = std::chrono::milliseconds(16);
constexpr std::int64_t kFadeTickUs = 16'000;
constexpr int kDebounceMs = 50;
// Clicks this close together are saved as one.
constexpr int kSaveAfterMs = 200;

std::int64_t NowUs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return std::int64_t{now.tv_sec} * 1'000'000 + now.tv_nsec / 1000;
}

struct Sink {
    std::atomic<std::uint64_t> target{0};
    PacketRing ring{NowUs()};
};

std::atomic<Sink*> g_sink{nullptr};
std::atomic<int> g_in_flight{0};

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

// How one overlay is drawn. Edit mode sets each its own.
struct Look {
    float scale = 0;
    float opacity = 0;
    friend bool operator==(const Look&, const Look&) = default;
};

struct Shown {
    std::string place;
    bool flag = false;
    float room = 0;
    Look popup;
    Look hud;
    hud::HudReading reading;
};

// Each has its own font size, which would otherwise be set again for every one drawn.
struct Rasters {
    explicit Rasters(const std::filesystem::path& fonts) : popup(fonts), hud(fonts), slot(MakeTextDrawer(fonts)) {}
    hud::Raster popup;
    hud::Raster hud;
    overlay::TextDrawer slot;
};

std::string_view StatsName(const config::OverlaySettings& settings) {
    if (settings.fps && settings.ping) return "FPS and ping";
    return settings.fps ? "FPS" : "Ping";
}

}

struct ServerInfoOverlay::State {
    explicit State(OverlayOptions given)
        : options(std::move(given)),
          switches(std::make_shared<OverlaySwitches>(options.stack)),
          settings(options.settings) {}

    void Wake() { signal->Wake(); }
    config::OverlaySettings Current() {
        const std::lock_guard guard(lock);
        return settings;
    }

    void Run();
    void Follow();
    void Changed(std::vector<config::Edit>& unsaved);
    void Reload();
    void Save(std::vector<config::Edit>& unsaved);
    void Apply(const config::OverlaySettings& next, bool log);
    void OnPlace(const GeoResult& result);
    bool Render(Rasters& rasters, const StatsView& view, Shown& shown, const Look& popup, const Look& hud, float room,
                bool flag, bool want_popup, bool want_hud);

    OverlayOptions options;
    std::shared_ptr<OverlaySwitches> switches;
    std::mutex control;
    std::shared_ptr<Signal> signal = std::make_shared<Signal>();
    std::mutex& lock = signal->lock;
    config::OverlaySettings settings;
    SessionStats stats{&NowUs};
    bool stopping = false;
    std::thread worker;
    std::unique_ptr<overlay::Stack::Attachment> attachment;
    std::unique_ptr<Sink> sink;
    bool started = false;
    std::atomic<bool> hooked{false};
    std::atomic<bool> running{false};
    std::unique_ptr<GeoLookup> geo;
    std::optional<Endpoint> stun_block;
    std::uint64_t stun_block_generation = 0;
    bool closing = false;
    std::thread follower;
    UniqueFd follower_stop;
    std::unique_ptr<OverlayConfigReloader> reloader;
    std::unique_ptr<FileWatch> watch;
    std::uint64_t bitmap_ids = 0;
    std::shared_ptr<const graphics::OverlayBitmap> popup_bitmap;
    std::shared_ptr<const graphics::OverlayBitmap> hud_bitmap;
    hud::Size popup_size;
    hud::Size hud_size;
    std::shared_ptr<const graphics::OverlayBitmap> popup_solid;
    std::shared_ptr<const graphics::OverlayBitmap> hud_solid;
    overlay::Slot popup_slot;
    overlay::Slot hud_slot;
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

}

bool ServerInfoOverlay::State::Render(Rasters& rasters, const StatsView& view, Shown& shown, const Look& popup,
                                      const Look& hud, float room, bool flag, bool want_popup, bool want_hud) {
    // A fading popup has no place left to draw again.
    if (popup != shown.popup && (popup.scale != shown.popup.scale || !view.place.empty())) popup_bitmap.reset();
    if (hud != shown.hud) hud_bitmap.reset();
    shown.popup = popup;
    shown.hud = hud;
    rasters.popup.SetPanelOpacity(popup.opacity);
    rasters.hud.SetPanelOpacity(hud.opacity);
    if (want_popup && !view.place.empty() &&
        (view.place != shown.place || flag != shown.flag || room != shown.room || popup_bitmap == nullptr)) {
        std::optional<hud::Image> image = rasters.popup.Popup(view.place, popup.scale, room, flag);
        if (!image) return false;
        popup_size = {image->width, image->height};
        popup_bitmap = ToBitmap(std::move(*image), ++bitmap_ids);
        shown.place = view.place;
        shown.flag = flag;
        shown.room = room;
    }
    if (want_hud && hud_bitmap == nullptr) {
        std::optional<hud::Image> image = rasters.hud.Hud(shown.reading, hud.scale);
        if (!image) return false;
        hud_size = {image->width, image->height};
        hud_bitmap = ToBitmap(std::move(*image), ++bitmap_ids);
    }
    const auto keep_solid = [this](std::shared_ptr<const graphics::OverlayBitmap>& solid, hud::Size size) {
        if (size.width == 0 || (solid != nullptr && solid->width == size.width && solid->height == size.height)) return;
        solid = ToBitmap(hud::Raster::SolidBubble(size.width, size.height), ++bitmap_ids);
    };
    keep_solid(popup_solid, popup_size);
    keep_solid(hud_solid, hud_size);
    return true;
}

void ServerInfoOverlay::State::Run() {
    Rasters rasters(options.font_folder);
    StunPinger stun;
    std::vector<PacketEvent> events;
    std::uint64_t server_generation = 0;
    double popup_opacity = 0.0;
    double hud_opacity = 0.0;
    bool fading = false;
    std::int64_t last_tick = NowUs();
    Shown shown;
    hud::HudReading drawn;
    PingRating rating = PingRating::kGood;
    hud::RenderRetry retry;
    overlay::Stack& stack = *options.stack;
    std::unique_lock guard(lock);
    stats.SetLastPlace(SanitizePlace(options.last_place));
    while (!stopping) {
        const std::int64_t now = NowUs();
        const config::OverlaySettings current = settings;
        if (current.ping) {
            if (stats.generation() != server_generation) {
                if (stats.server()) {
                    stun.Target(*stats.server());
                } else {
                    stun.Clear();
                }
                server_generation = stats.generation();
            }
            if (stun_block && stun_block_generation == server_generation) stun.Sibling(*stun_block);
            stun.Tick(now);
            if (sink != nullptr) {
                events.clear();
                sink->ring.Drain(&events);
                if (std::ranges::any_of(events, [](const PacketEvent& event) { return !event.outgoing; })) {
                    stats.OnPacket();
                }
            }
            // Only a STUN round trip: without one the ping stays unknown rather than guessed.
            stats.OnPing(stun.EstimateMs(now));
        }
        stats.OnFrames(stack.presented(), current.update_interval_ms);
        const bool editing = stack.editing();
        // Edit mode needs the picture of what is off too, for where and how large it would be.
        const config::OverlaySettings drawn_as = editing ? switches->Previewed(current) : current;
        const StatsView view = stats.View(drawn_as, editing);
        if (view.log_line) std::fprintf(stderr, "%s\n", view.log_line->c_str());
        const std::uint32_t width = stack.width();
        const std::uint32_t height = stack.height();
        const float scale = hud::QuantizeScale(stack.scale());
        const bool can_show = width > 0 && height > 0 && retry.Allowed(now, scale);
        const bool want_popup = can_show && view.popup;
        const bool want_hud = can_show && view.hud;
        if (view.ping >= 0) rating = RatePing(view.ping, rating);
        if (drawn_as.fps || drawn_as.ping) drawn = {drawn_as.fps, view.fps, drawn_as.ping, view.ping, rating};
        const std::int64_t elapsed = fading ? now - last_tick : kFadeTickUs;
        last_tick = now;
        popup_opacity = hud::StepFade(popup_opacity, want_popup, elapsed);
        hud_opacity = hud::StepFade(hud_opacity, want_hud, elapsed);
        fading = popup_opacity != (want_popup ? 1.0 : 0.0) || hud_opacity != (want_hud ? 1.0 : 0.0);
        guard.unlock();

        const bool hud_changed = !(drawn == shown.reading);
        shown.reading = drawn;
        if (hud_changed) hud_bitmap.reset();
        const auto look = [&](overlay::Item item) {
            const overlay::Style style = stack.StyleOf(item);
            return Look{scale * style.size, style.opacity};
        };
        const Look popup_look = look(overlay::Item::kLocation), hud_look = look(overlay::Item::kStats);
        const float room = hud::PopupTextRoom(width, popup_look.scale);
        const bool drawing = popup_opacity > 0.0 || hud_opacity > 0.0;
        if (!Render(rasters, view, shown, popup_look, hud_look, room, current.location_flag, popup_opacity > 0.0,
                    hud_opacity > 0.0)) {
            popup_opacity = 0.0;
            hud_opacity = 0.0;
            fading = false;
            retry.Failed(now, scale);
        } else if (drawing) {
            retry.Succeeded();
        }
        const bool popup_on = popup_opacity > 0.0 && popup_bitmap != nullptr;
        const bool hud_on = hud_opacity > 0.0 && hud_bitmap != nullptr;
        std::array<overlay::ItemLayer, 2> layers{{{overlay::Item::kLocation, {}}, {overlay::Item::kStats, {}}}};
        if (popup_on || hud_on) {
            const auto lay_out = [&](bool popup, bool stats_too) {
                return hud::LayOut(current.position, width, height, popup ? popup_size : hud::Size{},
                                   stats_too ? hud_size : hud::Size{}, scale, hud::Smoothstep(popup_opacity),
                                   current.location_offset);
            };
            // They make room for each other only while both sit where Settings puts them.
            const bool apart = stack.moved(overlay::Item::kLocation) || stack.moved(overlay::Item::kStats);
            const hud::Placement placed = apart ? hud::Placement{lay_out(true, false).popup, lay_out(false, true).hud}
                                                : lay_out(popup_on, hud_on);
            if (popup_on) {
                layers[0].layer = {
                    popup_bitmap, placed.popup.x, placed.popup.y, static_cast<float>(hud::Smoothstep(popup_opacity))};
                layers[0].radius = static_cast<float>(popup_size.height) / 2.0F;
                layers[0].solid = popup_solid;
                layers[0].name = "Server location";
            }
            if (hud_on) {
                layers[1].layer = {
                    hud_bitmap, placed.hud.x, placed.hud.y, static_cast<float>(hud::Smoothstep(hud_opacity))};
                layers[1].radius = static_cast<float>(hud_size.height) / 2.0F;
                layers[1].solid = hud_solid;
                layers[1].name = StatsName(drawn_as);
                layers[1].corner = current.position == config::OverlayPosition::kBottomLeft;
            }
        }
        if (editing) {
            const auto slot = [&](overlay::Slot& picture, overlay::ItemLayer& layer, hud::Size size) {
                if (layer.layer.bitmap == nullptr) return;
                const overlay::SlotLook slot_look{
                    {size.width, size.height}, layer.radius, stack.panel_scale(), std::string(layer.name)};
                layer.slot = picture.Paint(slot_look, rasters.slot, ++bitmap_ids);
            };
            slot(popup_slot, layers[0], popup_size);
            slot(hud_slot, layers[1], hud_size);
        }
        stack.Show(layers);

        guard.lock();
        const bool visible = popup_on || hud_on;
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
    const std::array<overlay::ItemLayer, 2> hidden{{{overlay::Item::kLocation, {}}, {overlay::Item::kStats, {}}}};
    stack.Show(hidden);
}

void ServerInfoOverlay::State::OnPlace(const GeoResult& result) {
    {
        const std::lock_guard guard(lock);
        if (result.generation != stats.generation()) return;
        stats.OnPlace(result.generation, result.place);
        stun_block = result.stun_block;
        stun_block_generation = result.generation;
        std::fprintf(stderr, "%s\n", DescribePlace(result).c_str());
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
    options.stack->SetBase(overlay::Item::kLocation, std::to_string(next.location_offset));
    options.stack->SetBase(overlay::Item::kStats, OverlayPositionName(next.position));
    switches->Note(next);
    if (options.on_settings) options.on_settings(next);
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
            if (stats.server()) made->target = stats.server()->Key();
        }
        if (Bind(made.get())) {
            {
                const std::lock_guard guard(lock);
                sink = std::move(made);
            }
            if (options.install_datagram_hook) options.install_datagram_hook(&ServerInfoOverlay::ObserveDatagram);
            hooked = true;
        } else {
            std::fprintf(stderr,
                         "  [server-info] packet hooks off: another overlay owns them; ping comes from STUN alone\n");
        }
    } else if (!next.ping && hooked) {
        if (options.install_datagram_hook) options.install_datagram_hook(nullptr);
        Unbind(sink.get());
        const std::lock_guard guard(lock);
        sink.reset();
        hooked = false;
    }
    const bool wanted = AnyOverlay(next) || (options.stack->editing() && !closing);
    if (wanted && !worker.joinable()) {
        {
            const std::lock_guard guard(lock);
            stopping = false;
        }
        attachment = options.stack->Attach([signal = signal] { signal->Wake(); });
        worker = std::thread([this] { Run(); });
        running = true;
    } else if (!wanted && worker.joinable()) {
        {
            const std::lock_guard guard(lock);
            stopping = true;
        }
        signal->changed.notify_all();
        worker.join();
        running = false;
        attachment.reset();
        popup_bitmap.reset();
        hud_bitmap.reset();
    } else if (worker.joinable()) {
        Wake();
    }
}

void ServerInfoOverlay::State::Reload() {
    if (reloader == nullptr) return;
    std::string error;
    if (const std::optional<config::OverlaySettings> next = reloader->Reload(Current(), &error)) {
        Apply(*next, true);
    } else if (!error.empty()) {
        std::fprintf(stderr, "  [server-info] config not applied: %s\n", error.c_str());
    }
}

// What edit mode changed goes into `unsaved`, over an older change to the same setting.
void ServerInfoOverlay::State::Changed(std::vector<config::Edit>& unsaved) {
    const std::vector<OverlaySwitches::Change> changes = switches->Take();
    const config::OverlaySettings before = Current();
    config::OverlaySettings next = before;
    for (const OverlaySwitches::Change& change : changes) change(next);
    for (config::Edit& edit : EditsBetween(before, next)) {
        const auto same = std::ranges::find(unsaved, edit.key, &config::Edit::key);
        same == unsaved.end() ? unsaved.push_back(std::move(edit)) : void(*same = std::move(edit));
    }
    Apply(next, !changes.empty());
}

void ServerInfoOverlay::State::Save(std::vector<config::Edit>& unsaved) {
    const std::vector<config::Edit> edits = std::exchange(unsaved, {});
    if (edits.empty() || options.config_file.empty()) return;
    if (const std::string error = SaveOverlayEdits(options.config_file, edits); !error.empty()) {
        std::fprintf(stderr, "  [server-info] overlay settings not saved: %s\n", error.c_str());
    }
    // Before the next click, which this write would undo if it were only noticed after it.
    Reload();
}

void ServerInfoOverlay::State::Follow() {
    // poll skips an fd of -1.
    std::array<pollfd, 3> ends = {
        {{follower_stop.get(), POLLIN, 0},
         {switches->fd(), POLLIN, 0},
         {watch != nullptr ? watch->fd() : -1, POLLIN, 0}}};
    std::vector<config::Edit> unsaved;
    for (;;) {
        const int ready = ::poll(ends.data(), ends.size(), unsaved.empty() ? -1 : kSaveAfterMs);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || ends[0].revents != 0) break;
        if (ready == 0) {
            Save(unsaved);
            continue;
        }
        if (ends[1].revents != 0) Changed(unsaved);
        if (ends[2].revents != 0 && watch->Drain()) {
            if (::poll(ends.data(), 1, kDebounceMs) > 0) break;
            watch->Drain();
            Reload();
        }
    }
    Save(unsaved);
}

ServerInfoOverlay::ServerInfoOverlay(OverlayOptions options) : state_(std::make_unique<State>(std::move(options))) {}

ServerInfoOverlay::~ServerInfoOverlay() { Stop(); }

void ServerInfoOverlay::Start() {
    if (state_->started) return;
    state_->started = true;
    if (!state_->options.config_file.empty()) {
        Result<std::unique_ptr<FileWatch>> watch = FileWatch::Create(state_->options.config_file);
        if (watch) {
            state_->watch = std::move(*watch);
            state_->reloader =
                std::make_unique<OverlayConfigReloader>(state_->options.config_file, state_->options.settings);
        } else {
            std::fprintf(stderr, "  [server-info] config changes not followed: %s\n", watch.error().message.c_str());
        }
    }
    state_->Apply(state_->options.settings, true);
    state_->follower_stop = UniqueFd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (state_->follower_stop.get() < 0) {
        std::perror("  [server-info] changes not followed");
        return;
    }
    state_->follower = std::thread([state = state_.get()] { state->Follow(); });
}

void ServerInfoOverlay::Stop() {
    if (state_->follower.joinable()) {
        const std::uint64_t one = 1;
        if (::write(state_->follower_stop.get(), &one, sizeof one) < 0) std::perror("  [server-info] stop");
        state_->follower.join();
    }
    state_->closing = true;
    config::OverlaySettings off = state_->Current();
    off.location = off.fps = off.ping = false;
    state_->Apply(off, false);
}

void ServerInfoOverlay::Apply(const config::OverlaySettings& settings) { state_->Apply(settings, true); }

overlay::Controls ServerInfoOverlay::Controls() { return state_->switches->Controls(); }

void ServerInfoOverlay::OnGameEvent(const GameEvent& event) {
    {
        const std::lock_guard guard(state_->lock);
        const std::optional<Join> join = state_->stats.OnGameEvent(event);
        if (join) {
            const std::uint64_t key = join->server.Key();
            if (state_->sink != nullptr) state_->sink->target.store(key, std::memory_order_relaxed);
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
    if (key != sink->target.load(std::memory_order_relaxed)) return;
    sink->ring.Push(NowUs(), outgoing, static_cast<std::size_t>(bytes));
}

}
