// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/load.h"

#include <yaml.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "keys.h"
#include "nightcap/config/bindable_keys.h"
#include "nightcap/config/config_file.h"
#include "nightcap/config/cross_keys.h"
#include "nightcap/config/key_table.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

constexpr int kMaximumDepth = 4;

struct FileValues {
    std::map<std::string, std::string, std::less<>> scalars;
    // Keys whose value is a list or a too-deep mapping.
    std::set<std::string, std::less<>> shapeless;
};

// Top-level sections this loader reads; others, such as `updates`, belong to
// other parts of Nightcap and are skipped.
const std::set<std::string, std::less<>>& OwnedSections() {
    static const std::set<std::string, std::less<>> sections = [] {
        std::set<std::string, std::less<>> owned;
        const auto section_of = [](std::string_view path) { return std::string(path.substr(0, path.find('.'))); };
        Settings settings;
        keys::Visit(settings,
                    [&](std::string_view path, std::string_view, auto&, auto) { owned.insert(section_of(path)); });
        for (std::string_view section : keys::kRetiredSections) owned.insert(std::string(section));
        for (std::string_view key : keys::kRetiredKeys) owned.insert(section_of(key));
        for (std::string_view key : keys::kDroppedKeys) owned.insert(section_of(key));
        return owned;
    }();
    return sections;
}

std::string Scalar(const yaml_node_t* node) {
    if (node == nullptr || node->type != YAML_SCALAR_NODE) return {};
    return std::string(reinterpret_cast<const char*>(node->data.scalar.value), node->data.scalar.length);
}

bool IsNull(const yaml_node_t* node) {
    if (node == nullptr || node->type != YAML_SCALAR_NODE || node->data.scalar.style != YAML_PLAIN_SCALAR_STYLE) {
        return false;
    }
    const std::string text = Scalar(node);
    return text.empty() || text == "~" || text == "null";
}

bool Refuse(std::string* error, std::string reason) {
    *error = std::move(reason);
    return false;
}

struct MappingEntry {
    std::string key;
    const yaml_node_t* value = nullptr;
    bool repeated = false;

    bool Is(yaml_node_type_t type) const { return value != nullptr && value->type == type; }
};

std::vector<MappingEntry> EntriesOf(yaml_document_t* document, const yaml_node_t* mapping) {
    const auto& pairs = mapping->data.mapping.pairs;
    std::vector<MappingEntry> entries;
    std::unordered_set<std::string> seen;
    for (const yaml_node_pair_t& pair : std::span(pairs.start, pairs.top)) {
        MappingEntry entry{
            Scalar(yaml_document_get_node(document, pair.key)), yaml_document_get_node(document, pair.value)};
        entry.repeated = !entry.key.empty() && !seen.insert(entry.key).second;
        entries.push_back(std::move(entry));
    }
    return entries;
}

bool ReadSection(yaml_document_t* document, const yaml_node_t* section, const std::string& path, int depth,
                 FileValues* values, std::string* error) {
    for (const MappingEntry& entry : EntriesOf(document, section)) {
        if (entry.key.empty() || entry.value == nullptr)
            return Refuse(error, path + " contains a non-scalar or empty key");
        if (entry.repeated) return Refuse(error, path + " contains duplicate key: " + entry.key);
        const std::string child = path + "." + entry.key;
        if (entry.Is(YAML_SCALAR_NODE)) {
            values->scalars[child] = Scalar(entry.value);
        } else if (entry.Is(YAML_MAPPING_NODE) && depth < kMaximumDepth) {
            if (!ReadSection(document, entry.value, child, depth + 1, values, error)) return false;
        } else {
            values->shapeless.insert(child);
        }
    }
    return true;
}

bool ReadRoot(yaml_document_t* document, FileValues* values, std::string* error) {
    const yaml_node_t* root = yaml_document_get_root_node(document);
    if (root == nullptr) return true;
    if (root->type != YAML_MAPPING_NODE) return Refuse(error, "runtime configuration root must be a mapping");
    for (const MappingEntry& entry : EntriesOf(document, root)) {
        if (entry.key.empty() || entry.repeated) {
            return Refuse(error, "runtime configuration has an empty or duplicate key");
        }
        if (entry.key == "version") {
            if (!entry.Is(YAML_SCALAR_NODE)) return Refuse(error, "version must be a scalar");
            values->scalars["version"] = Scalar(entry.value);
        } else if (!OwnedSections().contains(entry.key)) {
            continue;
        } else if (entry.Is(YAML_MAPPING_NODE)) {
            if (!ReadSection(document, entry.value, entry.key, 1, values, error)) return false;
        } else if (entry.key == "device" && entry.Is(YAML_SCALAR_NODE)) {
            values->scalars["device"] = Scalar(entry.value);
        } else if (!IsNull(entry.value)) {
            return Refuse(error, entry.key + " must be a mapping");
        }
    }
    return true;
}

