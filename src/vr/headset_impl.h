// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_VR_HEADSET_IMPL_H_
#define NIGHTCAP_SRC_VR_HEADSET_IMPL_H_

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "api.h"
#include "nightcap/vr/bindings.h"
#include "nightcap/vr/headset.h"

namespace nightcap::vr {

struct Swapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    std::vector<VkImage> images;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::uint32_t acquired = UINT32_MAX;
    bool copy = true;
};

struct Headset::Impl {
    Api api;
    Options options;
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    std::string runtime_name;
    bool steamvr = false;
    bool hand_interaction = false;
    std::array<XrViewConfigurationView, 2> views{};

    std::mutex* queue_lock = nullptr;
    XrSession session = XR_NULL_HANDLE;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    bool running = false;
    bool lost = false;
    bool stage = false;
    XrSpace base = XR_NULL_HANDLE;
    XrSpace view = XR_NULL_HANDLE;
    std::array<XrSpace, 2> aim{}, grip{};
    std::array<XrPath, 2> hands{};
    XrActionSet action_set = XR_NULL_HANDLE;
    std::array<XrAction, kActionCount> actions{};

    std::mutex lock;
    bool waited = false;
    bool began = false;
    // The commit that began the frame; only its submit ends it.
    std::thread::id began_by;
    bool recorded = false;
    bool first_fill = true;
    XrFrameState frame{};
    Transform head;
    float half_ipd = 0.032F;
    StereoFov fov;
    Transform origin;
    // Set when a session starts; the first tracked head pose becomes the origin.
    bool center_pending = true;
    std::uint64_t last_wait_ns = 0;
    std::array<Swapchain, 2> swapchains;
    bool swapchains_failed = false;

    ~Impl();
    bool Check(XrResult result, const char* call, std::string* why = nullptr) const;
    void PollEvents();
    bool CreateActions(std::string* why);
    void ReadInput(FrameInput& in);
    bool EnsureSwapchains(const EyeImage (&eyes)[2]);
    void DestroySwapchains();
    void EndFrame(bool show);
};

}

#endif
