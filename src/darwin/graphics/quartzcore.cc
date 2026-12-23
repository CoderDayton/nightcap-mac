// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// QuartzCore as a host library: CALayer as a property holder with a layer
// tree, CAMetalLayer's properties, timing functions and the media clock.
// Nothing composites; the client draws through OpenGL into its view, or
// through Metal into a CAMetalLayer's drawables (metal_layer.cc).

#include <time.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

#include "appkit/ak.h"
#include "libsystem/clock.h"
#include "metal.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/graphics/pacing.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using namespace ak;

struct FrameRateRange {
    float minimum, maximum, preferred;
};

double current_media_time() {
    timespec now{};
    clock_gettime(kUptimeClock, &now);
    return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
}

FrameRateRange frame_rate_range_make(float minimum, float maximum, float preferred) {
    return FrameRateRange{minimum, maximum, preferred};
}

Id layer_init(Id self, Sel) {
    set_number_prop(self, "contentsScale", 1);
    slot(self, "anchorPoint").v[0] = 0.5;
    slot(self, "anchorPoint").v[1] = 0.5;
    return self;
}
Id metal_layer_init(Id self, Sel cmd) {
    set_number_prop(self, "opaque", 1);
    return layer_init(self, cmd);
}
void metal_layer_set_opaque(Id self, Sel, signed char opaque) {
    set_number_prop(self, "opaque", opaque != 0 ? 1 : 0);
    note_layer_opaque(self, opaque != 0);
}
Id layer_make(Id cls, Sel) { return keep(msg(msg(cls, "alloc"), "init")); }

Id layer_sublayers(Id self, Sel) { return S(self).subviews.empty() ? nullptr : array_from(S(self).subviews); }
Id layer_superlayer(Id self, Sel) { return S(self).superview; }
void layer_remove_from_superlayer(Id self, Sel) {
    Id parent = S(self).superview;
    if (parent == nullptr) return;
    auto& list = S(parent).subviews;
    const auto found = std::find(list.begin(), list.end(), self);
    S(self).superview = nullptr;
    if (found != list.end()) {
        list.erase(found);
        objc::release(self);
    }
}
void layer_add_sublayer(Id self, Sel, Id layer) {
    if (layer == nullptr || layer == self) return;
    objc::retain(layer);
    layer_remove_from_superlayer(layer, nullptr);
    S(self).subviews.push_back(layer);
    S(layer).superview = self;
}
void layer_ignore(Id, Sel) {}

struct DisplayLink {
    std::mutex mutex;
    Id target = nullptr;
    Sel selector = nullptr;
    Id view = nullptr;
    Id timer = nullptr;
    Id loop = nullptr;
    Id mode = nullptr;
    double display_interval = 1.0 / 60;
    double interval = 1.0 / 60;
    double timestamp = 0;
    double target_timestamp = 0;
    double next_due = 0;
    double fired_at = 0;
    double next_screen_check = 0;
    double requested_hz = 0;
    FrameRateRange range{};
    bool paused = false;
};

DisplayLink& link_of(Id self) { return *fnd::state<DisplayLink>(self); }

void link_stop(DisplayLink& link) {
    if (link.timer != nullptr) {
        msg<void>(link.timer, "invalidate");
        objc::release(link.timer);
        link.timer = nullptr;
    }
}

void link_detach(DisplayLink& link) {
    link_stop(link);
    if (link.loop != nullptr) objc::release(link.loop);
    if (link.mode != nullptr) objc::release(link.mode);
    link.loop = link.mode = nullptr;
}

void link_arm(Id self, DisplayLink& link) {
    link_stop(link);
    if (link.loop == nullptr || link.paused || link.target == nullptr) return;
    link.timer = objc::retain(msg<Id>(as_id(objc::class_named("NSTimer")),
                                      "timerWithTimeInterval:target:selector:userInfo:repeats:", link.interval, self,
                                      objc::sel_register("nightcapDisplayLinkTick:"), static_cast<Id>(nullptr), true));
    link.next_due = current_media_time() + link.interval;
    msg<void>(link.loop, "addTimer:forMode:", link.timer, link.mode);
}

void link_apply_rate(Id self, DisplayLink& link) {
    const double display_hz = 1.0 / link.display_interval;
    const double hz = link.requested_hz;
    const double interval = 1.0 / (hz > 0 && hz < display_hz ? hz : display_hz);
    if (interval == link.interval) return;
    link.interval = interval;
    if (link.timer != nullptr) link_arm(self, link);
}

