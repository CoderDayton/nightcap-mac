// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdint>

#include "nightcap/settings/fflags/catalogue.h"

namespace nightcap::settings {
namespace {

using G = FlagGroup;
using N = std::string_view;

constexpr FlagGroupInfo kGroups[] = {
    {G::kPerformance, "Performance", "speed"}, {G::kLookAndFeel, "Look and feel", "palette"}};

constexpr N kTrue[] = {"true"};
constexpr N kZero[] = {"0"};
constexpr FlagLevel kOnTrue[] = {{"On", "", kTrue}};
constexpr FlagLevel kOnZero[] = {{"On", "", kZero}};

constexpr N kQualityNames[] = {"DFIntDebugFRMQualityLevelOverride"};
constexpr FlagEffect kQualityEffects[] = {{"Lower: more FPS", false}, {"Higher: looks better", false}};

constexpr N kTextureNames[] = {"DFIntTextureQualityOverride", "DFFlagTextureQualityOverrideEnabled"};
constexpr N kTex0[] = {"0", "true"}, kTex1[] = {"1", "true"}, kTex2[] = {"2", "true"}, kTex3[] = {"3", "true"};
constexpr FlagLevel kTextureLevels[] = {
    {"Lowest", "Least video memory", kTex0},
    {"Low", "", kTex1},
    {"Medium", "For 4 GB graphics cards", kTex2},
    {"High", "Roblox's full quality", kTex3}};
constexpr FlagEffect kTextureEffects[] = {{"Less video memory", false}, {"Blurrier textures", true}};

constexpr N kGrassNames[] = {"FIntFRMMaxGrassDistance", "FIntFRMMinGrassDistance"};
constexpr FlagEffect kGrassEffects[] = {{"Lower: more FPS", false}, {"Lower: less grass", true}};

constexpr N kVoxelNames[] = {"DFFlagDebugPauseVoxelizer"};
constexpr FlagEffect kVoxelEffects[] = {{"More FPS", false}, {"Lighting can look wrong", true}};

constexpr N kCsg0[] = {"DFIntCSGLevelOfDetailSwitchingDistance"};
constexpr N kCsg1[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL12"};
constexpr N kCsg2[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL23"};
constexpr N kCsg3[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL34"};
constexpr FlagEffect kCsgEffects[] = {{"Lower: more FPS", false}, {"Lower: blockier far objects", true}};

constexpr N kMsaaNames[] = {"FIntDebugForceMSAASamples"};
// 1 sample is MSAA off, Nightcap's default; 0 leaves the client's own choice, usually 4x.
constexpr N kMsaa1[] = {"1"}, kMsaa2[] = {"2"}, kMsaa4[] = {"4"};
constexpr FlagLevel kMsaaLevels[] = {{"Off", "", kMsaa1}, {"2x", "", kMsaa2}, {"4x", "", kMsaa4}};
constexpr FlagEffect kMsaaEffects[] = {{"Smoother edges", false}, {"A little less FPS", true}};

constexpr N kGrassMotionNames[] = {"FIntGrassMovementReducedMotionFactor"};
constexpr FlagEffect kGrassMotionEffects[] = {{"Still grass", false}};

constexpr N kSkyNames[] = {"FFlagDebugSkyGray"};
constexpr FlagEffect kSkyEffects[] = {{"Grey sky", false}, {"No stars", false}};

constexpr N kDpiNames[] = {"DFFlagDisableDPIScale"};
constexpr N kFalse[] = {"false"};
constexpr FlagLevel kDpiLevels[] = {{"Full size", "", kTrue}, {"Allow scaling", "", kFalse}};
constexpr FlagEffect kDpiEffects[] = {{"Sharper 3D graphics", false}, {"More GPU work", true}};

const CatalogFlag kCatalogue[] = {
    {kQualityNames,
     G::kPerformance,
     "Locks graphics quality.",
     "Locks graphics quality from 1 (fastest) to 21 (best). The in-game slider and automatic quality stop working.",
     kQualityEffects,
     {},
     0,
     FlagNumber{1, 21, 1, 10}},
    {kTextureNames, G::kPerformance, "Texture quality.",
     "Lower uses less video memory. Medium suits 4 GB graphics cards.", kTextureEffects, kTextureLevels, 2,
     std::nullopt},
    {kGrassNames,
     G::kPerformance,
     "How far away grass is drawn.",
     "How far away grass is drawn. 0 turns grass off. Lower is faster.",
     kGrassEffects,
     {},
     0,
     FlagNumber{0, INT32_MAX, 10, 0}},
    {kVoxelNames, G::kPerformance, "Stops lighting updates.",
     "Stops lighting updates for more FPS. Light and shadows can look wrong.", kVoxelEffects, kOnTrue, 0, std::nullopt},
    {kCsg0,
     G::kPerformance,
     "When far objects lose detail.",
     "How far away objects start losing detail. Lower is faster. Roblox uses 250.",
     kCsgEffects,
     {},
     0,
     FlagNumber{0, 10000, 10, 250}},
    {kCsg1,
     G::kPerformance,
     "Second detail step.",
     "Distance for the second detail step. Roblox uses 500.",
     kCsgEffects,
     {},
     0,
     FlagNumber{0, 10000, 10, 500}},
    {kCsg2,
     G::kPerformance,
     "Third detail step.",
     "Distance for the third detail step. Roblox uses 2000.",
     kCsgEffects,
     {},
     0,
     FlagNumber{0, 10000, 50, 2000}},
    {kCsg3,
     G::kPerformance,
     "Last detail step.",
     "Distance for the last detail step. Roblox uses 3000.",
     kCsgEffects,
     {},
     0,
     FlagNumber{0, 10000, 50, 3000}},
    {kMsaaNames, G::kLookAndFeel, "Smooths jagged edges.",
     "Smooths jagged edges. Costs a little FPS. Off unless you pick a level.", kMsaaEffects, kMsaaLevels, 1,
     std::nullopt},
    {kGrassMotionNames, G::kLookAndFeel, "Grass stops swaying.", "", kGrassMotionEffects, kOnZero, 0, std::nullopt},
    {kSkyNames, G::kLookAndFeel, "Plain grey sky.", "Replaces the sky with plain grey and hides the stars.",
     kSkyEffects, kOnTrue, 0, std::nullopt},
    {kDpiNames, G::kLookAndFeel, "3D resolution on scaled displays.",
     "High-DPI rendering uses full size by default. Allow scaling lets Roblox lower the 3D resolution.", kDpiEffects,
     kDpiLevels, 0, std::nullopt},
};

constexpr std::string_view kRemoved[] = {
    "FFlagDebugForceFutureIsBrightPhase2",
    "FFlagDebugForceFutureIsBrightPhase3",
    "DFFlagDebugRenderForceTechnologyVoxel",
    "FFlagRenderUnifiedLighting10",
    "FIntRenderShadowIntensity",
    "FFlagDisablePostFx",
    "FFlagRenderNoLowFrmBloom",
    "FFlagNewLightAttenuation",
    "FFlagGlobalWindRendering",
    "FFlagGlobalWindActivated",
    "FFlagTaskSchedulerLimitTargetFpsTo2402",
    "FFlagHandleAltEnterFullscreenManually",
    "FFlagEnableDisplaySize9",
    "FFlagAdServiceEnabled",
    "DFFlagSkipHighResolutiontextureMipsOnLowMemoryDevices",
    "DFFlagSkipHighResolutiontextureMipsOnLowMemoryDevices2",
    "FFlagSoundsUsePhysicalVelocity",
    "FIntRuntimeMaxNumOfThreads"};

}

std::span<const FlagGroupInfo> FlagGroups() { return kGroups; }

std::span<const CatalogFlag> FlagCatalogue() { return kCatalogue; }

const CatalogFlag* FindCatalogFlag(std::string_view any_name) {
    for (const CatalogFlag& flag : kCatalogue) {
        if (std::ranges::find(flag.names, any_name) != flag.names.end()) return &flag;
    }
    return nullptr;
}

bool IsRemovedFlag(std::string_view name) {
    return name.starts_with("FFlagDebugDisableTelemetry") || std::ranges::find(kRemoved, name) != std::end(kRemoved);
}

}
