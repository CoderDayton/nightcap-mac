// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>
#include <utility>

#include "headset_impl.h"
#include "nightcap/vr/runtime_choice.h"

namespace nightcap::vr {
namespace {

constexpr XrViewConfigurationType kStereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
// What Roblox's VR height scaling expects when the runtime has no floor.
constexpr float kStandingEyeHeight = 1.6F;

std::uint64_t NowNs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1'000'000'000ULL + static_cast<std::uint64_t>(now.tv_nsec);
}

Transform FromXr(const XrPosef& pose) {
    return {
        {pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w},
        {pose.position.x, pose.position.y, pose.position.z}};
}

Fov FromXr(const XrFovf& fov) { return {fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown}; }

bool IsTracked(XrSpaceLocationFlags flags) {
    constexpr XrSpaceLocationFlags kBoth =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    return (flags & kBoth) == kBoth;
}

const char* Getenv(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != 0 ? value : nullptr;
}

}

Headset::Headset(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Headset::~Headset() = default;

bool Headset::Impl::Check(XrResult result, const char* call, std::string* why) const {
    if (XR_SUCCEEDED(result)) return true;
    const std::string text = std::string(call) + " failed: " + api.Describe(instance, result);
    if (why != nullptr) {
        *why = text;
    } else {
        std::fprintf(stderr, "[vr] %s\n", text.c_str());
    }
    return false;
}

Headset::Impl::~Impl() {
    DestroySwapchains();
    for (XrSpace space : {aim[0], aim[1], grip[0], grip[1], view, base}) {
        if (space != XR_NULL_HANDLE) api.xrDestroySpace(space);
    }
    if (action_set != XR_NULL_HANDLE) api.xrDestroyActionSet(action_set);
    if (session != XR_NULL_HANDLE) {
        if (running) api.xrEndSession(session);
        api.xrDestroySession(session);
    }
    if (instance != XR_NULL_HANDLE) api.xrDestroyInstance(instance);
}

std::unique_ptr<Headset> Headset::Open(const Options& options, std::string* why) {
    return PrepareLoader(options, why) ? OpenPrepared(options, why) : nullptr;
}

bool Headset::PrepareLoader(const Options& options, std::string* why) {
    const char* home = Getenv("HOME");
    const char* data_home = Getenv("XDG_DATA_HOME");
    const RuntimeChoice choice =
        ChooseRuntime(options.runtime,
                      Getenv("XR_RUNTIME_JSON") != nullptr ? std::optional<std::string_view>(Getenv("XR_RUNTIME_JSON"))
                                                           : std::nullopt,
                      home != nullptr ? home : "", data_home != nullptr ? data_home : "",
                      [](const std::filesystem::path& path) { return std::filesystem::is_regular_file(path); });
    if (!choice.error.empty()) {
        *why = choice.error;
        return false;
    }
    if (!choice.manifest.empty()) setenv("XR_RUNTIME_JSON", choice.manifest.c_str(), 1);
    // The loader looks for active_runtime.json in XDG_CONFIG_HOME, which a
    // Flatpak points at its own folder; the host's comes next.
    if (Getenv("FLATPAK_ID") != nullptr && home != nullptr) {
        const char* dirs = Getenv("XDG_CONFIG_DIRS");
        const std::string joined =
            std::string(home) + "/.config" + (dirs != nullptr ? ":" + std::string(dirs) : ":/etc/xdg");
        setenv("XDG_CONFIG_DIRS", joined.c_str(), 1);
    }
    return true;
}

std::unique_ptr<Headset> Headset::OpenPrepared(const Options& options, std::string* why) {
    auto impl = std::make_unique<Impl>();
    impl->options = options;
    Api& api = impl->api;
    if (*why = api.Open(); !why->empty()) return nullptr;

    std::uint32_t count = 0;
    if (!impl->Check(api.xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr),
                     "xrEnumerateInstanceExtensionProperties", why)) {
        return nullptr;
    }
    std::vector<XrExtensionProperties> available(count, Xr<XrExtensionProperties>(XR_TYPE_EXTENSION_PROPERTIES));
    api.xrEnumerateInstanceExtensionProperties(nullptr, count, &count, available.data());
    const auto has = [&](const char* name) {
        return std::ranges::any_of(
            available, [name](const XrExtensionProperties& p) { return std::strcmp(p.extensionName, name) == 0; });
    };
    if (!has(XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) {
        *why = "the OpenXR runtime has no Vulkan support (XR_KHR_vulkan_enable2)";
        return nullptr;
    }
    std::vector<const char*> extensions = {XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
    impl->hand_interaction = has("XR_EXT_hand_interaction");
    if (impl->hand_interaction) extensions.push_back("XR_EXT_hand_interaction");

    auto create = Xr<XrInstanceCreateInfo>(XR_TYPE_INSTANCE_CREATE_INFO);
    std::strncpy(create.applicationInfo.applicationName, "Nightcap", XR_MAX_APPLICATION_NAME_SIZE - 1);
    std::strncpy(create.applicationInfo.engineName, "Nightcap", XR_MAX_ENGINE_NAME_SIZE - 1);
    create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    create.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create.enabledExtensionNames = extensions.data();
    if (!impl->Check(api.xrCreateInstance(&create, &impl->instance), "xrCreateInstance", why)) return nullptr;
    if (*why = api.LoadInstance(impl->instance); !why->empty()) return nullptr;

    auto properties = Xr<XrInstanceProperties>(XR_TYPE_INSTANCE_PROPERTIES);
    if (XR_SUCCEEDED(api.xrGetInstanceProperties(impl->instance, &properties)))
        impl->runtime_name = properties.runtimeName;
    impl->steamvr = impl->runtime_name.find("SteamVR") != std::string::npos;

    auto system = Xr<XrSystemGetInfo>(XR_TYPE_SYSTEM_GET_INFO);
    system.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (const XrResult result = api.xrGetSystem(impl->instance, &system, &impl->system); result != XR_SUCCESS) {
        *why = result == XR_ERROR_FORM_FACTOR_UNAVAILABLE
                   ? impl->runtime_name + " reports no headset"
                   : "xrGetSystem failed: " + api.Describe(impl->instance, result);
        return nullptr;
    }
    count = 2;
    for (XrViewConfigurationView& view : impl->views)
        view = Xr<XrViewConfigurationView>(XR_TYPE_VIEW_CONFIGURATION_VIEW);
    if (!impl->Check(
            api.xrEnumerateViewConfigurationViews(impl->instance, impl->system, kStereo, 2, &count, impl->views.data()),
            "xrEnumerateViewConfigurationViews", why)) {
        return nullptr;
    }
    auto requirements = Xr<XrGraphicsRequirementsVulkan2KHR>(XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR);
    if (!impl->Check(api.xrGetVulkanGraphicsRequirements2KHR(impl->instance, impl->system, &requirements),
                     "xrGetVulkanGraphicsRequirements2KHR", why)) {
        return nullptr;
    }
    std::fprintf(stderr, "[vr] %s, eyes %ux%u recommended\n", impl->runtime_name.c_str(),
                 impl->views[0].recommendedImageRectWidth, impl->views[0].recommendedImageRectHeight);
    return std::unique_ptr<Headset>(new Headset(std::move(impl)));
}

graphics::VulkanCreateHooks Headset::VulkanHooks() {
    Impl* impl = impl_.get();
    graphics::VulkanCreateHooks hooks;
    hooks.create_instance = [impl](const VkInstanceCreateInfo& info, VkInstance* out) {
        auto create = Xr<XrVulkanInstanceCreateInfoKHR>(XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR);
        create.systemId = impl->system;
        create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
        create.vulkanCreateInfo = &info;
        VkResult result = VK_SUCCESS;
        if (!impl->Check(impl->api.xrCreateVulkanInstanceKHR(impl->instance, &create, out, &result),
                         "xrCreateVulkanInstanceKHR")) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        return result;
    };
    hooks.pick_device = [impl](VkInstance instance) {
        auto get = Xr<XrVulkanGraphicsDeviceGetInfoKHR>(XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR);
        get.systemId = impl->system;
        get.vulkanInstance = instance;
        VkPhysicalDevice device = VK_NULL_HANDLE;
        impl->Check(impl->api.xrGetVulkanGraphicsDevice2KHR(impl->instance, &get, &device),
                    "xrGetVulkanGraphicsDevice2KHR");
        return device;
    };
    hooks.create_device = [impl](VkPhysicalDevice physical, const VkDeviceCreateInfo& info, VkDevice* out) {
        auto create = Xr<XrVulkanDeviceCreateInfoKHR>(XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR);
        create.systemId = impl->system;
        create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
        create.vulkanPhysicalDevice = physical;
        create.vulkanCreateInfo = &info;
        VkResult result = VK_SUCCESS;
        if (!impl->Check(impl->api.xrCreateVulkanDeviceKHR(impl->instance, &create, out, &result),
                         "xrCreateVulkanDeviceKHR")) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        return result;
    };
    return hooks;
}

bool Headset::Start(VkInstance instance, VkPhysicalDevice physical, VkDevice device, std::uint32_t queue_family,
                    std::mutex* queue_lock, std::string* why) {
    Impl& impl = *impl_;
    const Api& api = impl.api;
    impl.queue_lock = queue_lock;
    auto binding = Xr<XrGraphicsBindingVulkan2KHR>(XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR);
    binding.instance = instance;
    binding.physicalDevice = physical;
    binding.device = device;
    binding.queueFamilyIndex = queue_family;
    binding.queueIndex = 0;
    auto create = Xr<XrSessionCreateInfo>(XR_TYPE_SESSION_CREATE_INFO);
    create.next = &binding;
    create.systemId = impl.system;
    if (!impl.Check(api.xrCreateSession(impl.instance, &create, &impl.session), "xrCreateSession", why)) return false;

    std::uint32_t count = 0;
    api.xrEnumerateReferenceSpaces(impl.session, 0, &count, nullptr);
    std::vector<XrReferenceSpaceType> spaces(count);
    api.xrEnumerateReferenceSpaces(impl.session, count, &count, spaces.data());
    impl.stage = std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_STAGE) != spaces.end();
    auto space = Xr<XrReferenceSpaceCreateInfo>(XR_TYPE_REFERENCE_SPACE_CREATE_INFO);
    space.poseInReferenceSpace.orientation.w = 1;
    space.referenceSpaceType = impl.stage ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
    if (!impl.Check(api.xrCreateReferenceSpace(impl.session, &space, &impl.base), "xrCreateReferenceSpace", why))
        return false;
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!impl.Check(api.xrCreateReferenceSpace(impl.session, &space, &impl.view), "xrCreateReferenceSpace", why))
        return false;
    if (!impl.CreateActions(why)) return false;
    std::fprintf(stderr, "[vr] session created, %s space\n", impl.stage ? "stage" : "local");
    return true;
}

