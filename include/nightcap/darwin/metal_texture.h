// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_METAL_TEXTURE_H_
#define NIGHTCAP_DARWIN_METAL_TEXTURE_H_

#include <memory>

namespace nightcap::metal {
class Texture;
struct CommitHook;
}

namespace nightcap::darwin {

// The texture behind an id<MTLTexture> the client made; null for anything else.
std::shared_ptr<metal::Texture> metal_texture_of(void* texture);
// Runs `hook` when the client commits this id<MTLCommandBuffer>; false for
// anything else, or one already committed.
bool metal_on_commit(void* command_buffer, std::shared_ptr<const metal::CommitHook> hook);

}

#endif
