// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "api.h"

#include <dlfcn.h>

namespace nightcap::vr {

std::string Api::Open() {
    void* loader = nullptr;
    for (const char* name : {"libopenxr_loader.so.1", "libopenxr_loader.so"}) {
        loader = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (loader != nullptr) break;
    }
    if (loader == nullptr) return "the OpenXR loader (libopenxr_loader.so.1) is not installed";
    xrGetInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(loader, "xrGetInstanceProcAddr"));
    if (xrGetInstanceProcAddr == nullptr) return "the OpenXR loader has no xrGetInstanceProcAddr";
#define NIGHTCAP_XR_LOAD(name)                                                                                    \
    if (xrGetInstanceProcAddr(XR_NULL_HANDLE, #name, reinterpret_cast<PFN_xrVoidFunction*>(&name)) != XR_SUCCESS) \
        return "the OpenXR loader lacks " #name;
    NIGHTCAP_XR_GLOBAL(NIGHTCAP_XR_LOAD)
#undef NIGHTCAP_XR_LOAD
    return {};
}

std::string Api::LoadInstance(XrInstance instance) {
#define NIGHTCAP_XR_LOAD(name)                                                                              \
    if (xrGetInstanceProcAddr(instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&name)) != XR_SUCCESS) \
        return "the OpenXR runtime lacks " #name;
    NIGHTCAP_XR_INSTANCE(NIGHTCAP_XR_LOAD)
#undef NIGHTCAP_XR_LOAD
    return {};
}

std::string Api::Describe(XrInstance instance, XrResult result) const {
    char text[XR_MAX_RESULT_STRING_SIZE] = {};
    if (xrResultToString != nullptr && instance != XR_NULL_HANDLE &&
        xrResultToString(instance, result, text) == XR_SUCCESS) {
        return text;
    }
    return "XrResult " + std::to_string(static_cast<int>(result));
}

}
