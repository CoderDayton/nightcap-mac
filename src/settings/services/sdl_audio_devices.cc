// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/sdl_audio_devices.h"

#include <SDL3/SDL.h>

#include <mutex>

namespace nightcap::settings {
namespace {

class SdlAudioDeviceSource final : public AudioDeviceSource {
public:
    ~SdlAudioDeviceSource() override {
        std::lock_guard lock(mutex_);
        if (started_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    Result<std::vector<std::string>> Names(DeviceKind kind) override {
        std::lock_guard lock(mutex_);
        if (!started_) {
            SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
            if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return fail(std::string("Cannot start audio: ") + SDL_GetError());
            started_ = true;
        }
        int count = 0;
        SDL_AudioDeviceID* ids =
            kind == DeviceKind::kInput ? SDL_GetAudioRecordingDevices(&count) : SDL_GetAudioPlaybackDevices(&count);
        if (ids == nullptr) return fail(std::string("Cannot list audio devices: ") + SDL_GetError());
        std::vector<std::string> names;
        for (int i = 0; i < count; ++i) {
            const char* name = SDL_GetAudioDeviceName(ids[i]);
            names.emplace_back(name == nullptr ? "" : name);
        }
        SDL_free(ids);
        return names;
    }

private:
    std::mutex mutex_;
    bool started_ = false;
};

}

std::unique_ptr<AudioDeviceSource> MakeSdlAudioDeviceSource() { return std::make_unique<SdlAudioDeviceSource>(); }

}
