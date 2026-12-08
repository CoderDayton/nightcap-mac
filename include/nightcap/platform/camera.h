// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nightcap::platform {

struct CameraMode {
    int width = 0, height = 0;
    int fps_numerator = 30, fps_denominator = 1;
};

struct CameraInfo {
    std::string id;  // stable while the device stays attached
    std::string name;
    std::vector<CameraMode> modes;
};

// Limited-range NV12: a luma plane, then a plane of interleaved Cb and Cr at half size.
struct CameraFrame {
    int width = 0, height = 0;
    const std::uint8_t* luma = nullptr;
    int luma_stride = 0;
    const std::uint8_t* chroma = nullptr;
    int chroma_stride = 0;
    std::uint64_t timestamp_ns = 0;
};

class CameraStream {
public:
    virtual ~CameraStream() = default;
    // Waits up to `wait` for a frame and hands it to `use`; the frame's memory is valid only inside the call.
    // Returns false when no frame came.
    virtual bool next(std::chrono::milliseconds wait, const std::function<void(const CameraFrame&)>& use) = 0;
};

class CameraSource {
public:
    virtual ~CameraSource() = default;
    virtual std::vector<CameraInfo> list() = 0;
    // The stream runs in the nearest mode the device has. nullptr with `error` set when it cannot open.
    virtual std::unique_ptr<CameraStream> open(const std::string& id, const CameraMode& mode, std::string* error) = 0;
};

std::unique_ptr<CameraSource> make_sdl_camera_source();

}  // namespace nightcap::platform
