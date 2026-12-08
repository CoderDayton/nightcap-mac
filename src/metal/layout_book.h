// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_LAYOUT_BOOK_H_
#define NIGHTCAP_SRC_METAL_LAYOUT_BOOK_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

#include "nightcap/metal/resources.h"

namespace nightcap::metal {

// The layouts one command buffer works with. Metal runs buffers in the order
// they are committed, not encoded, so a buffer's first barrier on an image can
// only guess where the queue will have left it; the submit checks the guess.
class LayoutBook {
public:
    struct Page {
        Texture* texture = nullptr;
        // Alive until the submit reads it; null for a texture no shared_ptr owns.
        std::shared_ptr<Texture> keep;
        VkImageLayout expects = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImageLayout leaves = VK_IMAGE_LAYOUT_UNDEFINED;
    };

    // The texture's page, opened at the layout last recorded for it.
    // References stay valid only until the next call.
    Page& Of(Texture& texture);
    std::span<const Page> pages() const { return pages_; }
    void Clear();

private:
    void Rehash(std::size_t slots);

    std::vector<Page> pages_;
    // Open addressing: page index + 1, 0 for an empty slot.
    std::vector<std::uint32_t> slots_;
};

}

#endif