bool Headset::Impl::CreateActions(std::string* why) {
    api.xrStringToPath(instance, "/user/hand/left", &hands[0]);
    api.xrStringToPath(instance, "/user/hand/right", &hands[1]);
    auto set = Xr<XrActionSetCreateInfo>(XR_TYPE_ACTION_SET_CREATE_INFO);
    std::strcpy(set.actionSetName, "nightcap");
    std::strcpy(set.localizedActionSetName, "Roblox");
    if (!Check(api.xrCreateActionSet(instance, &set, &action_set), "xrCreateActionSet", why)) return false;

    struct Spec {
        const char* name;
        const char* label;
        XrActionType type;
    };
    constexpr Spec kSpecs[kActionCount] = {
        {"trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT},
        {"grip", "Grip", XR_ACTION_TYPE_FLOAT_INPUT},
        {"stick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT},
        {"stick_click", "Thumbstick click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"primary", "A or X", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"secondary", "B or Y", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"aim_pose", "Aim", XR_ACTION_TYPE_POSE_INPUT},
        {"grip_pose", "Grip pose", XR_ACTION_TYPE_POSE_INPUT},
        {"haptic", "Vibration", XR_ACTION_TYPE_VIBRATION_OUTPUT},
    };
    for (std::size_t i = 0; i < kActionCount; ++i) {
        auto action = Xr<XrActionCreateInfo>(XR_TYPE_ACTION_CREATE_INFO);
        std::strcpy(action.actionName, kSpecs[i].name);
        std::strcpy(action.localizedActionName, kSpecs[i].label);
        action.actionType = kSpecs[i].type;
        action.countSubactionPaths = 2;
        action.subactionPaths = hands.data();
        if (!Check(api.xrCreateAction(action_set, &action, &actions[i]), "xrCreateAction", why)) return false;
    }

    for (const Profile& profile : Profiles()) {
        if (!profile.extension.empty() && !hand_interaction) continue;
        std::vector<XrActionSuggestedBinding> suggested;
        for (const Binding& binding : profile.bindings) {
            for (int side = 0; side < 2; ++side) {
                if ((binding.hands & (side == 0 ? kLeft : kRight)) == 0) continue;
                const std::string path =
                    std::string(side == 0 ? "/user/hand/left/" : "/user/hand/right/") + std::string(binding.component);
                XrPath xr_path = XR_NULL_PATH;
                if (XR_FAILED(api.xrStringToPath(instance, path.c_str(), &xr_path))) continue;
                suggested.push_back({actions[static_cast<std::size_t>(binding.action)], xr_path});
            }
        }
        XrPath profile_path = XR_NULL_PATH;
        api.xrStringToPath(instance, std::string(profile.path).c_str(), &profile_path);
        auto suggestion = Xr<XrInteractionProfileSuggestedBinding>(XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING);
        suggestion.interactionProfile = profile_path;
        suggestion.countSuggestedBindings = static_cast<std::uint32_t>(suggested.size());
        suggestion.suggestedBindings = suggested.data();
        if (const XrResult result = api.xrSuggestInteractionProfileBindings(instance, &suggestion); XR_FAILED(result)) {
            std::fprintf(stderr, "[vr] %.*s bindings refused: %s\n", static_cast<int>(profile.path.size()),
                         profile.path.data(), api.Describe(instance, result).c_str());
        }
    }
    auto attach = Xr<XrSessionActionSetsAttachInfo>(XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO);
    attach.countActionSets = 1;
    attach.actionSets = &action_set;
    if (!Check(api.xrAttachSessionActionSets(session, &attach), "xrAttachSessionActionSets", why)) return false;

    for (std::size_t side = 0; side < 2; ++side) {
        auto space = Xr<XrActionSpaceCreateInfo>(XR_TYPE_ACTION_SPACE_CREATE_INFO);
        space.subactionPath = hands[side];
        space.poseInActionSpace.orientation.w = 1;
        space.action = actions[static_cast<std::size_t>(Action::kAimPose)];
        if (!Check(api.xrCreateActionSpace(session, &space, &aim[side]), "xrCreateActionSpace", why)) return false;
        space.action = actions[static_cast<std::size_t>(Action::kGripPose)];
        if (!Check(api.xrCreateActionSpace(session, &space, &grip[side]), "xrCreateActionSpace", why)) return false;
    }
    return true;
}

void Headset::Impl::PollEvents() {
    if (session == XR_NULL_HANDLE) return;
    auto event = Xr<XrEventDataBuffer>(XR_TYPE_EVENT_DATA_BUFFER);
    while (api.xrPollEvent(instance, &event) == XR_SUCCESS) {
        if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            lost = true;
        } else if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            state = reinterpret_cast<const XrEventDataSessionStateChanged&>(event).state;
            if (state == XR_SESSION_STATE_READY) {
                auto begin = Xr<XrSessionBeginInfo>(XR_TYPE_SESSION_BEGIN_INFO);
                begin.primaryViewConfigurationType = kStereo;
                running = Check(api.xrBeginSession(session, &begin), "xrBeginSession");
                first_fill = true;
                center_pending = true;
                if (running) std::fputs("[vr] headset session started\n", stderr);
            } else if (state == XR_SESSION_STATE_STOPPING) {
                Check(api.xrEndSession(session), "xrEndSession");
                running = false;
                waited = began = recorded = false;
                std::fputs("[vr] headset session stopped; back to the desktop\n", stderr);
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                running = false;
                lost = true;
            }
        }
        event = Xr<XrEventDataBuffer>(XR_TYPE_EVENT_DATA_BUFFER);
    }
}

bool Headset::Active() {
    const std::lock_guard guard(impl_->lock);
    impl_->PollEvents();
    return impl_->running && !impl_->lost;
}

const std::string& Headset::runtime_name() const { return impl_->runtime_name; }

VkExtent2D Headset::eye_size() const {
    const XrViewConfigurationView& view = impl_->views[0];
    const auto scaled = [&](std::uint32_t size, std::uint32_t most) {
        const auto value =
            static_cast<std::uint32_t>(std::lround(static_cast<double>(size) * impl_->options.render_scale / 100.0));
        return std::clamp<std::uint32_t>(value, 16, std::max<std::uint32_t>(most, 16));
    };
    return {
        scaled(view.recommendedImageRectWidth, view.maxImageRectWidth),
        scaled(view.recommendedImageRectHeight, view.maxImageRectHeight)};
}

void Headset::Impl::ReadInput(FrameInput& in) {
    for (std::size_t side = 0; side < 2; ++side) {
        HandInput& hand = in.input[side];
        auto get = Xr<XrActionStateGetInfo>(XR_TYPE_ACTION_STATE_GET_INFO);
        get.subactionPath = hands[side];
        const auto value = [&](Action action) {
            get.action = actions[static_cast<std::size_t>(action)];
            auto out = Xr<XrActionStateFloat>(XR_TYPE_ACTION_STATE_FLOAT);
            api.xrGetActionStateFloat(session, &get, &out);
            hand.active |= out.isActive == XR_TRUE;
            return out.isActive ? out.currentState : 0.0F;
        };
        const auto pressed = [&](Action action) {
            get.action = actions[static_cast<std::size_t>(action)];
            auto out = Xr<XrActionStateBoolean>(XR_TYPE_ACTION_STATE_BOOLEAN);
            api.xrGetActionStateBoolean(session, &get, &out);
            hand.active |= out.isActive == XR_TRUE;
            return out.isActive && out.currentState;
        };
        hand.trigger = value(Action::kTrigger);
        hand.grip = value(Action::kGrip);
        get.action = actions[static_cast<std::size_t>(Action::kStick)];
        auto stick = Xr<XrActionStateVector2f>(XR_TYPE_ACTION_STATE_VECTOR2F);
        api.xrGetActionStateVector2f(session, &get, &stick);
        if (stick.isActive) {
            hand.active = true;
            hand.stick_x = stick.currentState.x;
            hand.stick_y = stick.currentState.y;
        }
        hand.stick_click = pressed(Action::kStickClick);
        hand.primary = pressed(Action::kPrimary);
        hand.secondary = pressed(Action::kSecondary);
        hand.menu = pressed(Action::kMenu);
    }
}

void Headset::Update(ClientState& state) {
    Impl& impl = *impl_;
    std::unique_lock guard(impl.lock);
    impl.PollEvents();
    if (!impl.running || impl.lost) {
        state.valid = 0;
        state.session = static_cast<std::uint32_t>(ClientSession::kIdle);
        return;
    }
    const Api& api = impl.api;
    if (!impl.waited) {
        const int frame_rate_cap = impl.options.frame_rate_cap;
        guard.unlock();
        if (frame_rate_cap > 0) {
            const auto interval = static_cast<std::uint64_t>(1e9 / frame_rate_cap);
            const std::uint64_t now = NowNs();
            if (impl.last_wait_ns != 0 && now < impl.last_wait_ns + interval) {
                std::this_thread::sleep_for(std::chrono::nanoseconds(impl.last_wait_ns + interval - now));
            }
        }
        auto frame = Xr<XrFrameState>(XR_TYPE_FRAME_STATE);
        const auto wait = Xr<XrFrameWaitInfo>(XR_TYPE_FRAME_WAIT_INFO);
        const XrResult waited = api.xrWaitFrame(impl.session, &wait, &frame);
        impl.last_wait_ns = NowNs();
        guard.lock();
        if (!impl.Check(waited, "xrWaitFrame")) {
            state.valid = 0;
            return;
        }
        impl.frame = frame;
        impl.waited = true;
    }
    const XrTime at = impl.frame.predictedDisplayTime;

    if (impl.state == XR_SESSION_STATE_FOCUSED) {
        XrActiveActionSet active{impl.action_set, XR_NULL_PATH};
        auto sync = Xr<XrActionsSyncInfo>(XR_TYPE_ACTIONS_SYNC_INFO);
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &active;
        api.xrSyncActions(impl.session, &sync);
    }

    FrameInput in;
    const auto locate = [&](XrSpace space, Tracked& out) {
        auto location = Xr<XrSpaceLocation>(XR_TYPE_SPACE_LOCATION);
        if (space == XR_NULL_HANDLE || XR_FAILED(api.xrLocateSpace(space, impl.base, at, &location))) return;
        out.valid = IsTracked(location.locationFlags);
        if (out.valid) out.pose = FromXr(location.pose);
    };
    locate(impl.view, in.head);
    for (std::size_t side = 0; side < 2; ++side)
        locate(impl.options.grip_pose ? impl.grip[side] : impl.aim[side], in.hands[side]);
    in.floor = {true, impl.stage ? Transform{} : Transform{{}, {0, -kStandingEyeHeight, 0}}};
    if (in.head.valid) {
        impl.head = in.head.pose;
        // Stand the player on their avatar wherever they are in the room.
        if (std::exchange(impl.center_pending, false)) impl.origin = RecenterOrigin(in.head.pose);
    }

    auto views = Xr<XrViewLocateInfo>(XR_TYPE_VIEW_LOCATE_INFO);
    views.viewConfigurationType = kStereo;
    views.displayTime = at;
    views.space = impl.view;
    auto view_state = Xr<XrViewState>(XR_TYPE_VIEW_STATE);
    std::array<XrView, 2> eyes{Xr<XrView>(XR_TYPE_VIEW), Xr<XrView>(XR_TYPE_VIEW)};
    std::uint32_t count = 0;
    if (XR_SUCCEEDED(api.xrLocateViews(impl.session, &views, &view_state, 2, &count, eyes.data())) && count == 2) {
        const XrVector3f& a = eyes[0].pose.position;
        const XrVector3f& b = eyes[1].pose.position;
        const float distance =
            std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
        if (distance > 0.04F && distance < 0.09F) impl.half_ipd = distance / 2;
        impl.fov = MirroredFov(FromXr(eyes[0].fov), FromXr(eyes[1].fov));
    }
    in.half_ipd = impl.half_ipd;
    in.fov = impl.fov;
    impl.ReadInput(in);
    in.haptics = true;
    switch (impl.state) {
    case XR_SESSION_STATE_VISIBLE: in.session = ClientSession::kVisible; break;
    case XR_SESSION_STATE_FOCUSED: in.session = ClientSession::kFocused; break;
    case XR_SESSION_STATE_STOPPING: in.session = ClientSession::kStopping; break;
    default: in.session = ClientSession::kIdle; break;
    }

    Mapping mapping;
    mapping.hand_pitch_degrees = static_cast<float>(impl.options.hand_pitch);
    mapping.world_scale = static_cast<float>(impl.options.world_scale) / 100;
    mapping.origin = impl.origin;
    Fill(state, in, mapping, impl.first_fill);
    impl.first_fill = false;
    state.valid = 1;
}

void Headset::Haptic(int hand, float amplitude) {
    Impl& impl = *impl_;
    const std::lock_guard guard(impl.lock);
    if (!impl.running || hand < 0 || hand > 1) return;
    auto vibration = Xr<XrHapticVibration>(XR_TYPE_HAPTIC_VIBRATION);
    vibration.amplitude = std::clamp(amplitude, 0.0F, 1.0F);
    vibration.duration = 100'000'000;
    vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
    auto info = Xr<XrHapticActionInfo>(XR_TYPE_HAPTIC_ACTION_INFO);
    info.action = impl.actions[static_cast<std::size_t>(Action::kHaptic)];
    info.subactionPath = impl.hands[static_cast<std::size_t>(hand)];
    impl.api.xrApplyHapticFeedback(impl.session, &info, reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
}

void Headset::Recenter() {
    const std::lock_guard guard(impl_->lock);
    impl_->origin = RecenterOrigin(impl_->head);
}

void Headset::Tune(const Options& options) {
    const std::lock_guard guard(impl_->lock);
    impl_->options.frame_rate_cap = options.frame_rate_cap;
    impl_->options.grip_pose = options.grip_pose;
    impl_->options.hand_pitch = options.hand_pitch;
    impl_->options.world_scale = options.world_scale;
}

}
