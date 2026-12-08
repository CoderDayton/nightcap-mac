// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_UTIL_H_
#define NIGHTCAP_UPDATE_UTIL_H_

#include <sys/types.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "nightcap/base/result.h"

namespace nightcap::update {

using Path = std::filesystem::path;

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;

enum class FaultAction { kNone, kFail, kCrash };

using FaultHook = std::function<FaultAction(std::string_view point)>;
void SetFaultHook(FaultHook hook);
bool Crashed();
void ResetCrashed();
bool FaultAt(std::string_view point);

using FreeSpaceFunction = std::function<std::optional<std::uint64_t>(const Path& directory)>;
void SetFreeSpaceFunction(FreeSpaceFunction function);
Result<void> RequireFreeSpace(const Path& directory, std::uint64_t needed_bytes);

class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void Update(const void* data, std::size_t size);
    void Update(std::string_view text) { Update(text.data(), text.size()); }
    std::string FinishHex();

private:
    void* context_;
};

std::string Sha256Hex(std::string_view bytes);
Result<std::string> Sha256File(const Path& path, std::uint64_t* size = nullptr);

bool IsLowerHex(std::string_view text, std::size_t length);
bool IsPayloadIdToken(std::string_view text);
std::string ToLower(std::string_view text);

Result<std::optional<std::string>> ReadFileIfExists(const Path& path, std::uint64_t limit);
Result<std::string> ReadFileBounded(const Path& path, std::uint64_t limit);
Result<std::optional<nlohmann::json>> ReadJsonIfExists(const Path& path, std::uint64_t limit);
Result<nlohmann::json> ParseJsonObject(std::string_view text, const std::string& what);
std::string DumpJson(const nlohmann::json& value);

std::int64_t NowEpoch();
std::string UtcTimestamp(std::int64_t epoch);
std::uint64_t MonotonicNanoseconds();

Result<void> MakeDirectories(const Path& path, mode_t mode);
Result<void> SyncDirectory(const Path& directory);
Result<void> RemoveTreeWritable(const Path& path, std::uint64_t* freed_bytes = nullptr);

bool TraceEnabled();
void Log(const std::string& line);
std::string StrError(int error_number);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_UTIL_H_
