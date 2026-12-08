// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/vulkan_gpus.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace nightcap::settings {
namespace {

class VulkanGpuSourceTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = std::filesystem::temp_directory_path() / ("nightcap-gpus-" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir_);
    }
    void TearDown() override { std::filesystem::remove_all(dir_); }

    // A stand-in launcher: checks it was asked for --list-gpus, then runs `body`.
    std::filesystem::path Helper(const std::string& body) {
        const std::filesystem::path path = dir_ / "launcher";
        std::ofstream(path) << "#!/bin/sh\n[ \"$*\" = \"--list-gpus\" ] || { echo \"asked: $*\" >&2; exit 2; }\n"
                            << body;
        std::filesystem::permissions(path, std::filesystem::perms::owner_all);
        return path;
    }

    std::filesystem::path dir_;
};

TEST_F(VulkanGpuSourceTest, ReadsEachLineTheHelperPrints) {
    const auto gpus = MakeVulkanGpuSource(Helper("printf 'NVIDIA GeForce RTX 4090@aa\\tNVIDIA GeForce RTX 4090\\n'\n"
                                                 "printf 'AMD Radeon 780M@bb\\tAMD Radeon 780M (PCI 0c:00.0)\\n'\n"
                                                 "echo '  [vulkan] NVIDIA driver kept loaded for the process' >&2\n"))
                          ->List();
    ASSERT_TRUE(gpus) << gpus.error().message;
    ASSERT_EQ(gpus->size(), 2U);
    EXPECT_EQ((*gpus)[0].value, "NVIDIA GeForce RTX 4090@aa");
    EXPECT_EQ((*gpus)[0].label, "NVIDIA GeForce RTX 4090");
    EXPECT_EQ((*gpus)[1].label, "AMD Radeon 780M (PCI 0c:00.0)");
}

TEST_F(VulkanGpuSourceTest, NoGpusIsAnEmptyList) {
    const auto gpus = MakeVulkanGpuSource(Helper("exit 0\n"))->List();
    ASSERT_TRUE(gpus);
    EXPECT_TRUE(gpus->empty());
}

TEST_F(VulkanGpuSourceTest, AFailureCarriesTheHelpersLastLine) {
    const auto gpus =
        MakeVulkanGpuSource(Helper("echo noise >&2\necho 'Vulkan did not start (VkResult -9)' >&2\nexit 1\n"))->List();
    ASSERT_FALSE(gpus);
    EXPECT_EQ(gpus.error().message, "Vulkan did not start (VkResult -9)");
}

TEST_F(VulkanGpuSourceTest, AMissingHelperFails) { EXPECT_FALSE(MakeVulkanGpuSource(dir_ / "nowhere")->List()); }

}
}
