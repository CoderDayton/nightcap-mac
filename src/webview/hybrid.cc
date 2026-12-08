// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "hybrid.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>

#include "nightcap/webview/protocol.h"

namespace nightcap::webview {
namespace {

bool clean(std::string_view text, std::size_t limit) {
    return text.size() <= limit && std::none_of(text.begin(), text.end(), [](char c) {
               const auto byte = static_cast<unsigned char>(c);
               return byte < 0x20 || byte == 0x7F;
           });
}

const std::string* string_field(const nlohmann::json& object, const char* key, std::size_t limit) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string()) return nullptr;
    const std::string& text = found->get_ref<const std::string&>();
    return clean(text, limit) ? &text : nullptr;
}

}

bool is_hybrid_command(std::string_view command) { return !command.empty() && command.size() <= kMaxHybridBytes; }

bool is_challenge_solved_feature(std::string_view feature) {
    return feature == "CaptchaSuccess" || feature == "challengeCompleted" || feature == "ChallengeCompleted";
}

std::string_view feature_name(HybridFeature feature) {
    return feature == HybridFeature::kCaptchaShown ? "CaptchaShown" : "CaptchaSuccess";
}

std::optional<HybridEvent> parse_hybrid_event(std::string_view command) {
    if (!is_hybrid_command(command)) return std::nullopt;
    const nlohmann::json root = nlohmann::json::parse(command.begin(), command.end(), nullptr, false);
    if (!root.is_object()) return std::nullopt;
    const std::string* module = string_field(root, "moduleID", kMaxHybridIdentifierBytes);
    const std::string* function = string_field(root, "functionName", kMaxHybridIdentifierBytes);
    if (module == nullptr || *module != "Navigation" || function == nullptr || *function != "navigateToFeature") {
        return std::nullopt;
    }
    const auto params = root.find("params");
    if (params == root.end() || !params->is_object()) return std::nullopt;
    const auto inner = params->find("params");
    if (inner == params->end() || !inner->is_object()) return std::nullopt;
    const std::string* feature = string_field(*inner, "feature", kMaxHybridIdentifierBytes);
    if (feature == nullptr) return std::nullopt;
    HybridEvent event;
    if (*feature == "CaptchaShown") {
        event.feature = HybridFeature::kCaptchaShown;
    } else if (is_challenge_solved_feature(*feature)) {
        event.feature = HybridFeature::kCaptchaSuccess;
    } else {
        return std::nullopt;
    }
    if (root.contains("callbackID")) {
        if (string_field(root, "callbackID", kMaxHybridCallbackBytes) == nullptr) return std::nullopt;
        event.has_callback = true;
    }
    return event;
}

std::string describe_hybrid_command(std::string_view command) {
    const nlohmann::json root = nlohmann::json::parse(command.begin(), command.end(), nullptr, false);
    if (!root.is_object()) return "not a JSON object";
    const auto name = [](const nlohmann::json& object, const char* key) {
        const std::string* text = string_field(object, key, kMaxHybridIdentifierBytes);
        return text != nullptr ? *text : std::string("?");
    };
    std::string out = "module=" + name(root, "moduleID") + " function=" + name(root, "functionName");
    const auto params = root.find("params");
    if (params != root.end() && params->is_object()) {
        const auto inner = params->find("params");
        if (inner != params->end() && inner->is_object() && inner->contains("feature")) {
            out += " feature=" + name(*inner, "feature");
        }
    }
    return out;
}

}
