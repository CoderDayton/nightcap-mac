// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_MEMORY_REPORT_H_
#define NIGHTCAP_DARWIN_MEMORY_REPORT_H_

#include <cstddef>

namespace nightcap::darwin {

void StartMemoryReport(unsigned seconds);

// While the report runs, names a client mapping by its Darwin VM tag, so
// the report can tell the client's memory from ours and the driver's.
void LabelClientMapping(void* address, std::size_t length, int tag);

}

#endif
