// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/graphics/overlay_source.h"

#include <atomic>
#include <utility>

namespace nightcap::graphics {
namespace {

std::atomic<std::shared_ptr<OverlaySource>>& Slot() {
  static auto* slot = new std::atomic<std::shared_ptr<OverlaySource>>();
  return *slot;
}

}

void SetOverlaySource(std::shared_ptr<OverlaySource> source) { Slot().store(std::move(source)); }

std::shared_ptr<OverlaySource> CurrentOverlaySource() { return Slot().load(); }

}
