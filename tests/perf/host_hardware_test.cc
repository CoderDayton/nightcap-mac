// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/host_hardware.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>

#include "../instance/fixtures.h"

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;
using instance::testing::put;
using instance::testing::TempDir;

constexpr std::uint64_t kMebibyte = 1024 * 1024;

constexpr std::string_view kPciIds =
    "# pci.ids\n"
    "#\tcomment\n"
    "\n"
    "10de  NVIDIA Corporation\n"
    "\t1402  GM206 [GeForce GTX 950]\n"
    "\t\t1043 8547  Sub device ignored\n"
    "\t1c82  GP107 [GeForce GTX 1050 Ti]\n"
    "1002  Advanced Micro Devices, Inc. [AMD/ATI]\n"
    "\t73bf  Navi 21 [Radeon RX 6800/6800 XT / 6900 XT]\n"
    "8086  Intel Corporation\n"
    "C 03  Display controller\n"
    "\t00  VGA compatible controller\n";

class HostHardwareTest : public ::testing::Test {
protected:
    const fs::path& root() const { return temp_.path(); }

    void write(std::string_view relative, std::string_view bytes) {
        const fs::path path = root() / relative;
        fs::create_directories(path.parent_path());
        put(path, bytes);
    }

    fs::path device(std::string_view name) {
        const fs::path path = root() / "sys/devices/pci0000:00" / name;
        fs::create_directories(path);
        return path;
    }

    void link_drm(std::string_view entry, const fs::path& target) {
        const fs::path folder = root() / "sys/class/drm" / entry;
        fs::create_directories(folder);
        fs::create_symlink(target, folder / "device");
    }

    void link_driver(const fs::path& device_path, std::string_view driver) {
        const fs::path target = root() / "sys/bus/pci/drivers" / driver;
        fs::create_directories(target);
        fs::create_symlink(target, device_path / "driver");
    }

    void pci_device(const fs::path& device_path, std::string_view vendor, std::string_view id) {
        put(device_path / "vendor", vendor);
        put(device_path / "device", id);
    }

    TempDir temp_;
};

TEST_F(HostHardwareTest, AnEmptyTreeIsUnknown) {
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.cpu_model, "unknown");
    EXPECT_EQ(hardware.memory_bytes, 0u);
    EXPECT_EQ(hardware.memory_text(), "unknown");
    EXPECT_EQ(hardware.graphics.devices, "unknown");
    EXPECT_EQ(hardware.graphics.drivers, "unknown");
}

TEST_F(HostHardwareTest, TheFirstModelNameWins) {
    write("proc/cpuinfo",
          "processor\t: 0\nHardware\t: Board\nmodel name\t: Intel(R) Pentium(R) CPU G4560 @ 3.50GHz  \n"
          "processor\t: 1\nmodel name\t: Other\n");
    EXPECT_EQ(read_host_hardware(root()).cpu_model, "Intel(R) Pentium(R) CPU G4560 @ 3.50GHz");
}

TEST_F(HostHardwareTest, HardwareOrProcessorIsTheFallback) {
    write("proc/cpuinfo", "processor\t: 0\nProcessor\t: AArch64 Processor rev 4\nHardware\t: Qualcomm\n");
    EXPECT_EQ(read_host_hardware(root()).cpu_model, "AArch64 Processor rev 4");
    write("proc/cpuinfo", "processor\t: 0\nHardware\t: Qualcomm Technologies\nProcessor\t: Later\n");
    EXPECT_EQ(read_host_hardware(root()).cpu_model, "Qualcomm Technologies");
}

TEST_F(HostHardwareTest, TheSocMachineIsTheLastFallback) {
    write("proc/cpuinfo", "processor\t: 0\nBogoMIPS\t: 48.00\n");
    write("sys/devices/soc0/machine", "Raspberry Pi 4\nsecond line\n");
    EXPECT_EQ(read_host_hardware(root()).cpu_model, "Raspberry Pi 4");
}

TEST_F(HostHardwareTest, StringsAreSanitised) {
    write("proc/cpuinfo", "model name\t:  \"Quoted\"\tCPU\x01name \x7f \n");
    EXPECT_EQ(read_host_hardware(root()).cpu_model, "Quoted  CPU name");
}

