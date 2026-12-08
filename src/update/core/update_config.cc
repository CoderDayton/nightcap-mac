// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/update/update_config.h"

#include <yaml.h>

#include <set>

#include "update/io/util.h"

namespace nightcap::update {
namespace {

class Document {
public:
    ~Document() {
        if (loaded_) yaml_document_delete(&document_);
        yaml_parser_delete(&parser_);
    }

    Result<yaml_node_t*> Parse(const std::string& text, const std::string& file) {
        if (yaml_parser_initialize(&parser_) == 0) return fail("cannot initialise the YAML parser for " + file);
        yaml_parser_set_input_string(&parser_, reinterpret_cast<const unsigned char*>(text.data()), text.size());
        if (yaml_parser_load(&parser_, &document_) == 0) {
            return fail(file + " is not valid YAML: " + (parser_.problem != nullptr ? parser_.problem : "parse error"));
        }
        loaded_ = true;
        return yaml_document_get_root_node(&document_);
    }

    yaml_node_t* Node(yaml_node_item_t index) { return yaml_document_get_node(&document_, index); }

private:
    yaml_parser_t parser_{};
    yaml_document_t document_{};
    bool loaded_ = false;
};

std::string Scalar(const yaml_node_t* node) {
    return std::string(reinterpret_cast<const char*>(node->data.scalar.value), node->data.scalar.length);
}

Result<void> SetBool(const yaml_node_t* value, const std::string& key, bool* target) {
    const std::string text = value->type == YAML_SCALAR_NODE ? Scalar(value) : std::string();
    if (text == "true" || text == "True" || text == "TRUE") {
        *target = true;
    } else if (text == "false" || text == "False" || text == "FALSE") {
        *target = false;
    } else {
        return fail("updates." + key + " must be true or false");
    }
    return {};
}

}  // namespace

Result<UpdateConfig> LoadUpdateConfig(const std::filesystem::path& path) {
    UpdateConfig config;
    NIGHTCAP_TRY(content, ReadFileIfExists(path, kMiB));
    if (!content) return config;
    config.file_loaded = true;
    Document document;
    NIGHTCAP_TRY(root, document.Parse(*content, path.string()));
    if (root == nullptr) return config;
    if (root->type != YAML_MAPPING_NODE) return fail(path.string() + ": the configuration root must be a mapping");

    yaml_node_t* updates = nullptr;
    for (const yaml_node_pair_t* pair = root->data.mapping.pairs.start; pair < root->data.mapping.pairs.top; ++pair) {
        yaml_node_t* key = document.Node(pair->key);
        yaml_node_t* value = document.Node(pair->value);
        if (key == nullptr || key->type != YAML_SCALAR_NODE) continue;
        const std::string name = Scalar(key);
        if (name == "version") {
            if (value == nullptr || value->type != YAML_SCALAR_NODE || Scalar(value) != "1") {
                return fail(path.string() + ": only configuration version 1 is supported");
            }
        } else if (name == "updates") {
            updates = value;
        }
    }
    if (updates == nullptr) return config;
    if (updates->type == YAML_SCALAR_NODE && updates->data.scalar.style == YAML_PLAIN_SCALAR_STYLE) {
        const std::string text = Scalar(updates);
        if (text.empty() || text == "~" || text == "null") return config;
    }
    if (updates->type != YAML_MAPPING_NODE) return fail(path.string() + ": updates must be a mapping");

    std::set<std::string> seen;
    for (const yaml_node_pair_t* pair = updates->data.mapping.pairs.start; pair < updates->data.mapping.pairs.top;
         ++pair) {
        yaml_node_t* key = document.Node(pair->key);
        yaml_node_t* value = document.Node(pair->value);
        if (key == nullptr || key->type != YAML_SCALAR_NODE || key->data.scalar.length == 0) {
            return fail(path.string() + ": updates has an empty key");
        }
        const std::string name = Scalar(key);
        if (!seen.insert(name).second) return fail(path.string() + ": updates." + name + " appears twice");
        bool ignored = false;
        if (name == "automatic") {
            auto set = SetBool(value, name, &config.automatic);
            if (!set) return fail(path.string() + ": " + set.error().message);
        } else if (name == "nightcap_automatic") {
            auto set = SetBool(value, name, &config.nightcap_automatic);
            if (!set) return fail(path.string() + ": " + set.error().message);
        } else if (name == "launch_after_update") {
            auto set = SetBool(value, name, &ignored);
            if (!set) return fail(path.string() + ": " + set.error().message);
        } else if (name == "testing_latest_only") {
            auto set = SetBool(value, name, &ignored);
            if (!set) return fail(path.string() + ": " + set.error().message);
            config.warnings.push_back("updates.testing_latest_only is no longer supported and is ignored");
        } else if (name == "source") {
            const std::string source =
                value != nullptr && value->type == YAML_SCALAR_NODE ? Scalar(value) : std::string();
            if (source != "roblox" && source != "auto" && source != "apk-pure") {
                config.warnings.push_back("updates.source " + source + " is not supported; using roblox");
            }
        } else {
            config.warnings.push_back("unknown updates key: " + name);
        }
    }
    return config;
}

}  // namespace nightcap::update
