// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ELF_BUILD_ID_H_
#define NIGHTCAP_UPDATE_ELF_BUILD_ID_H_

#include "update/io/util.h"

namespace nightcap::update {

Result<std::string> ReadGnuBuildId(const Path& elf_file);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ELF_BUILD_ID_H_
