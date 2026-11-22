// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_METAL_LAYER_H_
#define NIGHTCAP_DARWIN_METAL_LAYER_H_

#include <memory>

#include "foundation/fnd.h"
#include "nightcap/metal/layer.h"

namespace nightcap::darwin::mtl {

// Null for nil or an object that is not a CAMetalDrawable of Nightcap's.
std::shared_ptr<metal::Layer::Drawable> drawable_of(fnd::Id drawable);
// The backend window the drawable is shown in.
int drawable_window(fnd::Id drawable);

}

#endif
