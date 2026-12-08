// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The servers you played on, newest first, in <state>/servers.json (0600). The
// game adds one once it starts playing; the launcher fills in names and drops
// closed ones. Both write under a lock and replace the file whole.

#pragma once

#include <chrono>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/session/server_status.h"

namespace nightcap::session {

struct PastServer {
  std::int64_t place_id = 0;
  std::string job_id{};
  bool public_server = false;
  std::int64_t last_played = 0;
  std::string place_name{};
  std::string icon_url{};
  std::string region{};
  // The file is 0600 because of these codes.
  std::string join_type{};
  std::string access_code{};
  std::string link_code{};

  friend bool operator==(const PastServer&, const PastServer&) = default;
};

using ServerList = std::vector<PastServer>;

std::filesystem::path ServerHistoryFile(const std::filesystem::path& state_root);
ServerList ReadServerHistory(const std::filesystem::path& file);

// Replaces the entry with the same job id (or, without one, the same place) and
// keeps its name, icon and region when `server` has none; the list is cut to `keep`.
void AddServer(ServerList& list, PastServer server, std::size_t keep);

Result<void> UpdateServerHistory(const std::filesystem::path& file, const std::function<void(ServerList&)>& change);

// A party, voice or team-test join has nothing to repeat: the link opens the place.
std::string RejoinLink(const PastServer& server);
bool CanRejoin(const PastServer& server);

// Only roblox.com and roblox:// links; codes outside [A-Za-z0-9_-] are refused.
std::optional<std::string> JoinLink(std::string_view typed);

// The code of a private server's share link, roblox.com/share?code=<code>&type=Server. It names no place, so
// it joins only through ResolveServerShare.
std::optional<std::string> ServerShareCode(std::string_view typed);

struct SignedInReply {
  long status = 0;
  std::string body;
  // The x-csrf-token Roblox sends with a 403, for the one retry it allows.
  std::string csrf_token;
};
// A JSON POST sent with the Roblox sign-in; `csrf_token` is empty on the first try.
using PostSignedIn = std::function<Result<SignedInReply>(const std::string& url, const std::string& body,
                                                         const std::string& csrf_token,
                                                         const std::atomic<bool>& cancel)>;

// As roblox.com's share page does it: the code gives a universe and link code, the universe its root place.
Result<std::string> ResolveServerShare(std::string_view code, const PostSignedIn& post, const FetchText& fetch,
                                       const std::atomic<bool>& cancel);

// Time in game per place, in <state>/play_time.json (0600), kept apart from the
// server list so it outlasts the servers that fall off it.
struct PlayTime {
  std::int64_t seconds = 0;
  std::int64_t last_played = 0;
};

using PlayTimes = std::map<std::int64_t, PlayTime>;

inline constexpr std::size_t kPlayTimeKeep = 500;

std::filesystem::path PlayTimeFile(const std::filesystem::path& state_root);
PlayTimes ReadPlayTime(const std::filesystem::path& file);
Result<void> AddPlayTime(const std::filesystem::path& file, std::int64_t place_id, std::int64_t seconds,
                         std::int64_t now);
Result<void> ClearPlayTime(const std::filesystem::path& file);

// Counts time in one place at a time. Each lap hands over whole seconds and keeps
// the remainder, so laps add up to the time played.
class PlayClock {
 public:
  using Clock = std::chrono::steady_clock;
  struct Lap {
    std::int64_t place_id = 0;
    std::int64_t seconds = 0;
  };
  static constexpr std::chrono::minutes kSaveEvery{5};

  // A count already running is ended and returned.
  std::optional<Lap> Start(std::int64_t place_id, Clock::time_point now);
  std::optional<Lap> Stop(Clock::time_point now);
  // The time so far, once kSaveEvery has passed since the last lap; counting goes on.
  std::optional<Lap> Due(Clock::time_point now);
  bool running() const { return place_ > 0; }

 private:
  std::optional<Lap> Take(Clock::time_point now);

  std::int64_t place_ = 0;
  Clock::time_point since_{};
};

}