bool ParseYaml(std::string_view contents, const std::string& source, FileValues* values, std::string* error) {
    yaml_parser_t parser;
    if (!yaml_parser_initialize(&parser)) return Refuse(error, "cannot initialize YAML parser");
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char*>(contents.data()), contents.size());
    yaml_document_t document;
    const bool parsed = yaml_parser_load(&parser, &document) != 0;
    yaml_parser_delete(&parser);
    if (!parsed) return Refuse(error, "invalid YAML in " + source);
    const bool valid = ReadRoot(&document, values, error);
    yaml_document_delete(&document);
    return valid;
}

bool ReadFile(const std::filesystem::path& path, std::string* contents, bool* found, std::string* error) {
    runtime::TextRead read = runtime::ReadTextFile(path, true, kMaximumConfigBytes);
    if (!read) {
        *error = std::move(read.error);
        return false;
    }
    if (read.text.size() > kMaximumConfigBytes) {
        *error = path.filename().string() + ": the file exceeds 1 MiB";
        return false;
    }
    *found = !read.missing;
    *contents = std::move(read.text);
    return true;
}

// ---- Values. Each returns why `value` is refused, or nothing.

enum class Origin { kFile, kEnvironment };
using Refusal = std::optional<std::string>;

bool HasControlBytes(std::string_view value) {
    return std::any_of(value.begin(), value.end(), [](unsigned char byte) { return byte < 0x20 || byte == 0x7f; });
}

Refusal Parse(std::string_view value, bool& field, keys::Flag, Origin origin) {
    const bool loose = origin == Origin::kEnvironment;
    if (value == "true" || (loose && (value == "1" || value == "on"))) {
        field = true;
    } else if (value == "false" || (loose && (value == "0" || value == "off"))) {
        field = false;
    } else {
        return "must be true or false";
    }
    return std::nullopt;
}

template <class Integer>
Refusal Parse(std::string_view value, Integer& field, const keys::Whole& rule, Origin) {
    std::int64_t parsed = 0;
    const auto [end, failure] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (failure != std::errc() || end != value.data() + value.size() || parsed < rule.min || parsed > rule.max) {
        return "must be " + std::string(rule.rule);
    }
    field = static_cast<Integer>(parsed);
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::string& field, const keys::Text& rule, Origin) {
    if ((value.empty() && !rule.may_be_empty) || value.size() > rule.max || HasControlBytes(value)) {
        return rule.may_be_empty ? "must be bounded and contain no control bytes"
                                 : "must be non-empty, bounded, and contain no control bytes";
    }
    field = value;
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::string& field, keys::NonEmpty, Origin) {
    if (value.empty()) return "must not be empty";
    field = value;
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::optional<std::filesystem::path>& field, keys::AbsolutePath, Origin) {
    const std::filesystem::path path(value);
    if (value.empty() || !path.is_absolute()) return "must be an absolute file path";
    field = path;
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::string& field, keys::Snowflake, Origin) {
    if (value.size() < 17 || value.size() > 20 ||
        !std::all_of(value.begin(), value.end(), [](unsigned char byte) { return byte >= '0' && byte <= '9'; })) {
        return "must be a Discord snowflake";
    }
    field = value;
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::string& field, keys::Color, Origin) {
    if (value.empty()) {
        field.clear();
        return std::nullopt;
    }
    if (value.size() != 7 || value.front() != '#' ||
        !std::all_of(value.begin() + 1, value.end(), [](unsigned char byte) { return std::isxdigit(byte) != 0; })) {
        return "must be a color like #4fa3d9, or empty";
    }
    field.resize(value.size());
    std::transform(value.begin(), value.end(), field.begin(),
                   [](unsigned char byte) { return static_cast<char>(std::tolower(byte)); });
    return std::nullopt;
}

Refusal Parse(std::string_view value, std::optional<std::string>& field, keys::Verbatim, Origin) {
    field = std::string(value);
    return std::nullopt;
}

Refusal Parse(std::string_view value, FrameRateLimit& field, keys::Rate, Origin) {
    const std::optional<FrameRateLimit> parsed = ParseFrameRateLimit(value);
    if (!parsed) return "is not supported: " + std::string(value);
    field = *parsed;
    return std::nullopt;
}