TEST_F(HostHardwareTest, ReadsTheMemoryTotal) {
    write("proc/meminfo", "MemTotal:        8058476 kB\nMemFree:  12 kB\n");
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.memory_bytes, 8058476ull * 1024);
    EXPECT_EQ(hardware.memory_text(), "7870MiB");
}

TEST_F(HostHardwareTest, MissingOrOverflowingMemoryIsZero) {
    write("proc/meminfo", "MemFree:  12 kB\n");
    EXPECT_EQ(read_host_hardware(root()).memory_bytes, 0u);
    write("proc/meminfo",
          "MemTotal: " + std::to_string(std::numeric_limits<std::uint64_t>::max() / 1024 + 1) + " kB\n");
    EXPECT_EQ(read_host_hardware(root()).memory_bytes, 0u);
    write("proc/meminfo", "MemTotal: 99999999999999999999999 kB\n");
    EXPECT_EQ(read_host_hardware(root()).memory_bytes, 0u);
}

TEST(HostHardwareMemoryTextTest, RoundsToTheNearestMebibyte) {
    HostHardware hardware;
    hardware.memory_bytes = kMebibyte;
    EXPECT_EQ(hardware.memory_text(), "1MiB");
    hardware.memory_bytes = kMebibyte + kMebibyte / 2 - 1;
    EXPECT_EQ(hardware.memory_text(), "1MiB");
    hardware.memory_bytes = kMebibyte + kMebibyte / 2;
    EXPECT_EQ(hardware.memory_text(), "2MiB");
    hardware.memory_bytes = 1;
    EXPECT_EQ(hardware.memory_text(), "0MiB");
}

TEST_F(HostHardwareTest, NamesAGpuFromPciIds) {
    write("usr/share/hwdata/pci.ids", kPciIds);
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x10de\n", "0x1402\n");
    link_driver(gpu, "nvidia");
    link_drm("renderD128", gpu);
    link_drm("card0", gpu);
    link_drm("card0-HDMI-A-1", gpu);
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.graphics.devices, "NVIDIA Corporation GM206 [GeForce GTX 950]");
    EXPECT_EQ(hardware.graphics.drivers, "nvidia");
}

TEST_F(HostHardwareTest, ListsSeveralDevicesSortedAndOnce) {
    write("usr/share/misc/pci.ids", kPciIds);
    const fs::path nvidia = device("0000:01:00.0");
    pci_device(nvidia, "0X10DE", "1C82");
    link_driver(nvidia, "nouveau");
    const fs::path amd = device("0000:03:00.0");
    pci_device(amd, "1002", "0x73bf");
    put(amd / "uevent", "PCI_ID=1002:73BF\nDRIVER=amdgpu\n");
    link_drm("renderD129", amd);
    link_drm("renderD128", nvidia);
    link_drm("renderD130", nvidia);
    link_drm("card0", amd);
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.graphics.devices,
              "NVIDIA Corporation GP107 [GeForce GTX 1050 Ti]; "
              "Advanced Micro Devices, Inc. [AMD/ATI] Navi 21 [Radeon RX 6800/6800 XT / 6900 XT]");
    EXPECT_EQ(hardware.graphics.drivers, "nouveau; amdgpu");
}

TEST_F(HostHardwareTest, CardsAreUsedWithoutRenderNodes) {
    const fs::path gpu = device("0000:00:02.0");
    put(gpu / "product_name", "Custom \"GPU\"\nsecond\n");
    link_driver(gpu, "i915");
    link_drm("card1", gpu);
    link_drm("card1-DP-1", device("connector"));
    link_drm("controlD64", device("control"));
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.graphics.devices, "Custom  GPU");
    EXPECT_EQ(hardware.graphics.drivers, "i915");
}

TEST_F(HostHardwareTest, TheFirstExistingPciIdsFileIsUsed) {
    write("usr/share/pci.ids", "10de  Last Choice\n\t1402  Last Device\n");
    write("usr/share/misc/pci.ids", "10de  Middle Choice\n\t1402  Middle Device\n");
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x10de", "0x1402");
    link_drm("renderD128", gpu);
    EXPECT_EQ(read_host_hardware(root()).graphics.devices, "Middle Choice Middle Device");
}

TEST_F(HostHardwareTest, AnUnknownDeviceKeepsTheVendor) {
    write("usr/share/hwdata/pci.ids", kPciIds);
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x8086", "0x46a6");
    link_drm("renderD128", gpu);
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.graphics.devices, "Intel Corporation device 46a6");
    EXPECT_EQ(hardware.graphics.drivers, "unknown");
}

