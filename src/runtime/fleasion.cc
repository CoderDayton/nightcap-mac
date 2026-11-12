// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/fleasion.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>

namespace nightcap::runtime {

bool FleasionProxyReachable(int port, int timeout_ms) {
  if (port < 1 || port > 65535) return false;
  const int descriptor =
      socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  // No socket to probe with says nothing about Fleasion.
  if (descriptor < 0) return true;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bool reachable = false;
  if (connect(descriptor, reinterpret_cast<sockaddr*>(&address),
              sizeof(address)) == 0) {
    reachable = true;
  } else if (errno == EINPROGRESS) {
    pollfd wait{descriptor, POLLOUT, 0};
    int error = 0;
    socklen_t length = sizeof(error);
    int ready;
    do {
      ready = poll(&wait, 1, timeout_ms);
    } while (ready < 0 && errno == EINTR);
    reachable = ready > 0 &&
                getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
                error == 0;
  }
  close(descriptor);
  return reachable;
}

std::optional<bool> SoberInstalled(const Environment& environment, const std::filesystem::path& home,
                                   const std::filesystem::path& system_flatpak) {
  if (environment.HasNonEmpty("FLATPAK_ID")) return std::nullopt;
  for (const auto& root : {system_flatpak, home / ".local/share/flatpak"}) {
    std::error_code error;
    if (std::filesystem::is_directory(root / "app/org.vinegarhq.Sober/current/active", error)) return true;
  }
  return false;
}

}  // namespace nightcap::runtime
