// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_TEXTURE_OVERRIDES_H_
#define NIGHTCAP_DARWIN_TEXTURE_OVERRIDES_H_

#include <memory>

namespace nightcap::graphics {
class TextureOverrides;
}

namespace nightcap::darwin {

void set_texture_overrides(std::shared_ptr<graphics::TextureOverrides> overrides);

}

#endif
