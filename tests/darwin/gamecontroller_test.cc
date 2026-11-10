// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "darwin/gamecontroller.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;
using namespace platform;

constexpr std::int64_t kPad = 7;

GamepadEvent connection(bool connected) {
  GamepadConnectionEvent event;
  event.instance_id = kPad;
  event.connected = connected;
  event.descriptor.name = "Test Pad";
  return {0, event};
}
GamepadEvent button(int which, bool down) { return {0, GamepadButtonEvent{kPad, static_cast<std::uint8_t>(which), down}}; }
GamepadEvent axis(int which, int value) { return {0, GamepadAxisEvent{kPad, static_cast<std::uint8_t>(which), static_cast<std::int16_t>(value)}}; }

class DarwinGameController : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    attach_thread();
    linker_ = new loader::Linker({});
    linker_->add_host_library(make_libsystem());
    linker_->add_host_library(make_libobjc());
    linker_->add_host_library(make_foundation());
    linker_->add_host_library(make_corefoundation());
    linker_->add_host_library(make_gamecontroller());
    attach_objc(*linker_);
    const Result<void> loaded = linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "gamecontroller_probe");
    ASSERT_TRUE(loaded) << loaded.error().message;
    set_loaded_images(linker_->images());
    set_linker(linker_);
    char* argv[] = {const_cast<char*>("gamecontroller_probe"), nullptr};
    char* envp[] = {nullptr};
    ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
    call("_probe_observe");
  }

  void TearDown() override { send(connection(false)); }

  static int call(const char* name) {
    const auto fn = probe<int (*)()>(linker_, name);
    return fn != nullptr ? fn() : -1;
  }
  static void send(const GamepadEvent& event) {
    gc::push(event);
    gc::flush();
  }
  // A fresh controller with fresh handlers, as a newly plugged pad has.
  static void plug() {
    send(connection(true));
    call("_probe_install");
  }

  static loader::Linker* linker_;
};
loader::Linker* DarwinGameController::linker_ = nullptr;

TEST_F(DarwinGameController, ConnectingAddsAControllerAndPostsTheNotification) {
  const int count = call("_probe_controller_count");
  const int connects = call("_probe_connects");
  send(connection(true));
  EXPECT_EQ(call("_probe_controller_count"), count + 1);
  EXPECT_EQ(call("_probe_connects"), connects + 1);
  const auto vendor = probe<const char* (*)()>(linker_, "_probe_vendor");
  EXPECT_STREQ(vendor(), "Test Pad");
  EXPECT_EQ(call("_probe_player"), 2);
  send(connection(true));
  EXPECT_EQ(call("_probe_controller_count"), count + 1);
}

TEST_F(DarwinGameController, ButtonsCarryValuesAndTellTheirHandlers) {
  plug();
  const int calls = call("_probe_button_calls"), pressed = call("_probe_pressed_calls"), pad = call("_probe_pad_calls");
  send(button(0, true));
  EXPECT_EQ(call("_probe_a_percent"), 100);
  EXPECT_EQ(call("_probe_a_pressed"), 1);
  EXPECT_EQ(call("_probe_button_calls"), calls + 1);
  EXPECT_EQ(call("_probe_pressed_calls"), pressed + 1);
  EXPECT_EQ(call("_probe_pad_calls"), pad + 1);
  EXPECT_EQ(call("_probe_last_is_a"), 1);
  send(button(0, true));
  EXPECT_EQ(call("_probe_button_calls"), calls + 1);
  send(button(0, false));
  EXPECT_EQ(call("_probe_a_pressed"), 0);
  EXPECT_EQ(call("_probe_button_calls"), calls + 2);
}

TEST_F(DarwinGameController, TheMenuButtonRunsThePausedHandler) {
  plug();
  const int before = call("_probe_pause_calls");
  send(button(6, true));
  EXPECT_EQ(call("_probe_pause_calls"), before + 1);
  send(button(6, false));
  EXPECT_EQ(call("_probe_pause_calls"), before + 1);
}

TEST_F(DarwinGameController, TriggersScaleToZeroThroughOne) {
  plug();
  send(axis(4, 16384));
  EXPECT_EQ(call("_probe_trigger_percent"), 50);
  send(axis(4, 0));
  EXPECT_EQ(call("_probe_trigger_percent"), 0);
}

TEST_F(DarwinGameController, ThumbsticksReportXAndYWithYUp) {
  plug();
  const int before = call("_probe_stick_calls");
  send(axis(0, 32767));
  send(axis(1, -32767));
  EXPECT_EQ(call("_probe_stick_x_percent"), 100);
  EXPECT_EQ(call("_probe_stick_y_percent"), 100);
  EXPECT_EQ(call("_probe_stick_up_percent"), 100);
  EXPECT_EQ(call("_probe_stick_calls"), before + 2);
  EXPECT_EQ(call("_probe_last_is_stick"), 1);
}

TEST_F(DarwinGameController, TheDpadMakesItsDirectionsAnAxis) {
  plug();
  const int before = call("_probe_dpad_calls");
  send(button(11, true));
  EXPECT_EQ(call("_probe_dpad_up_pressed"), 1);
  EXPECT_EQ(call("_probe_dpad_y_percent"), 100);
  send(button(11, false));
  EXPECT_EQ(call("_probe_dpad_y_percent"), 0);
  EXPECT_EQ(call("_probe_dpad_calls"), before + 2);
}

TEST_F(DarwinGameController, DisconnectingRemovesTheControllerAndPostsTheNotification) {
  send(connection(true));
  const int count = call("_probe_controller_count");
  const int disconnects = call("_probe_disconnects");
  send(connection(false));
  EXPECT_EQ(call("_probe_controller_count"), count - 1);
  EXPECT_EQ(call("_probe_disconnects"), disconnects + 1);
}

}  // namespace
}  // namespace nightcap::darwin
