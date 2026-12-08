// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "upload_staging.h"

#include <algorithm>
#include <cstring>

namespace nightcap::metal {

Result<UploadStaging::Source> UploadStaging::Stage(const std::shared_ptr<Device>& device,
                                                   const std::shared_ptr<Buffer>& from, std::uint64_t offset,
                                                   std::uint64_t bytes, std::uint64_t alignment,
                                                   std::vector<std::shared_ptr<const void>>& keep) {
    if (from->on_gpu() || !from->CopyOut(bytes)) return Source{from->handle(), offset};
    std::uint64_t at = chunk_ == nullptr ? 0 : (used_ + alignment - 1) / alignment * alignment;
    if (chunk_ == nullptr || at + bytes > chunk_->length()) {
        NIGHTCAP_TRY(chunk, Buffer::CreateStaging(device, std::max(kChunk, bytes)));
        chunk_ = std::move(chunk);
        keep.push_back(chunk_);
        at = 0;
    }
    used_ = at + bytes;
    pending_.push_back({from, offset, bytes, chunk_, at});
    return Source{chunk_->handle(), at};
}

void UploadStaging::Fill() {
    for (const Pending& copy : pending_) {
        std::memcpy(static_cast<std::byte*>(copy.chunk->contents()) + copy.at,
                    static_cast<const std::byte*>(copy.from->contents()) + copy.offset, copy.bytes);
        copy.chunk->Flush(copy.at, copy.bytes);
    }
    pending_.clear();
    chunk_.reset();
    used_ = 0;
}

}
