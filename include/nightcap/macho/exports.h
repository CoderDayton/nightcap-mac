// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/macho/image.h"
#include "nightcap/macho/result.h"

namespace nightcap::macho {

enum class ExportKind { kRegular, kThreadLocal, kAbsolute };

struct Reexport {
  int library_ordinal = 0;
  std::string imported_name;  // empty means the same name
};

struct Export {
  std::string name;
  ExportKind kind = ExportKind::kRegular;
  bool weak_definition = false;
  // Offset from the image's mach header; an absolute value for kAbsolute.
  std::uint64_t address = 0;
  std::optional<std::uint64_t> resolver;
  std::optional<Reexport> reexport;
};

Result<std::vector<Export>> decode_exports(const Image& image);

}  // namespace nightcap::macho
