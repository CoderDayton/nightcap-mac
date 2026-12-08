// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "nightcap/instance/instance_lock.h"
#include "nightcap/settings/services.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;
using test_support::WriteFile;

class ServicesTest : public ::testing::Test {
protected:
    CachePaths cache() const { return {scratch_.path() / "roblox", scratch_.path() / "roblox.lock"}; }
    test_support::ScratchDir scratch_;
};

TEST_F(ServicesTest, ClearingTheCacheSaysWhatItClearedOrWhyItCouldNot) {
    WriteFile(cache().roblox_data / "rbx-storage" / "a", std::string(1000, 'x'));
    WriteFile(cache().roblox_data / "ContentProvider_1" / "b", std::string(24, 'x'));
    WriteFile(cache().roblox_data / "keep.txt", "x");
    EXPECT_EQ(CacheBytes(cache()), 1024U);
    {
        Result<instance::InstanceLock> held = instance::InstanceLock::acquire(cache().lock_file);
        ASSERT_TRUE(held.has_value());
        Result<CacheClear> busy = ClearCache(cache(), std::nullopt);
        ASSERT_TRUE(busy.has_value());
        EXPECT_EQ(busy->status, CacheClearStatus::kClearing);
    }
    Result<CacheClear> cleared = ClearCache(cache(), std::nullopt);
    ASSERT_TRUE(cleared.has_value());
    EXPECT_EQ(cleared->status, CacheClearStatus::kCleared);
    EXPECT_EQ(cleared->bytes, 1024U);
    EXPECT_EQ(CacheBytes(cache()), 0U);
    EXPECT_TRUE(fs::exists(cache().roblox_data / "keep.txt"));
}

int Listen(int& port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), length) != 0 || ::listen(fd, 1) != 0 ||
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        return -1;
    }
    port = ntohs(address.sin_port);
    return fd;
}

TEST_F(ServicesTest, FleasionStatusFollowsModePortAndSober) {
    const test_support::MapEnvironment host;
    const test_support::MapEnvironment sandbox({{"FLATPAK_ID", "x"}});
    FleasionProbe probe{std::chrono::milliseconds(100), scratch_.path() / "home", scratch_.path() / "flatpak"};
    EXPECT_EQ(CheckFleasion({false, "env", 1}, host, probe).status, FleasionStatus::kOff);
    EXPECT_EQ(CheckFleasion({true, "hosts", 1}, host, probe).status, FleasionStatus::kNotChecked);
    EXPECT_EQ(CheckFleasion({true, "other", 1}, host, probe).status, FleasionStatus::kOff);
    int port = 0;
    const int listening = Listen(port);
    ASSERT_GE(listening, 0);
    const FleasionReport running = CheckFleasion({true, "env", port}, host, probe);
    EXPECT_EQ(running.status, FleasionStatus::kRunning);
    EXPECT_EQ(running.port, port);
    ::close(listening);
    EXPECT_EQ(CheckFleasion({true, "env", port}, host, probe).status, FleasionStatus::kNeedsSober);
    EXPECT_EQ(CheckFleasion({true, "env", port}, sandbox, probe).status, FleasionStatus::kNotRunning);
    fs::create_directories(probe.system_flatpak / "app/org.vinegarhq.Sober/current/active");
    EXPECT_EQ(CheckFleasion({true, "env", port}, host, probe).status, FleasionStatus::kNotRunning);
}

TEST_F(ServicesTest, FleasionSetupComesFromStoredValuesAndDefaults) {
    const FleasionSetup defaults = FleasionSetupFrom([](std::string_view) { return Value(); });
    EXPECT_FALSE(defaults.enabled);
    EXPECT_EQ(defaults.mode, "env");
    EXPECT_EQ(defaults.port, 58443);
    const FleasionSetup set = FleasionSetupFrom([](std::string_view key) -> Value {
        if (key == "integrations.fleasion.enabled") return true;
        if (key == "integrations.fleasion.proxy_port") return std::int64_t{9000};
        return {};
    });
    EXPECT_TRUE(set.enabled);
    EXPECT_EQ(set.port, 9000);
}

TEST_F(ServicesTest, WithoutAnInstanceDirNightcapIsNotRunningAndCannotRestart) {
    const RunningNightcap none(std::nullopt);
    EXPECT_FALSE(none.reachable());
    EXPECT_EQ(none.Probe().state, RunningState::kNotRunning);
    EXPECT_EQ(none.Restart(std::chrono::seconds(1)).error().message, "Nightcap is not running");
    std::stop_source stop;
    stop.request_stop();
    EXPECT_FALSE(none.Restart(std::chrono::seconds(1), stop.get_token()).has_value());
}

