// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/mac_keys.h"

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <gtest/gtest.h>

namespace nightcap::platform {
namespace {

// Values from Carbon's Events.h (kVK_ANSI_A = 0x00, kVK_Return = 0x24, ...).
TEST(MacKeysTest, MapsScancodesToMacVirtualKeys) {
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_A), 0x00U);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_W), 0x0DU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_0), 0x1DU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_RETURN), 0x24U);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_SPACE), 0x31U);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_F1), 0x7AU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_KP_0), 0x52U);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_KP_9), 0x5CU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_UP), 0x7EU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_LGUI), 0x37U);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_NONUSBACKSLASH), 0x0AU);
    EXPECT_EQ(MacKeyCode(SDL_SCANCODE_PRINTSCREEN), kNoMacKey);
}

TEST(MacKeysTest, CtrlVPastesOnlyIntoAFocusedTextBox) {
    EXPECT_TRUE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_LCTRL, true));
    EXPECT_TRUE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_RCTRL | SDL_KMOD_LSHIFT | SDL_KMOD_NUM, true));
    EXPECT_FALSE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_LCTRL, false)) << "a game's own Ctrl+V binding";
    EXPECT_FALSE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_NONE, true));
    EXPECT_FALSE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_LGUI, true));
    EXPECT_FALSE(PastesIntoTextBox(SDL_SCANCODE_V, SDL_KMOD_LCTRL | SDL_KMOD_LALT, true));
    EXPECT_FALSE(PastesIntoTextBox(SDL_SCANCODE_C, SDL_KMOD_LCTRL, true));
}

TEST(MacKeysTest, KeyLevelsAreWhatTheLayoutTypes) {
    EXPECT_EQ(KeyLevelsOf(0x00), (std::array<std::uint32_t, 4>{'a', 'A', 0, 0}));
    EXPECT_EQ(KeyLevelsOf(0x12), (std::array<std::uint32_t, 4>{'1', '!', 0, 0}));
    for (const std::uint32_t key : {0x24u, 0x7Au, 0x37u, kNoMacKey})
        EXPECT_EQ(KeyLevelsOf(key), (std::array<std::uint32_t, 4>{})) << key;
}

TEST(MacKeysTest, MapsModifiersToEventFlags) {
    EXPECT_EQ(MacModifierFlags(SDL_KMOD_NONE), 0U);
    EXPECT_EQ(MacModifierFlags(SDL_KMOD_RSHIFT | SDL_KMOD_LCTRL), kMacFlagShift | kMacFlagControl);
    EXPECT_EQ(MacModifierFlags(SDL_KMOD_LALT | SDL_KMOD_RGUI | SDL_KMOD_CAPS),
              kMacFlagOption | kMacFlagCommand | kMacFlagCapsLock);
    EXPECT_TRUE(IsModifierScancode(SDL_SCANCODE_RALT));
    EXPECT_FALSE(IsModifierScancode(SDL_SCANCODE_CAPSLOCK));
}

TEST(MacKeysTest, StudioKnowsARightHandModifierByItsExactFlags) {
    EXPECT_EQ(StudioModifierKeyFlags(SDL_KMOD_RSHIFT), 0x20104U);
    EXPECT_EQ(StudioModifierKeyFlags(SDL_KMOD_RCTRL), 0x42100U);
    EXPECT_EQ(StudioModifierKeyFlags(SDL_KMOD_RALT), 0x80140U);
    EXPECT_EQ(StudioModifierKeyFlags(SDL_KMOD_LCTRL), 0x100100U);
    EXPECT_EQ(StudioModifierKeyFlags(SDL_KMOD_NONE), 0x100U);
}

TEST(MacKeysTest, AModifiersOwnFlagsTurnBackIntoThoseOfOtherEvents) {
    EXPECT_EQ(WithoutKeySides(StudioModifierKeyFlags(SDL_KMOD_RSHIFT)), kMacFlagShift);
    EXPECT_EQ(WithoutKeySides(StudioModifierKeyFlags(SDL_KMOD_RCTRL)), kMacFlagCommand);
    EXPECT_EQ(WithoutKeySides(StudioModifierKeyFlags(SDL_KMOD_RALT)), kMacFlagOption);
    EXPECT_EQ(WithoutKeySides(StudioModifierKeyFlags(SDL_KMOD_MODE)), kMacFlagRightOption);
    EXPECT_EQ(WithoutKeySides(kMacFlagOption | kMacFlagRightOption), kMacFlagOption | kMacFlagRightOption);
    EXPECT_EQ(WithoutKeySides(kMacFlagControl), kMacFlagControl);
}

TEST(MacKeysTest, AltGrsOwnEventCanCountAsRightOption) {
    EXPECT_EQ(WithAltGrAsOption(StudioModifierKeyFlags(SDL_KMOD_MODE)), StudioModifierKeyFlags(SDL_KMOD_RALT));
    EXPECT_EQ(WithAltGrAsOption(StudioModifierKeyFlags(SDL_KMOD_MODE | SDL_KMOD_LSHIFT)),
              StudioModifierKeyFlags(SDL_KMOD_RALT | SDL_KMOD_LSHIFT));
    EXPECT_EQ(WithAltGrAsOption(StudioModifierKeyFlags(SDL_KMOD_LSHIFT)), StudioModifierKeyFlags(SDL_KMOD_LSHIFT));
    EXPECT_EQ(WithAltGrAsOption(kMacFlagRightOption), kMacFlagRightOption) << "a key typed with AltGr held";
}

