// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_TREE_HASH_H_
#define NIGHTCAP_UPDATE_TREE_HASH_H_

#include <string>
#include <vector>

#include "update/io/util.h"

namespace nightcap::update {

struct FileDigest {
    std::string path;
    std::string sha256;
};

struct TreeDigest {
    std::string sha256_tree;
    std::uint64_t file_count = 0;
    std::vector<FileDigest> files;

    const std::string* FindFile(std::string_view relative_path) const;
};

class TreeHashBuilder {
public:
    void Add(std::string relative_path, std::string file_sha256);
    TreeDigest Finish();

private:
    std::vector<FileDigest> files_;
};

// A link is hashed by its target text, so pointing it elsewhere changes the tree's hash.
std::string SymlinkDigest(std::string_view target);

// Fails on any link unless `allow_symlinks`.
Result<TreeDigest> HashTree(const Path& directory, unsigned threads = 0, bool allow_symlinks = false);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_TREE_HASH_H_
