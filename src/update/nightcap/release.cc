// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/nightcap/release.h"

#include <openssl/evp.h>
#include <openssl/pem.h>

#include <array>
#include <charconv>
#include <memory>

namespace nightcap::update {
namespace {

constexpr char kDownloadPrefix[] = "https://github.com/CoderDayton/nightcap-mac/releases/download/";

std::optional<std::array<unsigned long, 3>> ParseVersion(std::string_view text) {
    std::array<unsigned long, 3> parts{};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const char* begin = text.data();
        const char* end = text.data() + text.size();
        const auto [next, error] = std::from_chars(begin, end, parts[i]);
        if (error != std::errc() || next == begin || next - begin > 6) return std::nullopt;
        text.remove_prefix(static_cast<std::size_t>(next - begin));
        if (i + 1 < parts.size()) {
            if (text.empty() || text.front() != '.') return std::nullopt;
            text.remove_prefix(1);
        }
    }
    if (!text.empty()) return std::nullopt;
    return parts;
}

// nlohmann's value() throws when the key holds another type.
bool TrueFlag(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && !(it->is_boolean() && !it->get<bool>()) && !it->is_null();
}

std::string TextOf(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool PlainName(std::string_view name) {
    if (name.empty() || name.size() > 128 || name.front() == '.') return false;
    for (const char c : name) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
                        c == '_' || c == '-' || c == '+';
        if (!ok) return false;
    }
    return true;
}

}  // namespace

const ReleaseAsset* NightcapRelease::Find(std::string_view name) const {
    for (const ReleaseAsset& asset : assets) {
        if (asset.name == name) return &asset;
    }
    return nullptr;
}

Result<NightcapRelease> ParseLatestRelease(std::string_view body) {
    const nlohmann::json json = nlohmann::json::parse(body.begin(), body.end(), nullptr, false);
    if (!json.is_object()) return fail("GitHub returned no usable release");
    if (TrueFlag(json, "draft") || TrueFlag(json, "prerelease")) return fail("the latest release is not final");
    const auto tag = json.find("tag_name");
    if (tag == json.end() || !tag->is_string()) return fail("the latest release has no tag");
    const std::string tag_name = tag->get<std::string>();
    if (tag_name.size() < 2 || tag_name.front() != 'v' || !ParseVersion(std::string_view(tag_name).substr(1))) {
        return fail("the latest release tag " + tag_name + " is not vX.Y.Z");
    }
    NightcapRelease release;
    release.version = tag_name.substr(1);
    if (const auto page = json.find("html_url"); page != json.end() && page->is_string()) release.page = *page;
    const auto assets = json.find("assets");
    if (assets == json.end() || !assets->is_array()) return fail("the latest release lists no files");
    const std::string prefix = std::string(kDownloadPrefix) + tag_name + "/";
    for (const nlohmann::json& item : *assets) {
        if (!item.is_object()) return fail("the latest release lists a malformed file");
        ReleaseAsset asset;
        asset.name = TextOf(item, "name");
        asset.url = TextOf(item, "browser_download_url");
        const auto size = item.find("size");
        if (!PlainName(asset.name) || asset.url != prefix + asset.name || size == item.end() ||
            !size->is_number_unsigned()) {
            return fail("the latest release lists an unexpected file " + asset.name);
        }
        asset.size = size->get<std::uint64_t>();
        release.assets.push_back(std::move(asset));
    }
    return release;
}

std::optional<int> CompareVersions(std::string_view a, std::string_view b) {
    const auto left = ParseVersion(a);
    const auto right = ParseVersion(b);
    if (!left || !right) return std::nullopt;
    return *left < *right ? -1 : (*left > *right ? 1 : 0);
}

std::optional<std::string> AssetNameFor(const InstallMethod& method, std::string_view version) {
    const std::string v(version);
    switch (method.kind) {
    case InstallKind::kAppImage: return "Nightcap-Mac-x86_64.AppImage";
    case InstallKind::kArch: return "nightcap-mac-" + v + "-1-x86_64.pkg.tar.zst";
    case InstallKind::kDeb: return "nightcap-mac_" + v + "-1_amd64.deb";
    case InstallKind::kRpm:
        if (method.distro_version.empty() || !PlainName(method.distro_version)) return std::nullopt;
        return "nightcap-mac-" + v + "-1.fc" + method.distro_version + ".x86_64.rpm";
    case InstallKind::kFlatpak:
    case InstallKind::kNix:
    case InstallKind::kSource: return std::nullopt;
    }
    return std::nullopt;
}

Result<std::map<std::string, std::string>> ParseSums(std::string_view text) {
    std::map<std::string, std::string> sums;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.empty()) continue;
        if (line.size() < 67 || !IsLowerHex(ToLower(line.substr(0, 64)), 64) || line[64] != ' ' ||
            (line[65] != ' ' && line[65] != '*')) {
            return fail("SHA256SUMS has a malformed line");
        }
        const std::string name(line.substr(66));
        if (!PlainName(name)) return fail("SHA256SUMS names an unexpected file " + name);
        if (!sums.emplace(name, ToLower(line.substr(0, 64))).second) return fail("SHA256SUMS lists " + name + " twice");
    }
    return sums;
}

Result<void> VerifyEd25519(std::string_view message, std::string_view signature, std::string_view public_key_pem) {
    if (signature.size() != 64) return fail("the release signature is not 64 bytes");
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(
        BIO_new_mem_buf(public_key_pem.data(), static_cast<int>(public_key_pem.size())), BIO_free);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        bio ? PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr) : nullptr, EVP_PKEY_free);
    if (!key || EVP_PKEY_get_id(key.get()) != EVP_PKEY_ED25519) return fail("the release key is not an Ed25519 key");
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1) {
        return fail("cannot check the release signature");
    }
    const int verified =
        EVP_DigestVerify(context.get(), reinterpret_cast<const unsigned char*>(signature.data()), signature.size(),
                         reinterpret_cast<const unsigned char*>(message.data()), message.size());
    if (verified != 1) return fail("the release signature does not match");
    return {};
}

}  // namespace nightcap::update
