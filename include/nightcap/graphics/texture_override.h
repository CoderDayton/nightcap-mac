// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_GRAPHICS_TEXTURE_OVERRIDE_H_
#define NIGHTCAP_GRAPHICS_TEXTURE_OVERRIDE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nightcap::graphics {

// Tightly packed RGBA8 pixels, row-major, top row first.
struct RgbaImage {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> pixels;
};

// FNV-1a over the bytes; the texture identity used for dump and override
// file names.
std::uint64_t HashBytes(const std::uint8_t* data, std::size_t size);
// 16 lowercase hex digits.
std::string HashName(std::uint64_t hash);

bool ReadPngRgba(const std::string& path, RgbaImage* image);
bool WritePngRgba(const std::string& path, const RgbaImage& image);

// Writes width x height RGBA8 pixels to destination, each destination pixel
// the average of the source box it covers. Growing repeats source pixels.
void ResampleRgba(const RgbaImage& source, std::uint32_t width,
                  std::uint32_t height, std::uint8_t* destination);
void ResampleRgba(const std::uint8_t* source, std::uint32_t source_width,
                  std::uint32_t source_height, std::uint32_t width,
                  std::uint32_t height, std::uint8_t* destination);
void ResampleRgba(const std::uint8_t* source, std::uint32_t source_width,
                  std::uint32_t source_height, std::size_t source_stride_bytes,
                  std::uint32_t width, std::uint32_t height,
                  std::uint8_t* destination);

// Grows a texture with a sharpened bicubic filter in premultiplied alpha. The
// sharpening is clamped to the 2x2 source texels around each output texel so
// it cannot ring, and texels whose 3x3 neighbourhood holds just two flat
// colours stay nearest-neighbour so hard edges stay hard. width and height
// must each be at least the source's.
void UpscaleRgba(const std::uint8_t* source, std::uint32_t source_width,
                 std::uint32_t source_height, std::size_t source_stride_bytes,
                 std::uint32_t width, std::uint32_t height,
                 std::uint8_t* destination);

inline constexpr std::uint32_t kOverrideUpscaleMaxExtent = 64;

class TextureOverrides {
 public:
  TextureOverrides(std::string override_dir, std::string dump_dir);

  bool enabled() const { return !override_dir_.empty() || !dump_dir_.empty(); }
  bool overriding() const { return !override_dir_.empty(); }
  bool dumping() const { return !dump_dir_.empty(); }
  bool MayReplace(std::uint32_t width, std::uint32_t height) const;
  // How much larger than a texture of this size its override PNGs are: the
  // smaller axis's ratio rounded down to a power of two, 1 to 8. 1 when no
  // override is sized for it.
  std::uint32_t UpscaleFor(std::uint32_t width, std::uint32_t height) const;
  bool upscales() const { return !upscales_.empty(); }

  // Null when no override file exists; lookups are cached either way.
  std::shared_ptr<const RgbaImage> Lookup(std::uint64_t hash);
  void Dump(std::uint64_t hash, std::uint32_t width, std::uint32_t height,
            const std::uint8_t* rgba);

 private:
  std::string override_dir_;
  std::string dump_dir_;
  std::unordered_map<std::uint64_t, std::string> files_;
  std::unordered_set<std::uint64_t> sizes_;
  std::unordered_map<std::uint64_t, std::uint32_t> upscales_;
  std::mutex mutex_;
  std::unordered_map<std::uint64_t, std::shared_ptr<const RgbaImage>> cache_;
  std::unordered_set<std::uint64_t> dumped_;
};

enum class TexelLayout { kRgba8, kBgra8, kBc1, kBc2, kBc3 };

bool IsBlockCompressed(TexelLayout layout);
std::size_t RowBytes(TexelLayout layout, std::uint32_t width);
std::uint32_t Rows(TexelLayout layout, std::uint32_t height);
bool DecodeBlocks(TexelLayout layout, const std::uint8_t* blocks, std::size_t pitch,
                  std::uint32_t width, std::uint32_t height, std::uint8_t* rgba);

struct OverrideTexture {
  TexelLayout layout = TexelLayout::kRgba8;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t scale = 1;
  std::mutex lock;
  bool converted = false;
  std::shared_ptr<const RgbaImage> replacement;
};

struct LevelRegion {
  std::uint32_t level = 0;
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
};

bool IsWholeLevelZero(const OverrideTexture& texture, const LevelRegion& region);
std::shared_ptr<const RgbaImage> MatchLevelZero(TextureOverrides& overrides, OverrideTexture& texture,
                                                const std::uint8_t* bytes, std::size_t pitch);
bool PrepareUpload(OverrideTexture& texture, const LevelRegion& region, const std::uint8_t* bytes, std::size_t pitch,
                   std::vector<std::uint8_t>* out);

}

#endif
