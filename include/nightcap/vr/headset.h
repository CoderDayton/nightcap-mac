// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_VR_HEADSET_H_
#define NIGHTCAP_VR_HEADSET_H_

#include <vulkan/vulkan.h>

#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/vr/device_state.h"

namespace nightcap::vr {

struct Options {
    std::string runtime = "auto";
    int render_scale = 100;
    int frame_rate_cap = 0;
    bool grip_pose = false;
    int hand_pitch = 0;
    int world_scale = 100;
    std::optional<bool> srgb;
};

struct EyeImage {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
};

// One OpenXR headset. Update runs on the client's frame; Record and
// Submitted on the commit that presents it, which may be another thread.
class Headset final {
public:
    // Null when there is no runtime or no headset; `why` says which.
    static std::unique_ptr<Headset> Open(const Options& options, std::string* why);
    // PrepareLoader calls setenv, which races any other thread; only OpenPrepared may run off the main thread.
    static bool PrepareLoader(const Options& options, std::string* why);
    static std::unique_ptr<Headset> OpenPrepared(const Options& options, std::string* why);
    ~Headset();

    Headset(const Headset&) = delete;
    Headset& operator=(const Headset&) = delete;

    // The runtime must create the Vulkan instance and device it renders with.
    graphics::VulkanCreateHooks VulkanHooks();
    bool Start(VkInstance instance, VkPhysicalDevice physical, VkDevice device, std::uint32_t queue_family,
               std::mutex* queue_lock, std::string* why);

    const std::string& runtime_name() const;
    VkExtent2D eye_size() const;
    bool Active();

    void Update(ClientState& state);
    void Haptic(int hand, float amplitude);
    void Recenter();
    // Takes the frame rate cap, hand pose, hand pitch and world scale on the next frame.
    void Tune(const Options& options);

    // False when this frame shows nothing; Submitted still ends it.
    bool Record(VkCommandBuffer commands, const EyeImage (&eyes)[2]);
    void Submitted(bool ok);

    struct Impl;

private:
    explicit Headset(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}

#endif
