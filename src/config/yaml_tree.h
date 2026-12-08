// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/yaml_document.h"

namespace nightcap::config {

struct YamlNode {
    enum class Kind { kScalar, kMapping, kSequence, kAlias };
    Kind kind = Kind::kScalar;
    bool flow = false;
    bool plain = false;
    bool empty = false;
    bool block_scalar = false;
    bool keep_chomping = false;
    std::size_t start = 0;
    std::size_t content_start = 0;
    std::size_t end = 0;
    std::size_t owned_end = 0;
    std::size_t close = 0;
    std::string value;
    int target = -1;
    std::vector<std::pair<int, int>> pairs;
    std::vector<int> items;
};

struct YamlTree {
    std::vector<YamlNode> nodes;
    int root = -1;
    std::size_t bom = 0;
    std::string line_ending = "\n";
    std::vector<std::size_t> line_starts;
    std::vector<std::size_t> line_ends;
    std::vector<bool> in_scalar;

    std::size_t line_of(std::size_t byte) const;
    std::size_t line_count() const { return line_starts.size(); }
};

Result<YamlTree> ParseYamlTree(std::string_view text);

bool IsNullScalar(const YamlNode& node);

using FlatPath = std::vector<std::string>;
using FlatValues = std::map<FlatPath, std::string>;

Result<FlatValues> FlattenTree(const YamlTree& tree);

}
