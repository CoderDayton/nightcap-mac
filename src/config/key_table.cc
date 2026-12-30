// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/key_table.h"

#include <algorithm>

#include "keys.h"
#include "nightcap/config/bindable_keys.h"
#include "nightcap/config/bootstrap.h"

namespace nightcap::config {
namespace {

void Describe(KeyInfo& info, keys::Flag) { info.kind = KeyKind::kFlag; }
void Describe(KeyInfo& info, const keys::Whole& rule) {
    info.kind = KeyKind::kWhole;
    info.minimum = rule.min;
    info.maximum = rule.max;
}
void Describe(KeyInfo& info, const keys::Text& rule) {
    info.kind = KeyKind::kText;
    info.max_bytes = rule.max;
    info.may_be_empty = rule.may_be_empty;
}
void Describe(KeyInfo& info, keys::NonEmpty) {
    info.kind = KeyKind::kNonEmpty;
    info.may_be_empty = false;
}
void Describe(KeyInfo& info, keys::AbsolutePath) { info.kind = KeyKind::kAbsolutePath; }
void Describe(KeyInfo& info, keys::Snowflake) { info.kind = KeyKind::kSnowflake; }
void Describe(KeyInfo& info, keys::Color) {
    info.kind = KeyKind::kColor;
    info.may_be_empty = true;
}
void Describe(KeyInfo& info, keys::Verbatim) { info.kind = KeyKind::kVerbatim; }
void Describe(KeyInfo& info, keys::Rate) {
    info.kind = KeyKind::kFrameRate;
    info.minimum = 1;
    info.maximum = 0x7fffffff;
}
void Describe(KeyInfo& info, keys::Bind) {
    info.kind = KeyKind::kNames;
    info.names.push_back("off");
    for (const BindableKey& key : BindableKeys()) info.names.push_back(key.name);
}
template <class E>
void Describe(KeyInfo& info, keys::Names<E> rule) {
    info.kind = KeyKind::kNames;
    for (const auto& named : rule.names) info.names.push_back(named.name);
}

std::vector<KeyInfo> Build() {
    std::vector<KeyInfo> table;
    Settings settings;
    keys::Visit(settings, [&](std::string_view path, std::string_view variable, auto&, auto rule) {
        KeyInfo info;
        info.path = path;
        info.variable = variable;
        Describe(info, rule);
        if (const std::optional<std::string_view> text = DefaultSettingText(path); text && !text->empty()) {
            info.default_text = *text;
        }
        table.push_back(std::move(info));
    });
    return table;
}

}

std::span<const KeyInfo> ConfigKeys() {
    static const std::vector<KeyInfo> table = Build();
    return table;
}

const KeyInfo* FindConfigKey(std::string_view path) {
    const std::span<const KeyInfo> table = ConfigKeys();
    const auto found = std::ranges::find(table, path, &KeyInfo::path);
    return found == table.end() ? nullptr : &*found;
}

}