Refusal Parse(std::string_view value, int& field, keys::Bind, Origin) {
    const BindableKey* key = FindKeyByName(value);
    if (key == nullptr && value != "off") return "is not a key or mouse button: " + std::string(value);
    field = key != nullptr ? key->code : 0;
    return std::nullopt;
}

template <class E>
Refusal Parse(std::string_view value, E& field, keys::Names<E> rule, Origin) {
    for (const auto& [candidate, name] : rule.names) {
        if (name == value) {
            field = candidate;
            return std::nullopt;
        }
    }
    std::string names;
    for (std::size_t i = 0; i < rule.names.size(); ++i) {
        if (i != 0) names += rule.names.size() > 2 ? ", " : " ";
        if (i + 1 == rule.names.size()) names += "or ";
        names += rule.names[i].name;
    }
    return "must be " + names;
}

std::string Joined(std::string_view name, const std::string& refusal) { return std::string(name) + " " + refusal; }

bool IsRetired(std::string_view key) {
    const std::string_view section = key.substr(0, key.find('.'));
    return std::ranges::find(keys::kRetiredSections, section) != std::end(keys::kRetiredSections) ||
           std::ranges::find(keys::kRetiredKeys, key) != std::end(keys::kRetiredKeys);
}

bool IsDropped(std::string_view key) {
    return std::ranges::find(keys::kDroppedKeys, key) != std::end(keys::kDroppedKeys);
}

LoadResult Resolve(const runtime::Environment& environment, const FileValues& file, LoadResult result) {
    if (const auto version = file.scalars.find("version"); version != file.scalars.end() && version->second != "1") {
        result.error = "unsupported runtime configuration version: " + version->second;
        return result;
    }
    Settings& settings = result.settings;
    std::set<std::string, std::less<>> known = {"version"};
    std::set<std::string, std::less<>> present;
    keys::Visit(settings, [&](std::string_view path, std::string_view variable, auto& field, auto rule) {
        known.insert(std::string(path));
        if (!result.error.empty()) return;
        // An empty variable counts as unset, unless an empty value means something.
        if (std::optional<std::string> value = environment.Get(variable); value.has_value()) {
            bool empty_means_something = false;
            if constexpr (std::is_same_v<decltype(rule), keys::Text>) empty_means_something = rule.may_be_empty;
            if (!value->empty() || empty_means_something) {
                auto parsed = field;
                if (const Refusal refusal = Parse(*value, parsed, rule, Origin::kEnvironment)) {
                    result.ignored.push_back({std::string(variable), Joined(variable, *refusal), false, {}});
                } else {
                    field = std::move(parsed);
                    present.insert(std::string(path));
                    return;
                }
            }
        }
        if (file.shapeless.contains(path)) {
            result.ignored.push_back({std::string(path), std::string(path) + " must be a scalar", false, {}});
            return;
        }
        const auto found = file.scalars.find(path);
        if (found == file.scalars.end()) return;
        auto parsed = field;
        if (const Refusal refusal = Parse(found->second, parsed, rule, Origin::kFile)) {
            result.ignored.push_back({std::string(path), Joined(path, *refusal), false, found->second});
            return;
        }
        field = std::move(parsed);
        present.insert(std::string(path));
    });
    if (!result.error.empty()) return result;

    if (const auto legacy = file.scalars.find(keys::kLegacyServerInfo); legacy != file.scalars.end()) {
        known.insert(std::string(keys::kLegacyServerInfo));
        if (legacy->second != "off" && legacy->second != "notice" && legacy->second != "always") {
            result.ignored.push_back(
                {legacy->first, "overlay.server_info must be off, notice, or always", false, legacy->second});
        } else if (legacy->second != "off" && !present.contains("overlay.location")) {
            settings.overlay.location = true;
        }
    }

    if (const auto legacy = file.scalars.find(keys::kLegacyVrEnabled); legacy != file.scalars.end()) {
        known.insert(std::string(keys::kLegacyVrEnabled));
        bool enabled = false;
        if (Parse(legacy->second, enabled, keys::Flag{}, Origin::kFile)) {
            result.ignored.push_back({legacy->first, "vr.enabled must be true or false", false, legacy->second});
        } else if (!present.contains("vr.mode")) {
            settings.vr.mode = enabled ? VrMode::kOn : VrMode::kOff;
        }
    }

    if (file.scalars.contains(keys::kLegacyUseLibsecret)) known.insert(std::string(keys::kLegacyUseLibsecret));
    if (file.scalars.contains(keys::kLegacySharpenAlone)) known.insert(std::string(keys::kLegacySharpenAlone));

    const auto list_left_out = [&](const std::string& key, const std::string& value) {
        if (known.contains(key)) return;
        if (IsDropped(key)) {
            result.ignored.push_back({key, key + " is no longer used", false, value, true});
        } else if (IsRetired(key)) {
            result.ignored.push_back({key, key + " is used only by Nightcap 0.x", false, value, true});
        } else {
            result.ignored.push_back({key, "unknown runtime configuration key: " + key, true, value});
        }
    };
    for (const auto& [key, value] : file.scalars) list_left_out(key, value);
    for (const std::string& key : file.shapeless) list_left_out(key, {});

    if (const CrossKeyRule* broken = BrokenCrossKeyRule(settings)) result.error = std::string(broken->message);
    return result;
}

