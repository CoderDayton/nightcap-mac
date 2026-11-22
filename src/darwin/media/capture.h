// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include "nightcap/platform/camera.h"

namespace nightcap::darwin::capture {

// Replaces the SDL cameras AVCaptureDevice lists.
void set_source(std::shared_ptr<platform::CameraSource> source);
// Overrides NIGHTCAP_CAMERA. Without access no camera is listed, so none can be opened.
void set_camera_allowed(bool allowed);

}  // namespace nightcap::darwin::capture
