// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// The camera and web classes the client calls at startup. Any other message to
// them still reaches the missing-class stand-in.

#include "fnd.h"

namespace nightcap::darwin::fnd {
namespace {

Id no_devices(Id, Sel, Id) { return array_from({}); }
Id no_device(Id, Sel, Id) { return nullptr; }

Id web_preferences(Id cls, Sel) {
  static Id shared = objc::retain(msg(msg(cls, "alloc"), "init"));
  return shared;
}
void web_flag(Id, Sel, signed char) {}

}

void define_devices() {
  Builder camera("AVCaptureDevice", &objc::g_nsobject_class);
  camera.cmethod("devicesWithMediaType:", no_devices).cmethod("defaultDeviceWithMediaType:", no_device);
  add_missing_fallback(camera);
  camera.finish();

  Builder web("WebPreferences", &objc::g_nsobject_class);
  web.cmethod("standardPreferences", web_preferences).method("setPlugInsEnabled:", web_flag);
  add_missing_fallback(web);
  web.finish();
}

}