TEST(MacKeysTest, EncodesPrintableKeysAsUtf8) {
    EXPECT_EQ(KeyText('a'), "a");
    EXPECT_EQ(KeyText(0xE9), "\xC3\xA9");
    EXPECT_EQ(KeyText(0x20AC), "\xE2\x82\xAC");
    EXPECT_EQ(KeyText(SDLK_RETURN), "");
    EXPECT_EQ(KeyText(SDLK_DELETE), "");
}

TEST(MacKeysTest, KeyCharactersFollowShiftAndCapsLock) {
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_NONE).text, "a");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LSHIFT).text, "A");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_CAPS).text, "A");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_MINUS, SDL_KMOD_RSHIFT).text, "_");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_1, SDL_KMOD_LSHIFT).text, "!");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_SLASH, SDL_KMOD_LSHIFT).text, "?");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_RETURN, SDL_KMOD_LSHIFT).text, "");
}

TEST(MacKeysTest, CharactersIgnoringModifiersKeepOnlyShift) {
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_MINUS, SDL_KMOD_LSHIFT).ignoring_modifiers, "_");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LSHIFT | SDL_KMOD_LCTRL).ignoring_modifiers, "A");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_CAPS).ignoring_modifiers, "a");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LGUI).ignoring_modifiers, "a");
}

TEST(MacKeysTest, ActiveTextInputLeavesTypedTextToTheInputMethod) {
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LSHIFT, true).text, "");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LSHIFT, true).ignoring_modifiers, "A");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_2, SDL_KMOD_RALT, true).text, "");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_A, SDL_KMOD_LCTRL, true).text, "a");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_C, SDL_KMOD_LGUI, true).text, "c");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_1, SDL_KMOD_LSHIFT, false).text, "!");
}

// Roblox drops a lone "/" from the text view and types it from the key press instead.
TEST(MacKeysTest, ActiveTextInputKeepsTheSlashOnTheKeyPress) {
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_SLASH, SDL_KMOD_NONE, true).text, "/");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_KP_DIVIDE, SDL_KMOD_NUM, true).text, "/");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_SLASH, SDL_KMOD_LSHIFT, true).text, "");
    EXPECT_EQ(KeyCharactersFor(SDL_SCANCODE_PERIOD, SDL_KMOD_NONE, true).text, "");
}

std::uint32_t GermanKey(std::uint32_t scancode, std::uint32_t keymod) {
    if (scancode == SDL_SCANCODE_SLASH) return (keymod & SDL_KMOD_SHIFT) != 0 ? SDLK_UNDERSCORE : SDLK_MINUS;
    if (scancode == SDL_SCANCODE_7) return (keymod & SDL_KMOD_SHIFT) != 0 ? SDLK_SLASH : SDLK_7;
    return SDLK_UNKNOWN;
}

TEST(MacKeysTest, KeysThatTypeASlashOpenChatOnOtherLayouts) {
    SlashKeys keys(&GermanKey);
    EXPECT_TRUE(keys.Press(SDL_SCANCODE_7, SDL_KMOD_LSHIFT, false, false));
    EXPECT_TRUE(keys.Press(SDL_SCANCODE_7, SDL_KMOD_NONE, true, true)) << "a repeat after chat opened";
    EXPECT_TRUE(keys.Release(SDL_SCANCODE_7)) << "Shift came up first";
    EXPECT_FALSE(keys.Release(SDL_SCANCODE_7));
    EXPECT_TRUE(keys.Press(SDL_SCANCODE_KP_DIVIDE, SDL_KMOD_NUM, false, false));
    EXPECT_TRUE(keys.Release(SDL_SCANCODE_KP_DIVIDE));
}

TEST(MacKeysTest, OtherKeysKeepTheirPlace) {
    SlashKeys keys(&GermanKey);
    EXPECT_FALSE(keys.Press(SDL_SCANCODE_7, SDL_KMOD_NONE, false, false));
    EXPECT_FALSE(keys.Press(SDL_SCANCODE_7, SDL_KMOD_LSHIFT, false, true)) << "typing in a text box";
    EXPECT_FALSE(keys.Press(SDL_SCANCODE_7, SDL_KMOD_LSHIFT | SDL_KMOD_LCTRL, false, false));
    EXPECT_FALSE(keys.Press(SDL_SCANCODE_SLASH, SDL_KMOD_NONE, false, false)) << "already the slash key";
    EXPECT_FALSE(keys.Release(SDL_SCANCODE_7));
    SlashKeys us;
    EXPECT_FALSE(us.Press(SDL_SCANCODE_KP_DIVIDE, SDL_KMOD_NUM, false, false));
    EXPECT_FALSE(us.Press(SDL_SCANCODE_SLASH, SDL_KMOD_NONE, false, false));
}

}  // namespace
}  // namespace nightcap::platform
