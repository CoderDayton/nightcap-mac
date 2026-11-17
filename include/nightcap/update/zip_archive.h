// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ZIP_ARCHIVE_H_
#define NIGHTCAP_UPDATE_ZIP_ARCHIVE_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::update {

struct ZipEntry {
  std::string name;
  std::uint64_t uncompressed_size = 0;
  bool directory = false;
};

Result<std::vector<ZipEntry>> ListZipEntries(const std::filesystem::path& archive,
                                             std::size_t maximum_entries = 100000);
Result<void> ExtractZipEntry(const std::filesystem::path& archive, std::string_view entry,
                             const std::filesystem::path& destination, std::size_t maximum_bytes);
bool IsSafeArchivePath(std::string_view path);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ZIP_ARCHIVE_H_
