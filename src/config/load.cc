// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/load.h"

#include <yaml.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_set>

#include "keys.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

constexpr std::size_t kMaximumConfigBytes = 1024U * 1024U;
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
    keys::Visit(settings, [&](std::string_view path, std::string_view, auto&, auto) { owned.insert(section_of(path)); });
    for (std::string_view section : keys::kRetiredSections) owned.insert(std::string(section));
    for (std::string_view key : keys::kRetiredKeys) owned.insert(section_of(key));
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

bool Flatten(yaml_document_t* document, const yaml_node_t* mapping, const std::string& path, int depth,
             FileValues* values, std::string* error) {
  std::unordered_set<std::string> seen;
  for (yaml_node_pair_t* pair = mapping->data.mapping.pairs.start; pair != mapping->data.mapping.pairs.top; ++pair) {
    const yaml_node_t* value = yaml_document_get_node(document, pair->value);
    const std::string key = Scalar(yaml_document_get_node(document, pair->key));
    if (key.empty() || value == nullptr) {
      *error = path + " contains a non-scalar or empty key";
      return false;
    }
    if (!seen.insert(key).second) {
      *error = path + " contains duplicate key: " + key;
      return false;
    }
    const std::string child = path + "." + key;
    if (value->type == YAML_SCALAR_NODE) {
      values->scalars[child] = Scalar(value);
    } else if (value->type == YAML_MAPPING_NODE && depth < kMaximumDepth) {
      if (!Flatten(document, value, child, depth + 1, values, error)) return false;
    } else {
      values->shapeless.insert(child);
    }
  }
  return true;
}

bool ParseYaml(std::string_view contents, const std::string& source, FileValues* values, std::string* error) {
  yaml_parser_t parser;
  if (!yaml_parser_initialize(&parser)) {
    *error = "cannot initialize YAML parser";
    return false;
  }
  yaml_document_t document;
  yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char*>(contents.data()), contents.size());
  if (!yaml_parser_load(&parser, &document)) {
    *error = "invalid YAML in " + source;
    yaml_parser_delete(&parser);
    return false;
  }
  const yaml_node_t* root = yaml_document_get_root_node(&document);
  bool valid = true;
  if (root == nullptr) {
    // An empty file sets nothing.
  } else if (root->type != YAML_MAPPING_NODE) {
    *error = "runtime configuration root must be a mapping";
    valid = false;
  } else {
    std::unordered_set<std::string> seen;
    for (yaml_node_pair_t* pair = root->data.mapping.pairs.start; valid && pair != root->data.mapping.pairs.top;
         ++pair) {
      const yaml_node_t* value = yaml_document_get_node(&document, pair->value);
      const std::string key = Scalar(yaml_document_get_node(&document, pair->key));
      if (key.empty() || !seen.insert(key).second) {
        *error = "runtime configuration has an empty or duplicate key";
        valid = false;
      } else if (key == "version") {
        if (value == nullptr || value->type != YAML_SCALAR_NODE) {
          *error = "version must be a scalar";
          valid = false;
        } else {
          values->scalars["version"] = Scalar(value);
        }
      } else if (!OwnedSections().contains(key)) {
        continue;
      } else if (value != nullptr && value->type == YAML_MAPPING_NODE) {
        valid = Flatten(&document, value, key, 1, values, error);
      } else if (value != nullptr && value->type == YAML_SCALAR_NODE && key == "device") {
        values->scalars["device"] = Scalar(value);
      } else if (IsNull(value)) {
        // A section whose keys are all commented out, as in the first-run file.
        continue;
      } else {
        *error = key + " must be a mapping";
        valid = false;
      }
    }
  }
  yaml_document_delete(&document);
  yaml_parser_delete(&parser);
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

// ---- Rules between keys.

bool CheckProxy(const Settings& settings, std::string* error) {
  const NetworkSettings& network = settings.network;
  if (network.proxy_host.has_value() != network.proxy_port.has_value() ||
      (network.proxy_scheme.has_value() && !network.proxy_host.has_value())) {
    *error = "network.proxy_host and network.proxy_port must be configured together";
    return false;
  }
  if (network.use_system_proxy && network.proxy_host.has_value()) {
    *error = "network.use_system_proxy cannot be combined with a fixed proxy";
    return false;
  }
  if (network.proxy_username.has_value() != network.proxy_password.has_value() ||
      (network.proxy_username.has_value() && (!network.proxy_host.has_value() || network.proxy_username->empty()))) {
    *error =
        "proxy_username and proxy_password require a fixed proxy and must be configured together with a nonempty "
        "username";
    return false;
  }
  if (network.proxy_host.has_value() &&
      !runtime::ParseNetworkProxyConfig(*network.proxy_host, *network.proxy_port, network.proxy_scheme.value_or("http"),
                                        network.proxy_username.value_or(""), network.proxy_password.value_or(""))) {
    *error =
        "network proxy must use a valid host without a scheme, a port from 1 to 65535, an HTTP or SOCKS5 scheme, and "
        "valid credentials";
    return false;
  }
  return true;
}