TEST_F(ServicesTest, DeviceRowsOfferTheirChoicesThenTheDevices) {
    const Setting* input = FindSetting("audio.input_device");
    ASSERT_NE(input, nullptr);
    const Result<std::vector<std::string>> devices =
        std::vector<std::string>{"Mic", "", "Twin", "Twin", "disabled", "USB: Headset (2)"};
    DeviceChoices choices = MakeDeviceChoices(*input, devices, "");
    std::vector<std::string> values;
    for (const DeviceOption& option : choices.options) values.push_back(option.value);
    EXPECT_EQ(values, (std::vector<std::string>{"default", "disabled", "Mic", "USB: Headset (2)"}));
    EXPECT_EQ(choices.options[1].label, "Off");
    EXPECT_EQ(MakeDeviceChoices(*input, devices, "Gone").options.back().mark, DeviceMark::kNotFound);
    EXPECT_EQ(MakeDeviceChoices(*input, devices, "Twin").options.back().mark, DeviceMark::kNotUnique);
    const DeviceOption number = MakeDeviceChoices(*input, devices, "id:42").options.back();
    EXPECT_EQ(number.mark, DeviceMark::kDeviceNumber);
    EXPECT_EQ(number.label, "42");
    const Setting* output = FindSetting("audio.output_device");
    EXPECT_EQ(MakeDeviceChoices(*output, devices, "id:42").options.back().mark, DeviceMark::kNotFound);
    EXPECT_EQ(MakeDeviceChoices(*input, devices, "Mic").options.size(), 4U);
    const DeviceChoices offline = MakeDeviceChoices(*output, fail("no audio"), "Speaker");
    EXPECT_EQ(offline.status, DeviceListStatus::kUnavailable);
    EXPECT_EQ(offline.options.back().mark, DeviceMark::kNone);
    EXPECT_EQ(DeviceKindOf(*input), DeviceKind::kInput);
}

TEST_F(ServicesTest, TheGpuRowOffersAutomaticThenEachGpu) {
    const Setting* gpu = FindSetting("graphics.gpu");
    ASSERT_NE(gpu, nullptr);
    EXPECT_EQ(gpu->control, Control::kDevice);
    EXPECT_EQ(DeviceKindOf(*gpu), DeviceKind::kGpu);
    const std::string a = "NVIDIA GeForce RTX 3060@0a1b2c3d4e5f60718293a4b5c6d7e8f9";
    const std::string b = "NVIDIA GeForce RTX 3060@ffeeddccbbaa99887766554433221100";
    const std::string amd = "AMD Radeon 780M@00000000000000000000000000000abc";
    const Result<std::vector<DeviceOption>> gpus = std::vector<DeviceOption>{
        {a, "NVIDIA GeForce RTX 3060 (PCI 01:00.0)"},
        {b, "NVIDIA GeForce RTX 3060 (PCI 02:00.0)"},
        {amd, "AMD Radeon 780M"}};
    std::vector<std::string> values;
    for (const DeviceOption& option : MakeGpuChoices(*gpu, gpus, "auto").options) values.push_back(option.value);
    EXPECT_EQ(values, (std::vector<std::string>{"auto", a, b, amd}));
    EXPECT_EQ(MakeGpuChoices(*gpu, gpus, b).options.size(), 4U);
    const DeviceOption gone =
        MakeGpuChoices(*gpu, gpus, "Intel Arc A770@11111111111111111111111111111111").options.back();
    EXPECT_EQ(gone.mark, DeviceMark::kNotFound);
    EXPECT_EQ(gone.label, "Intel Arc A770");
    // A swapped card of the same model is what the game uses.
    const DeviceOption swapped =
        MakeGpuChoices(*gpu, gpus, "NVIDIA GeForce RTX 3060@11111111111111111111111111111111").options.back();
    EXPECT_EQ(swapped.mark, DeviceMark::kSameModel);
    EXPECT_EQ(swapped.label, "NVIDIA GeForce RTX 3060");
    // Names typed by hand resolve as the game resolves them: whole, then in part.
    EXPECT_EQ(MakeGpuChoices(*gpu, gpus, "AMD Radeon 780M").options.back().mark, DeviceMark::kByName);
    EXPECT_EQ(MakeGpuChoices(*gpu, gpus, "780M").options.back().mark, DeviceMark::kByName);
    EXPECT_EQ(MakeGpuChoices(*gpu, gpus, "NVIDIA GeForce RTX 3060").options.back().mark, DeviceMark::kNotUnique);
    EXPECT_EQ(MakeGpuChoices(*gpu, gpus, "Arc").options.back().mark, DeviceMark::kNotFound);
    EXPECT_EQ(MakeGpuChoices(*gpu, fail("no Vulkan"), amd).status, DeviceListStatus::kUnavailable);
}

TEST_F(ServicesTest, LogsGiveTheirFolderAndABoundedTail) {
    const fs::path logs = scratch_.path() / "logs";
    EXPECT_FALSE(SessionLogs(logs).latest);
    EXPECT_FALSE(LatestLogTail(logs).has_value());
    WriteFile(logs / "sessions" / "s.log", std::string(5000, 'a') + "end\n");
    fs::create_symlink("sessions/s.log", logs / "latest.log");
    EXPECT_EQ(SessionLogs(logs).latest, fs::canonical(logs / "sessions" / "s.log"));
    Result<std::string> tail = LatestLogTail(logs, 100);
    ASSERT_TRUE(tail.has_value()) << tail.error().message;
    EXPECT_LE(tail->size(), 100U);
    EXPECT_TRUE(tail->ends_with("end\n"));
}

}
}
