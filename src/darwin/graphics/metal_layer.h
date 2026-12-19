// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_METAL_LAYER_H_
#define NIGHTCAP_DARWIN_METAL_LAYER_H_

#include <memory>

#include "foundation/fnd.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/layer.h"

namespace nightcap::darwin::mtl {

// Null for nil or an object that is not a CAMetalDrawable of Nightcap's.
std::shared_ptr<metal::Layer::Drawable> drawable_of(fnd::Id drawable);
// The backend window the drawable is shown in.
int drawable_window(fnd::Id drawable);
// A drawable that draws offscreen runs its presented handlers when `commands` completes.
void present_offscreen(fnd::Id drawable, metal::CommandBuffer& commands);
// Queues `drawable` to be shown in backend `window` when `command_buffer`
// commits. False when the buffer is not the client's or was committed.
bool present_on(fnd::Id command_buffer, std::shared_ptr<metal::Layer::Drawable> drawable, int window);
// VR's desktop view: a drawable of the main window, queued to be shown when
// `command_buffer` commits. Null when there is none, or the client draws to
// that window itself.
std::shared_ptr<metal::Texture> mirror_target(fnd::Id command_buffer);

}

#endif
