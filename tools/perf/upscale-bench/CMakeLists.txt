# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(nightcap-upscale-bench main.cc scene.cc)
set_target_properties(nightcap-upscale-bench PROPERTIES OUTPUT_NAME upscale-bench)
target_link_libraries(nightcap-upscale-bench PRIVATE Nightcap::Upscale Nightcap::CompileOptions)
