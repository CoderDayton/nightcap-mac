// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/host_vulkan_drivers.h"

#include <dlfcn.h>
#include <gtest/gtest.h>
#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;

const fs::path kDriver = NIGHTCAP_TEST_DRIVER;
const fs::path kDepDir = NIGHTCAP_TEST_DRIVER_DEP_DIR;
const std::string kDepName = NIGHTCAP_TEST_DRIVER_DEP_NAME;

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

std::string Manifest(const std::string& library) {
    return R"({"file_format_version":"1.0.1","ICD":{"library_path":")" + library + R"(","api_version":"1.3.0"}})";
}

bool Has(const std::vector<fs::path>& list, const fs::path& item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

class HostVulkanDriversTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = fs::temp_directory_path() / ("nightcap-host-drivers-" + std::to_string(::getpid()) + "-" +
                                             ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(root_);
        fs::create_directories(root_);
    }
    void TearDown() override {
        for (const auto& [name, value] : saved_) {
            if (value) {
                setenv(name.c_str(), value->c_str(), 1);
            } else {
                unsetenv(name.c_str());
            }
        }
        fs::remove_all(root_);
    }
    void Set(const std::string& name, const std::optional<std::string>& value) {
        if (!saved_.contains(name)) {
            const char* old = std::getenv(name.c_str());
            saved_[name] = old != nullptr ? std::optional<std::string>(old) : std::nullopt;
        }
        if (value) {
            setenv(name.c_str(), value->c_str(), 1);
        } else {
            unsetenv(name.c_str());
        }
    }

    fs::path root_;
    std::map<std::string, std::optional<std::string>> saved_;
};

TEST_F(HostVulkanDriversTest, LdSoConfFollowsIncludesAndEndsWithTheStandardFolders) {
    Write(root_ / "ld.so.conf", "include conf.d/*.conf\n/opt/a  # comment\nhwcap 1 nosegneg\n");
    Write(root_ / "conf.d" / "llvm.conf", "/usr/lib/llvm/22/lib64, /opt/b:/opt/c\n");
    const std::vector<fs::path> directories = HostLibraryDirectories(root_ / "ld.so.conf");
    ASSERT_GE(directories.size(), 4u);
    EXPECT_EQ(directories[0], "/usr/lib/llvm/22/lib64");
    EXPECT_EQ(directories[1], "/opt/b");
    EXPECT_EQ(directories[2], "/opt/c");
    EXPECT_EQ(directories[3], "/opt/a");
    EXPECT_TRUE(Has(directories, "/usr/lib64"));
    EXPECT_TRUE(Has(directories, "/usr/lib"));
    EXPECT_EQ(std::count(directories.begin(), directories.end(), fs::path("/usr/lib")), 1);
}

TEST_F(HostVulkanDriversTest, AMissingLdSoConfStillGivesTheStandardFolders) {
    const std::vector<fs::path> directories = HostLibraryDirectories(root_ / "none.conf");
    EXPECT_TRUE(Has(directories, "/usr/lib"));
    EXPECT_TRUE(Has(directories, "/usr/lib64"));
}

TEST_F(HostVulkanDriversTest, ManifestLibraryPathsResolveAsTheLoaderDoes) {
    Write(root_ / "abs.json", Manifest("/usr/lib64/libvulkan_radeon.so"));
    Write(root_ / "bare.json", Manifest("libGLX_nvidia.so.0"));
    Write(root_ / "rel.json", Manifest("../lib/libvulkan_intel.so"));
    Write(root_ / "broken.json", "{\"ICD\":");
    EXPECT_EQ(VulkanDriverLibrary(root_ / "abs.json"), "/usr/lib64/libvulkan_radeon.so");
    EXPECT_EQ(VulkanDriverLibrary(root_ / "bare.json"), "libGLX_nvidia.so.0");
    EXPECT_EQ(VulkanDriverLibrary(root_ / "rel.json"), (root_ / "../lib/libvulkan_intel.so").string());
    EXPECT_EQ(VulkanDriverLibrary(root_ / "broken.json"), "");
    EXPECT_EQ(VulkanDriverLibrary(root_ / "missing.json"), "");
}

