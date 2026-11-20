// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "nightcap/settings/fflags.h"

namespace nightcap::settings {
namespace {

using G = FlagGroup;
using N = std::string_view;

constexpr FlagGroupInfo kGroups[] = {{G::kGraphics, "Graphics", "palette"},
                                     {G::kPerformance, "Performance", "speed"},
                                     {G::kMenusAndSound, "Menus and sound", "speaker"},
                                     {G::kUsageStats, "Usage stats", "privacy"}};

constexpr N kTrue[] = {"true"};
constexpr N kZero[] = {"0"};
constexpr N kZeroZero[] = {"0", "0"};
constexpr N kTrue3[] = {"true", "true", "true"};
constexpr N kTelemetryOn[] = {"true", "0", "0", "0", "0", "0", "0", "0", "0"};
constexpr FlagLevel kOnTrue[] = {{"On", "", kTrue}};
constexpr FlagLevel kOnZero[] = {{"On", "", kZero}};
constexpr FlagLevel kOnZeroZero[] = {{"On", "", kZeroZero}};
constexpr FlagLevel kOnTrue3[] = {{"On", "", kTrue3}};
constexpr FlagLevel kOnTelemetry[] = {{"On", "", kTelemetryOn}};

constexpr N kMsaaNames[] = {"FIntDebugForceMSAASamples"};
constexpr N kMsaa0[] = {"0"}, kMsaa2[] = {"2"}, kMsaa4[] = {"4"};
constexpr FlagLevel kMsaaLevels[] = {{"Off", "Normal Roblox edges", kMsaa0},
                                     {"Smoother", "Uses a bit more of the graphics card", kMsaa2},
                                     {"Smoothest", "The most that works without problems", kMsaa4}};
constexpr FlagEffect kMsaaEffects[] = {{"Smoother edges", false}, {"A little less FPS", true}};

constexpr N kTextureNames[] = {"DFIntTextureQualityOverride", "DFFlagTextureQualityOverrideEnabled"};
constexpr N kTex0[] = {"0", "true"}, kTex1[] = {"1", "true"}, kTex2[] = {"2", "true"}, kTex3[] = {"3", "true"};
constexpr FlagLevel kTextureLevels[] = {{"Lowest", "Blurriest, least video memory", kTex0},
                                        {"Low", "Blurry", kTex1},
                                        {"Medium", "For 4 GB graphics cards", kTex2},
                                        {"Normal", "Roblox's own quality", kTex3}};
constexpr FlagEffect kTextureEffects[] = {{"Less video memory", false}, {"Blurrier textures", true}};

constexpr N kGrassNames[] = {"FIntFRMMaxGrassDistance", "FIntFRMMinGrassDistance"};
constexpr FlagEffect kGrassEffects[] = {{"More FPS", false}, {"No grass", true}};
constexpr N kGrassMotionNames[] = {"FIntGrassMovementReducedMotionFactor"};
constexpr FlagEffect kGrassMotionEffects[] = {{"Still grass", false}};

constexpr N kQualityNames[] = {"DFIntDebugFRMQualityLevelOverride"};
constexpr FlagEffect kQualityEffects[] = {{"Lower: more FPS", false}, {"Higher: looks better", false}};
constexpr N kCsg0[] = {"DFIntCSGLevelOfDetailSwitchingDistance"};
constexpr N kCsg1[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL12"};
constexpr N kCsg2[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL23"};
constexpr N kCsg3[] = {"DFIntCSGLevelOfDetailSwitchingDistanceL34"};
constexpr FlagEffect kCsgEffects[] = {{"Lower: more FPS", false}, {"Lower: blockier far objects", true}};

constexpr N kVoxelNames[] = {"DFFlagDebugPauseVoxelizer"};
constexpr FlagEffect kVoxelEffects[] = {{"More FPS", false}, {"Wrong light and shadows", true}};
constexpr N kAnisoNames[] = {"DFFlagDebugForceAnisoOff"};
constexpr FlagEffect kAnisoEffects[] = {{"Slightly more FPS", false}, {"Blurrier far floors", true}};
constexpr N kMipsNames[] = {"FIntDebugTextureManagerSkipMips"};
constexpr N kMips1[] = {"1"}, kMips2[] = {"2"};
constexpr FlagLevel kMipsLevels[] = {{"Mild", "A little less detail", kMips1},
                                     {"Less detail", "Saves more video memory", kMips2}};
constexpr FlagEffect kMipsEffects[] = {{"Less video memory", false}, {"Less texture detail", true}};
constexpr N kTerrainNames[] = {"FIntTerrainArraySliceSize"};
constexpr FlagEffect kTerrainEffects[] = {{"Lower: less video memory", false}, {"Lower: blurrier terrain", true}};
constexpr N kShadowNames[] = {"FIntRenderShadowmapBias"};
constexpr FlagEffect kShadowEffects[] = {{"Higher: fewer shadow stripes", false},
                                         {"Higher: shadows drift from objects", true}};
constexpr N kCullingNames[] = {"FFlagFastGPULightCulling3"};
constexpr FlagEffect kCullingEffects[] = {{"Less CPU in lit games", false}, {"A bit more GPU work", true}};
constexpr N kLightNames[] = {"FIntRenderLocalLightUpdatesMax", "FIntRenderLocalLightUpdatesMin"};
constexpr N kLights41[] = {"4", "1"}, kLights11[] = {"1", "1"};
constexpr FlagLevel kLightLevels[] = {{"Fewer", "Up to 4 lights a frame", kLights41},
                                      {"Fewest", "1 light a frame", kLights11}};
constexpr FlagEffect kLightEffects[] = {{"More FPS", false}, {"Lights and shadows update slower", true}};

constexpr N kFpsNames[] = {"FFlagDebugDisplayFPS"};
constexpr FlagEffect kFpsEffects[] = {{"FPS counter", false}};
constexpr N kBackgroundNames[] = {"DFFlagReduceCPUWhenBG"};
constexpr FlagEffect kBackgroundEffects[] = {{"Less CPU in the background", false}};
constexpr N kPreloadNames[] = {"DFFlagEnableMeshPreloading", "DFFlagEnableTexturePreloading",
                               "DFFlagEnableSoundPreloading"};
constexpr FlagEffect kPreloadEffects[] = {{"Less pop-in", false}, {"Uses more RAM", true}, {"Longer loading", true}};
constexpr N kThrottleNames[] = {"DFIntAnimatorThrottleMaxFramesToSkip", "DFIntAnimationLodThrottleMaxFramesToSkip"};
constexpr FlagEffect kThrottleEffects[] = {{"Smoother far animations", false}, {"Uses more CPU", true}};

constexpr N kBlurNames[] = {"FIntRobloxGuiBlurIntensity"};
constexpr FlagEffect kBlurEffects[] = {{"No menu blur", false}};
constexpr N kDpiNames[] = {"DFFlagDisableDPIScale"};
constexpr FlagEffect kDpiEffects[] = {{"Smaller menus", false}};
constexpr N kVoiceNames[] = {"DFIntVoiceChatVolumeThousandths"};
constexpr FlagEffect kVoiceEffects[] = {{"Higher: louder voice chat", false}, {"Lower: quieter voice chat", false}};
constexpr N kPaddingNames[] = {"FIntFontSizePadding"};
constexpr FlagEffect kPaddingEffects[] = {{"Higher: more space around text", false}, {"Lower: tighter menus", false}};
constexpr N kScrollNames[] = {"FIntScrollWheelDeltaAmount"};
constexpr FlagEffect kScrollEffects[] = {{"Higher: faster scrolling", false}, {"Lower: slower scrolling", false}};
constexpr N kTelemetryNames[] = {"DFFlagDisableFastLogTelemetry",
                                 "DFIntHttpInfluxHundredthsPercentage",
                                 "DFIntClientNetworkInfluxHundredthsPercentage",
                                 "DFIntRaknetBandwidthInfluxHundredthsPercentageV2",
                                 "DFIntParallelLuaStatsEventHundredthsPercent",
                                 "DFIntHttpGAFailureReportPercent",
                                 "DFIntHttpStatsErrorInfluxReportsPerMillion",
                                 "DFIntHttpStatsDnsErrorInfluxReportsPerMillion",
                                 "DFIntHttp2StatsHundredthsPercent"};
constexpr FlagEffect kTelemetryEffects[] = {{"Sends fewer stats", false}};

const CatalogFlag kCatalogue[] = {
    {kMsaaNames, G::kGraphics, "Smoother edges, for a little FPS.",
     "Edges of parts, buildings and characters look less jagged. Higher is smoother. Above 4, Roblox starts drawing "
     "things wrong, so 4 is the most offered here.",
     kMsaaEffects, kMsaaLevels, 1, std::nullopt},
    {kTextureNames, G::kGraphics, "Less video memory, blurrier textures.",
     "Lower uses less video memory, which helps on graphics cards with 4 GB or less. 3 is Roblox's normal quality.",
     kTextureEffects, kTextureLevels, 2, std::nullopt},
    {kGrassNames, G::kGraphics, "More FPS, no grass.", "Grass is not drawn at all.", kGrassEffects, kOnZeroZero, 0,
     std::nullopt},
    {kGrassMotionNames, G::kGraphics, "Grass stays still.", "Grass stays still instead of swaying.",
     kGrassMotionEffects, kOnZero, 0, std::nullopt},
    {kQualityNames, G::kGraphics, "Locks graphics quality. Lower means more FPS.",
     "1 is lowest and 21 is highest. The in-game Graphics Quality slider stops working, quality no longer drops when "
     "the frame rate does, and dynamic resolution turns off. Try the in-game slider first.",
     kQualityEffects, {}, 0, FlagNumber{1, 21, 1, 10}},
    {kCsg0, G::kGraphics, "Lower means more FPS, blockier far objects.",
     "Lower is faster but blockier. Roblox uses 250.", kCsgEffects, {}, 0, FlagNumber{0, 10000, 10, 250}},
    {kCsg1, G::kGraphics, "Lower means more FPS. Second detail step.",
     "Lower is faster but blockier. Roblox uses 500.", kCsgEffects, {}, 0, FlagNumber{0, 10000, 10, 500}},
    {kCsg2, G::kGraphics, "Lower means more FPS. Third detail step.",
     "Lower is faster but blockier. Roblox uses 2000.", kCsgEffects, {}, 0, FlagNumber{0, 10000, 50, 2000}},
    {kCsg3, G::kGraphics, "Lower means more FPS. Last detail step.",
     "Lower is faster but blockier. Roblox uses 3000.", kCsgEffects, {}, 0, FlagNumber{0, 10000, 50, 3000}},
    {kVoxelNames, G::kGraphics, "More FPS, but lighting stops updating.", "Light and shadows can be wrong.",
     kVoxelEffects, kOnTrue, 0, std::nullopt},
    {kAnisoNames, G::kGraphics, "Slightly more FPS, blurrier far floors.", "Floors look blurrier further away.",
     kAnisoEffects, kOnTrue, 0, std::nullopt},
    {kMipsNames, G::kGraphics, "Less video memory, less texture detail.", "1 and 2 are mild.", kMipsEffects,
     kMipsLevels, 0, std::nullopt},
    {kTerrainNames, G::kGraphics, "Lower means less video memory, blurrier terrain.",
     "Roblox uses 256. Lower uses less video memory.", kTerrainEffects, {}, 0, FlagNumber{16, 256, 16, 256}},
    {kShadowNames, G::kGraphics, "Higher hides striped shadows.",
     "Roblox uses 75. Change it only if shadows look striped.", kShadowEffects, {}, 0, FlagNumber{0, 200, 5, 75}},
    {kCullingNames, G::kGraphics, "Sorts lights on the GPU. Can help weak CPUs.",
     "Only matters in games with Future lighting and many lights.", kCullingEffects, kOnTrue, 0, std::nullopt},
    {kLightNames, G::kGraphics, "More FPS, lights update slower.",
     "How many lights with shadows update each frame. Roblox uses 2 to 8, more at higher graphics quality.",
     kLightEffects, kLightLevels, 0, std::nullopt},
    {kFpsNames, G::kPerformance, "Shows an FPS counter in the top-left corner.",
     "Handy for checking what other flags do.", kFpsEffects, kOnTrue, 0, std::nullopt},
    {kBackgroundNames, G::kPerformance, "Uses less CPU while Roblox is in the background.", "", kBackgroundEffects,
     kOnTrue, 0, std::nullopt},
    {kPreloadNames, G::kPerformance, "Less pop-in, longer loading.",
     "Loads what a game asks for up front. Best with 16 GB of RAM or more.", kPreloadEffects, kOnTrue3, 0,
     std::nullopt},
    {kThrottleNames, G::kPerformance, "Smoother far animations, more CPU.",
     "Far-away characters stop skipping frames. Roblox uses 4 and 8.", kThrottleEffects, kOnZeroZero, 0,
     std::nullopt},
    {kBlurNames, G::kMenusAndSound, "Turns off the blur behind the Roblox menu.", "", kBlurEffects, kOnZero, 0,
     std::nullopt},
    {kDpiNames, G::kMenusAndSound, "Makes menus smaller on high-resolution screens.", "", kDpiEffects, kOnTrue, 0,
     std::nullopt},
    {kVoiceNames, G::kMenusAndSound, "Voice chat volume.", "1000 is normal.", kVoiceEffects, {}, 0,
     FlagNumber{0, 3000, 100, 1000}},
    {kPaddingNames, G::kMenusAndSound, "Space around menu text.", "Roblox uses 1.", kPaddingEffects, {}, 0,
     FlagNumber{0, 20, 1, 1}},
    {kScrollNames, G::kMenusAndSound, "Menu scroll speed.", "Roblox uses 100.", kScrollEffects, {}, 0,
     FlagNumber{10, 500, 10, 100}},
    {kTelemetryNames, G::kUsageStats, "Stops Roblox sending some usage and network stats.",
     "Nothing changes in game.", kTelemetryEffects, kOnTelemetry, 0, std::nullopt},
};

constexpr std::string_view kRemoved[] = {
    "FFlagDebugForceFutureIsBrightPhase2", "FFlagDebugForceFutureIsBrightPhase3",
    "DFFlagDebugRenderForceTechnologyVoxel", "FFlagRenderUnifiedLighting10", "FIntRenderShadowIntensity",
    "FFlagDisablePostFx", "FFlagRenderNoLowFrmBloom", "FFlagNewLightAttenuation", "FFlagGlobalWindRendering",
    "FFlagGlobalWindActivated", "FFlagTaskSchedulerLimitTargetFpsTo2402", "FFlagHandleAltEnterFullscreenManually",
    "FFlagEnableDisplaySize9", "FFlagAdServiceEnabled", "DFFlagSkipHighResolutiontextureMipsOnLowMemoryDevices",
    "DFFlagSkipHighResolutiontextureMipsOnLowMemoryDevices2", "FFlagSoundsUsePhysicalVelocity",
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
