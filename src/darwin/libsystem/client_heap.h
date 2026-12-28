// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>

namespace nightcap::darwin {

// free() as the client sees it: blocks from its own libmimalloc go back there.
void free_client_block(void* pointer);
// The client's mimalloc heap size, when it brought one.
bool client_heap(std::size_t* commit, std::size_t* peak_commit);

}
