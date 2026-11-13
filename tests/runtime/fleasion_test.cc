// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/fleasion.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace nightcap::runtime {
namespace {

int LoopbackSocket(bool listening) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  EXPECT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)), 0);
  if (listening) {
    EXPECT_EQ(listen(fd, 1), 0);
  }
  return fd;
}

int BoundPort(int fd) {
  sockaddr_in address{};
  socklen_t length = sizeof(address);
  EXPECT_EQ(getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length), 0);
  return ntohs(address.sin_port);
}

TEST(FleasionTest, ProxyIsReachableWhenSomethingListens) {
  const int fd = LoopbackSocket(true);
  EXPECT_TRUE(FleasionProxyReachable(BoundPort(fd), 500));
  close(fd);
}

TEST(FleasionTest, ProxyIsUnreachableWhenNothingListens) {
  const int fd = LoopbackSocket(false);
  const int port = BoundPort(fd);
  EXPECT_FALSE(FleasionProxyReachable(port, 500));
  close(fd);
}

TEST(FleasionTest, ProxyIsUnreachableOnAPortThatIsOutOfRange) {
  EXPECT_FALSE(FleasionProxyReachable(0, 100));
  EXPECT_FALSE(FleasionProxyReachable(-1, 100));
  EXPECT_FALSE(FleasionProxyReachable(65536, 100));
}

class MapEnvironment final : public Environment {
 public:
  explicit MapEnvironment(std::map<std::string, std::string, std::less<>> values = {}) : values_(std::move(values)) {}
  std::optional<std::string> Get(std::string_view name) const override {
    const auto it = values_.find(name);
    return it == values_.end() ? std::nullopt : std::optional<std::string>(it->second);
  }

 private:
  std::map<std::string, std::string, std::less<>> values_;
};

class SoberInstallTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = std::filesystem::path(::testing::TempDir()) / ("fleasion_sober_" + std::to_string(getpid()));
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(root_ / "home");
    std::filesystem::create_directories(root_ / "system");
  }
  void TearDown() override { std::filesystem::remove_all(root_); }

  static void Deploy(const std::filesystem::path& flatpak_root) {
    std::filesystem::create_directories(flatpak_root / "app/org.vinegarhq.Sober/current/active");
  }

  std::optional<bool> Installed(const MapEnvironment& environment = MapEnvironment()) const {
    return SoberInstalled(environment, root_ / "home", root_ / "system");
  }

  std::filesystem::path root_;
};

TEST_F(SoberInstallTest, IsMissingWhenNoFlatpakHasIt) { EXPECT_EQ(Installed(), std::optional<bool>(false)); }

TEST_F(SoberInstallTest, IsFoundInTheSystemInstallation) {
  Deploy(root_ / "system");
  EXPECT_EQ(Installed(), std::optional<bool>(true));
}

TEST_F(SoberInstallTest, IsFoundInTheUserInstallation) {
  Deploy(root_ / "home/.local/share/flatpak");
  EXPECT_EQ(Installed(), std::optional<bool>(true));
}

TEST_F(SoberInstallTest, IsUnknownInsideNightcapsFlatpak) {
  EXPECT_EQ(Installed(MapEnvironment({{"FLATPAK_ID", "io.github.CoderDayton.nightcap-next"}})), std::nullopt);
}

}  // namespace
}  // namespace nightcap::runtime
