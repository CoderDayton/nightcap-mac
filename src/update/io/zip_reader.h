// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ZIP_READER_H_
#define NIGHTCAP_UPDATE_ZIP_READER_H_

#include <functional>
#include <memory>

#include "nightcap/update/zip_archive.h"
#include "update/io/util.h"

namespace nightcap::update {

class ZipStream {
public:
    virtual ~ZipStream() = default;
    virtual Result<std::size_t> Read(void* buffer, std::size_t capacity) = 0;
};

using ZipVisitor = std::function<Result<void>(const ZipEntry& entry, ZipStream* stream)>;
using ZipWantsContents = std::function<bool(const ZipEntry& entry)>;

Result<void> ForEachZipEntry(const Path& archive, std::size_t maximum_entries, const ZipWantsContents& wants_contents,
                             const ZipVisitor& visitor, bool allow_symlinks = false);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ZIP_READER_H_
