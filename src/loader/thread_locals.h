// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/macho/image.h"
#include "segment_mapping.h"

namespace nightcap::loader::detail {

// Code reaches a thread-local through its __thread_vars descriptor {thunk,
// key, offset}, calling the thunk with it in %rdi. Each image gets a block per
// thread, copied from its __thread_data/__thread_bss template on first use.
class ThreadLocals {
public:
    ThreadLocals();
    ThreadLocals(const ThreadLocals&) = delete;
    ThreadLocals& operator=(const ThreadLocals&) = delete;
    ~ThreadLocals();

    // Points the image's descriptors at Nightcap's thunk. Call after binding,
    // which writes the placeholder _tlv_bootstrap into them.
    Result<void> register_image(const macho::Image& image, const SegmentMapping& mapping);
    // Images registered so far; truncate drops those after `count`, for a load that failed.
    std::size_t count() const { return templates_.size(); }
    void truncate(std::size_t count);

    struct Template;

private:
    std::vector<std::unique_ptr<Template>> templates_;
};

}
