// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <cstddef>

namespace nightcap::config {

struct FileOps {
    ssize_t (*write)(int fd, const void* bytes, std::size_t size);
    int (*fsync)(int fd);
    int (*rename)(const char* from, const char* to);
    int (*rename_noreplace)(const char* from, const char* to);
};

FileOps& CurrentFileOps();

}