TEST_F(HostVulkanDriversTest, DriverFilesReplaceTheSearchAndAcceptFolders) {
    Write(root_ / "one.json", Manifest("a.so"));
    Write(root_ / "dir" / "two.json", Manifest("b.so"));
    Write(root_ / "dir" / "notes.txt", "");
    Write(root_ / "data" / "vulkan" / "icd.d" / "searched.json", Manifest("c.so"));
    Set("VK_DRIVER_FILES", (root_ / "one.json").string() + ":" + (root_ / "dir").string());
    Set("VK_ICD_FILENAMES", std::nullopt);
    Set("XDG_DATA_DIRS", (root_ / "data").string());
    const std::vector<fs::path> manifests = VulkanDriverManifests();
    EXPECT_EQ(manifests, (std::vector<fs::path>{root_ / "one.json", root_ / "dir" / "two.json"}));
}

TEST_F(HostVulkanDriversTest, WithoutDriverFilesTheXdgFoldersAndAddedFilesAreSearched) {
    Write(root_ / "data" / "vulkan" / "icd.d" / "data.json", Manifest("a.so"));
    Write(root_ / "config" / "vulkan" / "icd.d" / "config.json", Manifest("b.so"));
    Write(root_ / "home" / "vulkan" / "icd.d" / "home.json", Manifest("c.so"));
    Write(root_ / "added.json", Manifest("d.so"));
    Set("VK_DRIVER_FILES", std::nullopt);
    Set("VK_ICD_FILENAMES", std::nullopt);
    Set("XDG_DATA_DIRS", (root_ / "data").string());
    Set("XDG_CONFIG_DIRS", (root_ / "config").string());
    Set("XDG_DATA_HOME", (root_ / "home").string());
    Set("VK_ADD_DRIVER_FILES", (root_ / "added.json").string());
    const std::vector<fs::path> manifests = VulkanDriverManifests();
    EXPECT_TRUE(Has(manifests, root_ / "data" / "vulkan" / "icd.d" / "data.json"));
    EXPECT_TRUE(Has(manifests, root_ / "config" / "vulkan" / "icd.d" / "config.json"));
    EXPECT_TRUE(Has(manifests, root_ / "home" / "vulkan" / "icd.d" / "home.json"));
    EXPECT_TRUE(Has(manifests, root_ / "added.json"));
}

TEST_F(HostVulkanDriversTest, ADriverWithAHiddenDependencyFailsWithoutItsFolder) {
    const DriverCheck check = CheckVulkanDriver(kDriver.string(), {});
    EXPECT_EQ(check.outcome, DriverCheck::Outcome::kFails);
    EXPECT_NE(check.error.find(kDepName), std::string::npos) << check.error;
    EXPECT_TRUE(check.preloads.empty());
}

TEST_F(HostVulkanDriversTest, ADriverWithAHiddenDependencyLoadsOnceItsFolderIsSearched) {
    const DriverCheck check = CheckVulkanDriver(kDriver.string(), {root_ / "empty", kDepDir});
    EXPECT_EQ(check.outcome, DriverCheck::Outcome::kLoads) << check.error;
    EXPECT_EQ(check.preloads, (std::vector<std::string>{(kDepDir / kDepName).string()}));
    EXPECT_EQ(dlopen(kDepName.c_str(), RTLD_NOW | RTLD_NOLOAD), nullptr) << "the check ran in a child";
}

TEST_F(HostVulkanDriversTest, AMissingDriverFails) {
    const DriverCheck check = CheckVulkanDriver((root_ / "absent.so").string(), {kDepDir});
    EXPECT_EQ(check.outcome, DriverCheck::Outcome::kFails);
}

// Before the preload test: both look at what this process has loaded.
TEST_F(HostVulkanDriversTest, OutsideTheAppImageNothingIsChecked) {
    Write(root_ / "driver.json", Manifest(kDriver.string()));
    Set("SHARUN_DIR", std::nullopt);
    Set("VK_DRIVER_FILES", (root_ / "driver.json").string());
    PrepareHostVulkanDrivers();
    EXPECT_EQ(dlopen(kDepName.c_str(), RTLD_NOW | RTLD_NOLOAD), nullptr);
}

TEST_F(HostVulkanDriversTest, PreloadingLetsTheLoaderOpenTheDriverByItself) {
    Write(root_ / "driver.json", Manifest(kDriver.string()));
    ASSERT_EQ(dlopen(kDriver.c_str(), RTLD_NOW | RTLD_NOLOAD), nullptr);
    EXPECT_EQ(PreloadVulkanDriverDependencies({root_ / "driver.json"}, {kDepDir}), 1);
    EXPECT_NE(dlopen(kDepName.c_str(), RTLD_NOW | RTLD_NOLOAD), nullptr);
    EXPECT_NE(dlopen(kDriver.c_str(), RTLD_NOW | RTLD_LOCAL), nullptr) << dlerror();
}

}  // namespace
}  // namespace nightcap::graphics
