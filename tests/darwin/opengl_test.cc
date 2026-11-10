// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>

#include "nightcap/darwin/opengl.h"

namespace nightcap::darwin {
namespace {

int fake_get_error() { return 0x505; }
double fake_clear_depth(double depth, int scale) { return depth * scale; }

void* lookup(const char* name) {
  if (std::strcmp(name, "glGetError") == 0) return reinterpret_cast<void*>(&fake_get_error);
  if (std::strcmp(name, "glClearDepth") == 0) return reinterpret_cast<void*>(&fake_clear_depth);
  return nullptr;
}

TEST(DarwinOpenGL, ExportsTheImportedAndLookedUpFunctions) {
  const loader::HostLibrary library = make_opengl();
  for (const char* name : {"_glGetString", "_glViewport", "_glGenBuffers", "_glGetInteger64i_v", "_glFramebufferTexture"}) {
    EXPECT_TRUE(library.find(name)) << name;
  }
}

TEST(DarwinOpenGL, UnboundFunctionsReturnZeroThenForwardArguments) {
  const loader::HostLibrary library = make_opengl();
  const auto get_error = reinterpret_cast<int (*)()>(*library.find("_glGetError"));
  const auto clear_depth = reinterpret_cast<double (*)(double, int)>(*library.find("_glClearDepth"));
  bind_opengl([](const char*) -> void* { return nullptr; });
  EXPECT_EQ(get_error(), 0);
  bind_opengl(lookup);
  EXPECT_EQ(get_error(), 0x505);
  EXPECT_DOUBLE_EQ(clear_depth(1.5, 4), 6.0);
}

}  // namespace
}  // namespace nightcap::darwin