void link_follow_screen(Id self, DisplayLink& link) {
    Id view = objc::weak_load_retained(&link.view);
    if (view == nullptr) return;
    const double hz = ak::view_refresh_hz(view);
    objc::release(view);
    if (hz < 1 || 1.0 / hz == link.display_interval) return;
    link.display_interval = 1.0 / hz;
    link_apply_rate(self, link);
}

void link_dealloc(Id self, Sel) {
    if (auto* link = fnd::state<DisplayLink>(self)) {
        link_detach(*link);
        objc::weak_store(&link->view, nullptr);
        if (link->target != nullptr) objc::release(link->target);
        delete link;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void link_tick(Id self, Sel, Id) {
    DisplayLink& link = link_of(self);
    Id target = nullptr;
    Sel selector = nullptr;
    {
        const std::lock_guard lock(link.mutex);
        const double now = current_media_time();
        if (now >= link.next_screen_check) {
            link.next_screen_check = now + 1;
            link_follow_screen(self, link);
        }
        if (link.paused || link.target == nullptr || now + link.display_interval * 0.5 < link.next_due) return;
        graphics::pacing::DisplayTick(static_cast<std::int64_t>((now - link.next_due) * 1e9));
        if (link.fired_at > 0) {
            graphics::pacing::Sample(graphics::pacing::Stat::kTickInterval,
                                     static_cast<std::int64_t>((now - link.fired_at) * 1e9));
        }
        link.fired_at = now;
        link.next_due = std::max(link.next_due + link.interval, now);
        link.timestamp = now;
        link.target_timestamp = now + link.display_interval;
        target = objc::retain(link.target);
        selector = link.selector;
    }
    objc::send<void>(target, selector, self);
    objc::release(target);
}

void link_add_to_run_loop(Id self, Sel, Id loop, Id mode) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    if (link.loop != nullptr || loop == nullptr) return;
    link.loop = objc::retain(loop);
    link.mode = mode != nullptr ? objc::retain(mode) : nullptr;
    link_arm(self, link);
}

void link_remove_from_run_loop(Id self, Sel, Id, Id) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    link_detach(link);
}

void link_invalidate(Id self, Sel) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    link_detach(link);
    if (link.target != nullptr) objc::release(link.target);
    link.target = nullptr;
}

void link_set_range(Id self, Sel, FrameRateRange range) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    link.range = range;
    link.requested_hz = range.preferred > 0 ? range.preferred : range.maximum;
    link_apply_rate(self, link);
}
void link_set_fps(Id self, Sel, std::int64_t fps) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    const auto hz = static_cast<float>(std::max<std::int64_t>(fps, 0));
    link.range = FrameRateRange{hz, hz, hz};
    link.requested_hz = hz;
    link_apply_rate(self, link);
}

template <typename T, T DisplayLink::* Field>
T link_get(Id self, Sel) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    return link.*Field;
}
std::int64_t link_fps(Id self, Sel) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    return static_cast<std::int64_t>(link.range.preferred + 0.5f);
}
void link_set_paused(Id self, Sel, bool paused) {
    DisplayLink& link = link_of(self);
    const std::lock_guard lock(link.mutex);
    if (link.paused == paused) return;
    link.paused = paused;
    link_arm(self, link);
}

Id timing_with_name(Id cls, Sel, Id name) {
    Id function = keep(msg(cls, "new"));
    set_object_prop(function, "name", name);
    return function;
}

std::map<std::string, Id>& constants() {
    static std::map<std::string, Id> table;
    return table;
}