TEST_F(HostHardwareTest, AnUnknownVendorFallsBackToABuiltInName) {
    struct Case {
        std::string_view vendor;
        std::string_view name;
    };
    const Case cases[] = {{"1002", "AMD"},    {"10de", "NVIDIA"},   {"8086", "Intel"},
                          {"13b5", "Arm"},    {"5143", "Qualcomm"}, {"14e4", "Broadcom"},
                          {"1af4", "Virtio"}, {"15ad", "VMware"},   {"abcd", "PCI abcd"}};
    for (const Case& test : cases) {
        TempDir temp;
        const fs::path gpu = temp.path() / "sys/devices/gpu";
        fs::create_directories(gpu);
        put(gpu / "vendor", "0x" + std::string(test.vendor));
        put(gpu / "device", "0x0001");
        fs::create_directories(temp.path() / "sys/class/drm/renderD128");
        fs::create_symlink(gpu, temp.path() / "sys/class/drm/renderD128/device");
        EXPECT_EQ(read_host_hardware(temp.path()).graphics.devices, std::string(test.name) + " device 0001");
    }
}

TEST_F(HostHardwareTest, PciIdsVendorWithoutTheDeviceUsesTheVendorName) {
    write("usr/share/hwdata/pci.ids", kPciIds);
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x1002", "0x9999");
    link_drm("renderD128", gpu);
    EXPECT_EQ(read_host_hardware(root()).graphics.devices, "Advanced Micro Devices, Inc. [AMD/ATI] device 9999");
}

TEST_F(HostHardwareTest, ClassLinesAreNotDevices) {
    write("usr/share/hwdata/pci.ids", kPciIds);
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x8086", "0x0000");
    link_drm("renderD128", gpu);
    EXPECT_EQ(read_host_hardware(root()).graphics.devices, "Intel Corporation device 0000");
}

TEST_F(HostHardwareTest, NoIdsUsesTheDriver) {
    const fs::path gpu = device("platform-gpu");
    put(gpu / "uevent", "OF_NAME=gpu\nDRIVER=panfrost\n");
    link_drm("renderD128", gpu);
    const fs::path odd = device("odd-ids");
    pci_device(odd, "nvidia", "0x12345");
    link_driver(odd, "simpledrm");
    link_drm("renderD129", odd);
    const HostHardware hardware = read_host_hardware(root());
    EXPECT_EQ(hardware.graphics.devices, "panfrost; simpledrm");
    EXPECT_EQ(hardware.graphics.drivers, "panfrost; simpledrm");
}

TEST_F(HostHardwareTest, AVendorWithAMalformedDeviceIdIsJustTheVendor) {
    const fs::path gpu = device("0000:01:00.0");
    pci_device(gpu, "0x10de", "zzzz");
    link_drm("renderD128", gpu);
    EXPECT_EQ(read_host_hardware(root()).graphics.devices, "NVIDIA");
}

TEST_F(HostHardwareTest, EntriesWithoutADeviceAreSkipped) {
    fs::create_directories(root() / "sys/class/drm/renderD128");
    EXPECT_EQ(read_host_hardware(root()).graphics.devices, "unknown");
}

TEST(HostHardwareCacheTest, ReturnsTheSameObject) { EXPECT_EQ(&host_hardware(), &host_hardware()); }

TEST(HostHardwareCacheTest, TheMemoryOnlyReadMatchesTheFullRead) {
    EXPECT_EQ(host_memory_bytes(), host_hardware().memory_bytes);
}

TEST(TextureBudgetTest, Boundaries) {
    EXPECT_EQ(texture_budget_bytes(0), 0u);
    EXPECT_EQ(texture_budget_bytes(2048 * kMebibyte - 1), 0u);
    EXPECT_EQ(texture_budget_bytes(2048 * kMebibyte), 256 * kMebibyte);
    EXPECT_EQ(texture_budget_bytes(4096 * kMebibyte), 512 * kMebibyte);
    EXPECT_EQ(texture_budget_bytes(8192 * kMebibyte), 1024 * kMebibyte);
    EXPECT_EQ(texture_budget_bytes(12288 * kMebibyte), 1536 * kMebibyte);
    EXPECT_EQ(texture_budget_bytes(65536 * kMebibyte), 1536 * kMebibyte);
}

}
}
