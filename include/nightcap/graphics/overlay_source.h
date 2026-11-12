// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_GRAPHICS_OVERLAY_SOURCE_H_
#define NIGHTCAP_GRAPHICS_OVERLAY_SOURCE_H_

#include <cstdint>
#include <memory>
#include <vector>

namespace nightcap::graphics {

struct OverlayImage {
  std::uint64_t revision = 0;
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgba;
};

class OverlaySource {
 public:
  virtual ~OverlaySource() = default;
  virtual void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) = 0;
  virtual bool Visible() const = 0;
  virtual bool Take(std::uint64_t have, OverlayImage* image) = 0;
};

void SetOverlaySource(std::shared_ptr<OverlaySource> source);
std::shared_ptr<OverlaySource> CurrentOverlaySource();

}

#endif