bool CheckFleasion(const Settings& settings, std::string* error) {
  const FleasionSettings& fleasion = settings.fleasion;
  if (!fleasion.enabled) return true;
  bool valid = !settings.network.use_system_proxy;
  if (settings.network.proxy_host.has_value()) {
    const std::optional<runtime::NetworkProxyConfig> fixed = runtime::ParseNetworkProxyConfig(
        *settings.network.proxy_host, *settings.network.proxy_port, settings.network.proxy_scheme.value_or("http"),
        settings.network.proxy_username.value_or(""), settings.network.proxy_password.value_or(""));
    // In env mode a fixed proxy must be Fleasion's own; hosts mode takes none.
    valid = valid && fleasion.proxy_mode == FleasionProxyMode::kEnvironment && fixed && fixed->host == "127.0.0.1" &&
            fixed->port == fleasion.proxy_port && fixed->scheme == "http" && fixed->username.empty();
  }
  if (!valid) {
    *error =
        "Fleasion configuration is invalid: use proxy_mode env or hosts, a port from 1 to 65535, an absolute CA "
        "certificate path, and no conflicting system/fixed proxy";
  }
  return valid;
}

bool IsRetired(std::string_view key) {
  const std::string_view section = key.substr(0, key.find('.'));
  return std::ranges::find(keys::kRetiredSections, section) != std::end(keys::kRetiredSections) ||
         std::ranges::find(keys::kRetiredKeys, key) != std::end(keys::kRetiredKeys);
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
      result.ignored.push_back({legacy->first, "overlay.server_info must be off, notice, or always", false,
                                legacy->second});
    } else if (legacy->second != "off" && !present.contains("overlay.location")) {
      settings.overlay.location = true;
    }
  }

  if (file.scalars.contains(keys::kLegacyUseLibsecret)) known.insert(std::string(keys::kLegacyUseLibsecret));

  const auto list_left_out = [&](const std::string& key, const std::string& value) {
    if (known.contains(key)) return;
    if (IsRetired(key)) {
      result.ignored.push_back({key, key + " is used only by Nightcap 0.x", false, value});
    } else {
      result.ignored.push_back({key, "unknown runtime configuration key: " + key, true, value});
    }
  };
  for (const auto& [key, value] : file.scalars) list_left_out(key, value);
  for (const std::string& key : file.shapeless) list_left_out(key, {});

  if (!CheckProxy(settings, &result.error)) return result;
  CheckFleasion(settings, &result.error);
  return result;
}

// ---- Export.

std::string Format(bool value, keys::Flag) { return value ? "1" : "0"; }
template <class Integer>
std::string Format(Integer value, const keys::Whole&) {
  return std::to_string(value);
}
std::string Format(const FrameRateLimit& value, keys::Rate) { return FrameRateLimitName(value); }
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

bool ExportEnvironment(const Settings& settings, std::string* error) {
  bool exported = true;
  keys::Visit(settings, [&](std::string_view, std::string_view variable, const auto& field, auto rule) {
    if (!exported) return;
    const std::string name(variable);
    exported = SetVariable(name.c_str(), Format(field, rule), error);
  });
  if (!exported) return false;
  const std::optional<runtime::NetworkProxyConfig> proxy = EffectiveProxy(settings);
  if (!proxy.has_value()) return true;
  const std::string url = runtime::BuildNetworkProxyUrl(*proxy, true);
  return SetVariable("NIGHTCAP_HTTP_PROXY_HOST", proxy->host, error) &&
         SetVariable("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(proxy->port), error) &&
         SetVariable("NIGHTCAP_HTTP_PROXY_SCHEME", proxy->scheme, error) &&
         SetVariable("NIGHTCAP_HTTP_PROXY_USERNAME", proxy->username, error) &&
         SetVariable("NIGHTCAP_HTTP_PROXY_PASSWORD", proxy->password, error) &&
         SetVariable("http_proxy", url, error) && SetVariable("https_proxy", url, error) &&
         SetVariable("all_proxy", url, error) && SetVariable("no_proxy", "", error) &&
         SetVariable("NO_PROXY", "", error);
}

}  // namespace nightcap::config
