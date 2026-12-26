// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_UNIFORM_BLOCKS_H_
#define NIGHTCAP_SRC_AIR_UNIFORM_BLOCKS_H_

#include "module.h"
#include "nightcap/air/translate.h"

namespace nightcap::air {

// Marks the arguments of `entry` to read as uniform buffers: read-only blocks of a known size that fit,
// the most read first.
void ChooseUniformBlocks(Module::Entry& entry, const UniformLimits& limits);

}

#endif
