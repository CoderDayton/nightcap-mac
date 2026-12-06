// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Stands in for a host Vulkan driver whose dependency sits outside every search path.
extern "C" int nightcap_test_driver_dep();
extern "C" int nightcap_test_driver() { return nightcap_test_driver_dep(); }