void define_classes() {
    Class root = &objc::g_nsobject_class;
    Builder layer("CALayer", root);
    layer.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("init", layer_init)
        .cmethod("layer", layer_make)
        .method("sublayers", layer_sublayers)
        .method("superlayer", layer_superlayer)
        .method("addSublayer:", layer_add_sublayer)
        .method("removeFromSuperlayer", layer_remove_from_superlayer)
        .method("setNeedsDisplay", layer_ignore)
        .method("setNeedsLayout", layer_ignore)
        .method("layoutIfNeeded", layer_ignore)
        .method("displayIfNeeded", layer_ignore);
    add_fallback(layer);
    define_props(layer, {{"frame", 'r'},
                         {"bounds", 'r'},
                         {"position", 'p'},
                         {"anchorPoint", 'p'},
                         {"contentsScale", 'd'},
                         {"zPosition", 'd'},
                         {"opaque", 'b', "isOpaque"},
                         {"hidden", 'b', "isHidden"},
                         {"masksToBounds", 'b'},
                         {"needsDisplayOnBoundsChange", 'b'},
                         {"backgroundColor", '@'},
                         {"contents", '@'},
                         {"delegate", '@'},
                         {"name", '@'},
                         {"contentsGravity", '@'},
                         {"mask", '@'}});
    Class layer_class = layer.finish();

    // Shapes are kept, not rasterised: the client draws its own window contents.
    Builder shape("CAShapeLayer", layer_class);
    define_props(shape,
                 {{"path", '@'}, {"fillColor", '@'}, {"strokeColor", '@'}, {"fillRule", '@'}, {"lineWidth", 'd'}});
    shape.finish();

    Builder metal("CAMetalLayer", layer_class);
    // First, so these win over the plain properties below.
    mtl::add_layer_methods(metal);
    metal.method("init", metal_layer_init).method("setOpaque:", metal_layer_set_opaque);
    define_props(metal, {{"device", '@'},
                         {"pixelFormat", 'i'},
                         {"drawableSize", 's'},
                         {"framebufferOnly", 'b'},
                         {"presentsWithTransaction", 'b'},
                         {"displaySyncEnabled", 'b'},
                         {"maximumDrawableCount", 'i'},
                         {"colorspace", '@'}});
    metal.finish();

    Builder("CADisplayLink", root)
        .ivar("_impl")
        .method("dealloc", link_dealloc)
        .method("nightcapDisplayLinkTick:", link_tick)
        .method("addToRunLoop:forMode:", link_add_to_run_loop)
        .method("removeFromRunLoop:forMode:", link_remove_from_run_loop)
        .method("invalidate", link_invalidate)
        .method("preferredFrameRateRange", link_get<FrameRateRange, &DisplayLink::range>,
                "{CAFrameRateRange=fff}16@0:8")
        .method("setPreferredFrameRateRange:", link_set_range, "v28@0:8{CAFrameRateRange=fff}16")
        .method("preferredFramesPerSecond", link_fps)
        .method("setPreferredFramesPerSecond:", link_set_fps)
        .method("timestamp", link_get<double, &DisplayLink::timestamp>)
        .method("targetTimestamp", link_get<double, &DisplayLink::target_timestamp>)
        .method("duration", link_get<double, &DisplayLink::display_interval>)
        .method("isPaused", link_get<bool, &DisplayLink::paused>)
        .method("setPaused:", link_set_paused)
        .finish();

    Builder timing("CAMediaTimingFunction", root);
    timing.ivar("_impl").method("dealloc", ak_dealloc).cmethod("functionWithName:", timing_with_name);
    add_fallback(timing);
    timing.finish();
}

void ensure_classes() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, define_classes);
}

}  // namespace

Id ak::display_link_create(Id target, Sel selector, Id view) {
    ensure_classes();
    Id self = fnd::make_instance(objc::class_named("CADisplayLink"));
    auto* link = new DisplayLink;
    link->target = objc::retain(target);
    link->selector = selector;
    objc::weak_store(&link->view, view);
    const double refresh_hz = view_refresh_hz(view);
    link->display_interval = link->interval = 1.0 / (refresh_hz >= 1 ? refresh_hz : 60);
    link->next_screen_check = current_media_time() + 1;
    fnd::state_slot(self) = link;
    return keep(self);
}

loader::HostLibrary make_quartzcore() {
    ensure_classes();
    loader::HostLibrary library{std::string(kQuartzCoreInstallName)};
    for (const char* name : {"CALayer", "CAMetalLayer", "CAShapeLayer", "CAMediaTimingFunction"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    constants()["_kCAMediaTimingFunctionEaseIn"] = constant_string("easeIn");
    constants()["_kCAMediaTimingFunctionEaseOut"] = constant_string("easeOut");
    constants()["_kCAMediaTimingFunctionEaseInEaseOut"] = constant_string("easeInEaseOut");
    constants()["_kCAMediaTimingFunctionLinear"] = constant_string("linear");
    for (auto& [symbol, object] : constants()) define(library, symbol, &object);
    define(library, "_CACurrentMediaTime", &current_media_time);
    define(library, "_CAFrameRateRangeMake", &frame_rate_range_make);
    return library;
}

}  // namespace nightcap::darwin
