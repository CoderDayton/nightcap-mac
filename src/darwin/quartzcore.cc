// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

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
#include "clock.h"
#include "metal.h"
#include "nightcap/darwin/appkit.h"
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

FrameRateRange frame_rate_range_make(float minimum, float maximum, float preferred) { return FrameRateRange{minimum, maximum, preferred}; }

Id layer_init(Id self, Sel) {
  set_number_prop(self, "contentsScale", 1);
  slot(self, "anchorPoint").v[0] = 0.5;
  slot(self, "anchorPoint").v[1] = 0.5;
  return self;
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
  define_props(layer, {{"frame", 'r'}, {"bounds", 'r'}, {"position", 'p'}, {"anchorPoint", 'p'}, {"contentsScale", 'd'},
                       {"zPosition", 'd'}, {"opaque", 'b', "isOpaque"}, {"hidden", 'b', "isHidden"}, {"masksToBounds", 'b'},
                       {"needsDisplayOnBoundsChange", 'b'}, {"backgroundColor", '@'}, {"contents", '@'}, {"delegate", '@'},
                       {"name", '@'}, {"contentsGravity", '@'}});
  Class layer_class = layer.finish();

  Builder metal("CAMetalLayer", layer_class);
  // First, so these win over the plain properties below.
  mtl::add_layer_methods(metal);
  define_props(metal, {{"device", '@'}, {"pixelFormat", 'i'}, {"drawableSize", 's'}, {"framebufferOnly", 'b'},
                       {"presentsWithTransaction", 'b'}, {"displaySyncEnabled", 'b'}, {"maximumDrawableCount", 'i'},
                       {"colorspace", '@'}});
  metal.finish();

  Builder timing("CAMediaTimingFunction", root);
  timing.ivar("_impl").method("dealloc", ak_dealloc).cmethod("functionWithName:", timing_with_name);
  add_fallback(timing);
  timing.finish();
}

}  // namespace

loader::HostLibrary make_quartzcore() {
  ensure_foundation_defined();
  static std::once_flag once;
  std::call_once(once, define_classes);
  loader::HostLibrary library{std::string(kQuartzCoreInstallName)};
  for (const char* name : {"CALayer", "CAMetalLayer", "CAMediaTimingFunction"}) {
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
