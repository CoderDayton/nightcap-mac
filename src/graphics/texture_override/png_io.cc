// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "png_io.h"

#include <png.h>

#include <cstring>
#include <string>

namespace nightcap::graphics::texture {
namespace {

struct ImageGuard {
    png_image* image;
    ~ImageGuard() { png_image_free(image); }
};

std::string Why(const png_image& image) { return image.message[0] != '\0' ? image.message : "libpng failed"; }

}

Result<RgbaImage> ReadPng(const std::filesystem::path& path) {
    png_image image;
    std::memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    const ImageGuard guard{&image};
    if (png_image_begin_read_from_file(&image, path.c_str()) == 0) return fail(Why(image));
    if (image.width == 0 || image.height == 0) return fail("the PNG is empty");
    const std::size_t bytes = std::size_t{image.width} * image.height * 4;
    if (image.width > kMaxPngSide || image.height > kMaxPngSide || bytes > kMaxPngBytes) {
        return fail("the PNG is " + std::to_string(image.width) + "x" + std::to_string(image.height) +
                    ", over the limit of " + std::to_string(kMaxPngSide) + " per side and " +
                    std::to_string(kMaxPngBytes >> 20) + " MiB decoded");
    }
    image.format = PNG_FORMAT_RGBA;
    RgbaImage out{image.width, image.height, std::vector<std::uint8_t>(bytes)};
    if (png_image_finish_read(&image, nullptr, out.pixels.data(), 0, nullptr) == 0) return fail(Why(image));
    return out;
}

Result<void> WritePng(const std::filesystem::path& path, const RgbaImage& image) {
    if (image.width == 0 || image.height == 0 || image.pixels.size() != std::size_t{image.width} * image.height * 4) {
        return fail("the image has no pixels or the wrong number of them");
    }
    png_image header;
    std::memset(&header, 0, sizeof(header));
    header.version = PNG_IMAGE_VERSION;
    header.width = image.width;
    header.height = image.height;
    header.format = PNG_FORMAT_RGBA;
#ifdef PNG_IMAGE_FLAG_FAST
    header.flags = PNG_IMAGE_FLAG_FAST;
#endif
    const ImageGuard guard{&header};
    if (png_image_write_to_file(&header, path.c_str(), 0, image.pixels.data(), 0, nullptr) == 0)
        return fail(Why(header));
    return {};
}

}
