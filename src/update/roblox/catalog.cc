// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/catalog.h"

#include <algorithm>
#include <cstdlib>

namespace nightcap::update {
namespace {

std::uint64_t PartValue(std::string_view part) {
    if (part.empty()) return 0;
    std::uint64_t value = 0;
    for (const char c : part) {
        if (c < '0' || c > '9') return 0;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return UINT64_MAX;
        value = value * 10 + digit;
    }
    return value;
}

std::vector<std::uint64_t> Parts(std::string_view text) {
    std::vector<std::uint64_t> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t dot = text.find('.', start);
        parts.push_back(PartValue(text.substr(start, dot == std::string_view::npos ? dot : dot - start)));
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return parts;
}

}  // namespace

int CompareVersionNames(std::string_view a, std::string_view b) {
    const std::vector<std::uint64_t> left = Parts(a);
    const std::vector<std::uint64_t> right = Parts(b);
    const std::size_t count = std::max(left.size(), right.size());
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint64_t l = i < left.size() ? left[i] : 0;
        const std::uint64_t r = i < right.size() ? right[i] : 0;
        if (l != r) return l < r ? -1 : 1;
    }
    return 0;
}

std::string_view StateName(RobloxState state) {
    switch (state) {
    case RobloxState::kMissing: return "missing";
    case RobloxState::kCurrent: return "current";
    case RobloxState::kAvailable: return "available";
    case RobloxState::kRequired: return "required";
    }
    return "current";
}

RobloxState AssessRoblox(std::string_view installed, std::string_view newest, int required_after) {
    if (installed.empty()) return RobloxState::kMissing;
    if (newest.empty() || CompareVersionNames(newest, installed) <= 0) return RobloxState::kCurrent;
    // Roblox numbers its releases by the second part: 0.749 is one version after 0.748.
    const std::vector<std::uint64_t> have = Parts(installed);
    const std::vector<std::uint64_t> want = Parts(newest);
    const std::uint64_t from = have.size() > 1 ? have[1] : 0;
    const std::uint64_t to = want.size() > 1 ? want[1] : 0;
    const bool newer_major = !have.empty() && !want.empty() && want[0] > have[0];
    const std::uint64_t behind = to > from ? to - from : 0;
    if (newer_major || behind > static_cast<std::uint64_t>(std::max(required_after, 0))) return RobloxState::kRequired;
    return RobloxState::kAvailable;
}

bool IsClientVersion(std::string_view text) {
    return text.size() == 8 + 16 && text.substr(0, 8) == "version-" && IsLowerHex(text.substr(8), 16);
}

bool IsRobloxPayloadId(std::string_view text) {
    return text.size() == 24 + 1 + 32 && IsClientVersion(text.substr(0, 24)) && text[24] == '-' &&
           IsLowerHex(text.substr(25), 32);
}

const CatalogProfile* Catalog::Preferred() const {
    const CatalogProfile* best = nullptr;
    for (const CatalogProfile& profile : profiles) {
        if (best == nullptr || CompareVersionNames(profile.version_name, best->version_name) > 0) best = &profile;
    }
    return best;
}

const CatalogProfile* Catalog::Find(std::string_view version_name, std::string_view client_version) const {
    for (const CatalogProfile& profile : profiles) {
        if (profile.version_name == version_name && profile.client_version == client_version) return &profile;
    }
    return nullptr;
}

const CatalogProfile* Catalog::FindClient(std::string_view client_version) const {
    for (const CatalogProfile& profile : profiles) {
        if (profile.client_version == client_version) return &profile;
    }
    return nullptr;
}

Result<Catalog> LoadCatalog(const Path& file) {
    NIGHTCAP_TRY(bytes, ReadFileBounded(file, kCatalogLimit));
    NIGHTCAP_TRY(root, ParseJsonObject(bytes, file.string()));
    const std::string where = file.string() + ": ";
    const auto schema = root.find("schema_version");
    if (schema == root.end() || !schema->is_number_integer() || schema->get<long long>() != 1) {
        return fail(where + "schema_version must be the integer 1");
    }
    const auto profiles = root.find("profiles");
    if (profiles == root.end() || !profiles->is_array()) return fail(where + "profiles must be an array");
    Catalog catalog;
    catalog.file_sha256 = Sha256Hex(bytes);
    if (const auto after = root.find("required_after"); after != root.end()) {
        if (!after->is_number_integer() || after->get<long long>() < 0 || after->get<long long>() > 100) {
            return fail(where + "required_after must be an integer from 0 to 100");
        }
        catalog.required_after = static_cast<int>(after->get<long long>());
    }
    for (const nlohmann::json& entry : *profiles) {
        if (!entry.is_object()) continue;
        const auto status = entry.find("status");
        if (status != entry.end() && !status->is_string()) return fail(where + "a profile status must be a string");
        const auto allowed = entry.find("default_allowed");
        if (allowed != entry.end() && !allowed->is_boolean()) {
            return fail(where + "a profile default_allowed must be true or false");
        }
        if (status == entry.end() || status->get<std::string>() != "supported" || allowed == entry.end() ||
            !allowed->get<bool>()) {
            continue;
        }
        CatalogProfile profile;
        for (const auto& [key, target] :
             {std::pair<const char*, std::string*>{"version_name", &profile.version_name},
              {"client_version", &profile.client_version},
              {"macho_uuid", &profile.macho_uuid},
              {"executable_sha256", &profile.executable_sha256}}) {
            const auto value = entry.find(key);
            if (value == entry.end() || !value->is_string()) return fail(where + "a supported profile lacks " + key);
            *target = value->get<std::string>();
        }
        profile.macho_uuid = ToLower(profile.macho_uuid);
        profile.executable_sha256 = ToLower(profile.executable_sha256);
        if (profile.version_name.empty()) return fail(where + "a supported profile has an empty version_name");
        if (!IsClientVersion(profile.client_version)) {
            return fail(where + "a supported profile has a bad client_version: " + profile.client_version);
        }
        if (!IsLowerHex(profile.macho_uuid, 32)) {
            return fail(where + "a supported profile has a bad macho_uuid: " + profile.macho_uuid);
        }
        if (!IsLowerHex(profile.executable_sha256, 64)) {
            return fail(where + "a supported profile has a bad executable_sha256: " + profile.executable_sha256);
        }
        catalog.profiles.push_back(std::move(profile));
    }
    if (catalog.profiles.empty()) return fail(where + "no supported profile is allowed by default");
    return catalog;
}

}  // namespace nightcap::update
