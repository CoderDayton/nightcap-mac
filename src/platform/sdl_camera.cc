// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL_camera.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <mutex>
#include <thread>

#include "nightcap/platform/camera.h"

namespace nightcap::platform {
namespace {

bool camera_subsystem() {
    static std::once_flag once;
    static bool ready = false;
    std::call_once(once, [] { ready = SDL_InitSubSystem(SDL_INIT_CAMERA); });
    return ready;
}

// SDL's camera ids change on replug, so a device is named by its SDL name plus its place among same-named ones.
std::vector<std::pair<SDL_CameraID, std::string>> named_cameras() {
    std::vector<std::pair<SDL_CameraID, std::string>> result;
    if (!camera_subsystem()) return result;
    int count = 0;
    SDL_CameraID* ids = SDL_GetCameras(&count);
    for (int i = 0; ids != nullptr && i < count; ++i) {
        const char* name = SDL_GetCameraName(ids[i]);
        std::string id = std::string("sdl:") + (name != nullptr ? name : "camera");
        const auto same = std::count_if(result.begin(), result.end(),
                                        [&](const auto& entry) { return entry.second.rfind(id, 0) == 0; });
        if (same > 0) id += "#" + std::to_string(same);
        result.emplace_back(ids[i], std::move(id));
    }
    SDL_free(ids);
    return result;
}

class SdlCameraStream final : public CameraStream {
public:
    explicit SdlCameraStream(SDL_Camera* camera) : camera_(camera) {}
    ~SdlCameraStream() override { SDL_CloseCamera(camera_); }

    bool next(std::chrono::milliseconds wait, const std::function<void(const CameraFrame&)>& use) override {
        const auto deadline = std::chrono::steady_clock::now() + wait;
        for (;;) {
            Uint64 timestamp = 0;
            if (SDL_Surface* surface = SDL_AcquireCameraFrame(camera_, &timestamp)) {
                const bool converted = convert(*surface);
                const int width = surface->w, height = surface->h;
                SDL_ReleaseCameraFrame(camera_, surface);
                if (!converted) return false;
                const int stride = (width + 1) & ~1;
                use(CameraFrame{
                    width, height, pixels_.data(), stride,
                    pixels_.data() + static_cast<std::size_t>(stride) * static_cast<std::size_t>(height), stride,
                    timestamp});
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

private:
    // Whatever the device produces (YUY2, MJPG decoded by SDL, RGB) becomes NV12 with an even row length.
    bool convert(const SDL_Surface& surface) {
        const auto stride = static_cast<std::size_t>((surface.w + 1) & ~1);
        const auto rows = static_cast<std::size_t>(surface.h) + static_cast<std::size_t>((surface.h + 1) / 2);
        pixels_.resize(stride * rows);
        return SDL_ConvertPixelsAndColorspace(
            surface.w, surface.h, surface.format, SDL_GetSurfaceColorspace(const_cast<SDL_Surface*>(&surface)),
            SDL_GetSurfaceProperties(const_cast<SDL_Surface*>(&surface)), surface.pixels, surface.pitch,
            SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_BT601_LIMITED, 0, pixels_.data(), static_cast<int>(stride));
    }

    SDL_Camera* camera_;
    std::vector<std::uint8_t> pixels_;
};

class SdlCameraSource final : public CameraSource {
public:
    std::vector<CameraInfo> list() override {
        std::vector<CameraInfo> cameras;
        for (const auto& [sdl_id, id] : named_cameras()) {
            CameraInfo info;
            info.id = id;
            const char* name = SDL_GetCameraName(sdl_id);
            info.name = name != nullptr ? name : "Camera";
            int count = 0;
            SDL_CameraSpec** specs = SDL_GetCameraSupportedFormats(sdl_id, &count);
            for (int i = 0; specs != nullptr && i < count; ++i) {
                if (specs[i]->width <= 0 || specs[i]->height <= 0 || specs[i]->framerate_numerator <= 0 ||
                    specs[i]->framerate_denominator <= 0)
                    continue;
                info.modes.push_back(
                    {specs[i]->width, specs[i]->height, specs[i]->framerate_numerator,
                     specs[i]->framerate_denominator});
            }
            SDL_free(specs);
            cameras.push_back(std::move(info));
        }
        return cameras;
    }

    std::unique_ptr<CameraStream> open(const std::string& id, const CameraMode& mode, std::string* error) override {
        const auto fail = [&](std::string text) {
            if (error != nullptr) *error = std::move(text);
            return nullptr;
        };
        for (const auto& [sdl_id, name] : named_cameras()) {
            if (name != id) continue;
            SDL_CameraSpec spec{};
            spec.format = SDL_PIXELFORMAT_NV12;
            spec.colorspace = SDL_COLORSPACE_BT601_LIMITED;
            spec.width = mode.width;
            spec.height = mode.height;
            spec.framerate_numerator = mode.fps_numerator;
            spec.framerate_denominator = mode.fps_denominator;
            SDL_Camera* camera = SDL_OpenCamera(sdl_id, mode.width > 0 ? &spec : nullptr);
            if (camera == nullptr) return fail(std::string("SDL_OpenCamera: ") + SDL_GetError());
            // A desktop portal may still be asking the user; frames start once it says yes.
            const Uint64 deadline = SDL_GetTicks() + 30000;
            int state = 0;
            while ((state = SDL_GetCameraPermissionState(camera)) == 0 && SDL_GetTicks() < deadline) SDL_Delay(20);
            if (state <= 0) {
                SDL_CloseCamera(camera);
                return fail(state < 0 ? "the desktop denied camera access"
                                      : "the desktop did not answer the camera request");
            }
            return std::make_unique<SdlCameraStream>(camera);
        }
        return fail("no such camera: " + id);
    }
};

}  // namespace

std::unique_ptr<CameraSource> make_sdl_camera_source() { return std::make_unique<SdlCameraSource>(); }

}  // namespace nightcap::platform
