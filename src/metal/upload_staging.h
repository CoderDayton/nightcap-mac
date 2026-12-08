// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_UPLOAD_STAGING_H_
#define NIGHTCAP_METAL_UPLOAD_STAGING_H_

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {

// The client stages uploads in fresh shared buffers, often a whole texture's
// worth for a few slices. A host-backed buffer the GPU has not taken gives
// only the bytes a copy reads, taken when the commands are committed: Metal
// lets the client write the buffer until then.
class UploadStaging {
public:
    struct Source {
        VkBuffer buffer = VK_NULL_HANDLE;
        std::uint64_t offset = 0;
    };

    // Where a copy reads `bytes` of `from` at `offset`. Staging memory goes into `keep`.
    Result<Source> Stage(const std::shared_ptr<Device>& device, const std::shared_ptr<Buffer>& from,
                         std::uint64_t offset, std::uint64_t bytes, std::uint64_t alignment,
                         std::vector<std::shared_ptr<const void>>& keep);
    // Before the commands are submitted.
    void Fill();

private:
    static constexpr std::uint64_t kChunk = std::uint64_t{1} << 20;

    struct Pending {
        std::shared_ptr<Buffer> from;
        std::uint64_t offset = 0;
        std::uint64_t bytes = 0;
        std::shared_ptr<Buffer> chunk;
        std::uint64_t at = 0;
    };
    std::vector<Pending> pending_;
    std::shared_ptr<Buffer> chunk_;
    std::uint64_t used_ = 0;
};

}

#endif
