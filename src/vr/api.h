// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_VR_API_H_
#define NIGHTCAP_SRC_VR_API_H_

#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <string>

namespace nightcap::vr {

template <class T>
T Xr(XrStructureType type) {
    T value{};
    value.type = type;
    return value;
}

template <class T>
T Vk(VkStructureType type) {
    T value{};
    value.sType = type;
    return value;
}

#define NIGHTCAP_XR_GLOBAL(X)                 \
    X(xrEnumerateInstanceExtensionProperties) \
    X(xrCreateInstance)

#define NIGHTCAP_XR_INSTANCE(X)            \
    X(xrDestroyInstance)                   \
    X(xrResultToString)                    \
    X(xrGetInstanceProperties)             \
    X(xrGetSystem)                         \
    X(xrGetSystemProperties)               \
    X(xrEnumerateViewConfigurationViews)   \
    X(xrGetVulkanGraphicsRequirements2KHR) \
    X(xrCreateVulkanInstanceKHR)           \
    X(xrCreateVulkanDeviceKHR)             \
    X(xrGetVulkanGraphicsDevice2KHR)       \
    X(xrCreateSession)                     \
    X(xrDestroySession)                    \
    X(xrBeginSession)                      \
    X(xrEndSession)                        \
    X(xrPollEvent)                         \
    X(xrEnumerateReferenceSpaces)          \
    X(xrCreateReferenceSpace)              \
    X(xrCreateActionSpace)                 \
    X(xrDestroySpace)                      \
    X(xrLocateSpace)                       \
    X(xrLocateViews)                       \
    X(xrWaitFrame)                         \
    X(xrBeginFrame)                        \
    X(xrEndFrame)                          \
    X(xrEnumerateSwapchainFormats)         \
    X(xrCreateSwapchain)                   \
    X(xrDestroySwapchain)                  \
    X(xrEnumerateSwapchainImages)          \
    X(xrAcquireSwapchainImage)             \
    X(xrWaitSwapchainImage)                \
    X(xrReleaseSwapchainImage)             \
    X(xrStringToPath)                      \
    X(xrCreateActionSet)                   \
    X(xrDestroyActionSet)                  \
    X(xrCreateAction)                      \
    X(xrSuggestInteractionProfileBindings) \
    X(xrAttachSessionActionSets)           \
    X(xrSyncActions)                       \
    X(xrGetActionStateFloat)               \
    X(xrGetActionStateBoolean)             \
    X(xrGetActionStateVector2f)            \
    X(xrGetActionStatePose)                \
    X(xrApplyHapticFeedback)

// OpenXR's entry points. The loader is opened at run time, so a build with
// VR still starts on a system without it.
struct Api {
    PFN_xrGetInstanceProcAddr xrGetInstanceProcAddr = nullptr;
#define NIGHTCAP_XR_FIELD(name) PFN_##name name = nullptr;
    NIGHTCAP_XR_GLOBAL(NIGHTCAP_XR_FIELD)
    NIGHTCAP_XR_INSTANCE(NIGHTCAP_XR_FIELD)
#undef NIGHTCAP_XR_FIELD

    // Opens libopenxr_loader. Empty on success, else why not.
    std::string Open();
    std::string LoadInstance(XrInstance instance);
    std::string Describe(XrInstance instance, XrResult result) const;
};

}

#endif