// ---- Export.

std::string Format(bool value, keys::Flag) { return value ? "1" : "0"; }
template <class Integer>
std::string Format(Integer value, const keys::Whole&) {
    return std::to_string(value);
}
std::string Format(const FrameRateLimit& value, keys::Rate) { return FrameRateLimitName(value); }
std::string Format(int value, keys::Bind) {
    const BindableKey* key = FindKeyByCode(value);
    return key != nullptr ? std::string(key->name) : "off";
}
template <class E>
std::string Format(E value, keys::Names<E> rule) {
    for (const auto& [candidate, name] : rule.names) {
        if (candidate == value) return std::string(name);
    }
    return {};
}
template <class Rule>
std::optional<std::string> Format(const std::optional<std::string>& value, Rule) {
    return value;
}
template <class Rule>
std::optional<std::string> Format(const std::optional<std::filesystem::path>& value, Rule) {
    if (!value) return std::nullopt;
    return value->string();
}
template <class Rule>
std::string Format(const std::string& value, Rule) {
    return value;
}

bool SetVariable(const char* name, const std::optional<std::string>& value, std::string* error) {
    const bool done = value.has_value() ? setenv(name, value->c_str(), 1) == 0 : unsetenv(name) == 0;
    if (!done && error != nullptr) *error = std::string("cannot export runtime setting: ") + name;
    return done;
}

}  // namespace

LoadResult Load(const runtime::Environment& environment, const std::filesystem::path& config_file) {
    LoadResult result;
    std::string contents;
    if (!ReadFile(config_file, &contents, &result.file_loaded, &result.error)) return result;
    FileValues file;
    if (result.file_loaded && !ParseYaml(contents, config_file.string(), &file, &result.error)) {
        result.file_loaded = false;
        return result;
    }
    return Resolve(environment, file, std::move(result));
}

LoadResult LoadText(const runtime::Environment& environment, std::string_view text) {
    LoadResult result;
    FileValues file;
    if (!ParseYaml(text, "runtime configuration text", &file, &result.error)) return result;
    result.file_loaded = true;
    return Resolve(environment, file, std::move(result));
}

std::optional<std::string> ConfigValueRefusal(std::string_view path, std::string_view value) {
    std::optional<std::string> refusal;
    Settings settings;
    keys::Visit(settings, [&](std::string_view key, std::string_view, auto& field, auto rule) {
        if (key != path) return;
        auto parsed = field;
        if (const Refusal refused = Parse(value, parsed, rule, Origin::kFile)) refusal = Joined(key, *refused);
    });
    return refusal;
}

bool ExportEnvironment(const Settings& settings, std::string* error) {
    bool exported = true;
    keys::Visit(settings, [&](std::string_view, std::string_view variable, const auto& field, auto rule) {
        if (!exported) return;
        const std::string name(variable);
        exported = SetVariable(name.c_str(), Format(field, rule), error);
    });
    if (!exported) return false;
    const std::optional<network::Proxy> proxy = EffectiveProxy(settings);
    if (!proxy.has_value()) return true;
    const std::string url = network::proxy_url(*proxy, network::Credentials::kInclude);
    return SetVariable("NIGHTCAP_HTTP_PROXY_HOST", proxy->host, error) &&
           SetVariable("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(proxy->port), error) &&
           SetVariable("NIGHTCAP_HTTP_PROXY_SCHEME", std::string(network::scheme_name(proxy->scheme)), error) &&
           SetVariable("NIGHTCAP_HTTP_PROXY_USERNAME", proxy->username, error) &&
           SetVariable("NIGHTCAP_HTTP_PROXY_PASSWORD", proxy->password, error) &&
           SetVariable("http_proxy", url, error) && SetVariable("https_proxy", url, error) &&
           SetVariable("all_proxy", url, error) && SetVariable("no_proxy", "", error) &&
           SetVariable("NO_PROXY", "", error);
}

}  // namespace nightcap::config
