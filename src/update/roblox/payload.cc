// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/payload.h"

#include <sys/stat.h>

#include "update/io/atomic_file.h"
#include "update/roblox/catalog.h"

namespace nightcap::update {
namespace {

Result<void> RequireEntry(const Path& path, bool directory) {
    struct stat info{};
    if (lstat(path.c_str(), &info) != 0) return fail("the payload is missing " + path.string());
    if (directory ? !S_ISDIR(info.st_mode) : !S_ISREG(info.st_mode)) {
        return fail("the payload entry " + path.string() + " is not a real " + (directory ? "directory" : "file"));
    }
    return {};
}

Result<std::string> RequiredString(const nlohmann::json& object, const char* key, const std::string& where) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return fail(where + ": " + key + " must be a string");
    return it->get<std::string>();
}

std::string OptionalString(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

}  // namespace

nlohmann::json PayloadMetadata::ToJson() const {
    nlohmann::json json = {
        {"schema_version", 1},
        {"client", client},
        {"version_name", version_name},
        {"client_version", client_version},
        {"macho_uuid", macho_uuid},
        {"sha256", {{"executable", executable_sha256}}},
        {"app", {{"file_count", file_count}, {"sha256_tree", tree_sha256}}},
        {"source", source},
        {"imported_at", imported_at},
        {"compatibility_status", compatibility_status},
    };
    return json;
}

Path ExecutablePath(const Path& payload_dir, const ClientKind& kind) {
    return payload_dir / kind.app / kind.ExecutableInApp();
}

Result<void> CheckLayout(const Path& payload_dir, const ClientKind& kind) {
    const Path app = payload_dir / kind.app;
    NIGHTCAP_TRY_VOID(RequireEntry(app, true));
    NIGHTCAP_TRY_VOID(RequireEntry(app / "Contents" / "Resources", true));
    NIGHTCAP_TRY_VOID(RequireEntry(app / "Contents" / "Info.plist", false));
    NIGHTCAP_TRY_VOID(RequireEntry(ExecutablePath(payload_dir, kind), false));
    NIGHTCAP_TRY_VOID(RequireEntry(payload_dir / kMetadataName, false));
    return {};
}

Result<PayloadMetadata> ReadPayloadMetadata(const Path& payload_dir, const ClientKind& kind) {
    const Path file = payload_dir / kMetadataName;
    const std::string where = file.string();
    NIGHTCAP_TRY(bytes, ReadFileBounded(file, kPayloadMetadataLimit));
    NIGHTCAP_TRY(json, ParseJsonObject(bytes, where));
    const auto schema = json.find("schema_version");
    if (schema == json.end() || !schema->is_number_integer() || schema->get<long long>() != 1) {
        return fail(where + ": schema_version must be 1");
    }
    NIGHTCAP_TRY(client, RequiredString(json, "client", where));
    if (client != kind.channel) return fail(where + ": client must be " + std::string(kind.channel));
    PayloadMetadata metadata;
    metadata.client = client;
    NIGHTCAP_TRY(version_name, RequiredString(json, "version_name", where));
    NIGHTCAP_TRY(client_version, RequiredString(json, "client_version", where));
    NIGHTCAP_TRY(uuid, RequiredString(json, "macho_uuid", where));
    if (version_name.empty()) return fail(where + ": version_name is empty");
    if (!IsClientVersion(client_version)) return fail(where + ": client_version is not valid");
    if (!IsLowerHex(uuid, 32)) return fail(where + ": macho_uuid is not valid");
    metadata.version_name = version_name;
    metadata.client_version = client_version;
    metadata.macho_uuid = uuid;
    const auto sha = json.find("sha256");
    if (sha == json.end() || !sha->is_object()) return fail(where + ": sha256 must be an object");
    NIGHTCAP_TRY(executable, RequiredString(*sha, "executable", where + " sha256"));
    if (!IsLowerHex(executable, 64)) return fail(where + ": sha256.executable is not valid");
    metadata.executable_sha256 = executable;
    const auto app = json.find("app");
    if (app == json.end() || !app->is_object()) return fail(where + ": app must be an object");
    const auto count = app->find("file_count");
    if (count == app->end() || !count->is_number_unsigned()) return fail(where + ": app.file_count must be unsigned");
    metadata.file_count = count->get<std::uint64_t>();
    NIGHTCAP_TRY(tree, RequiredString(*app, "sha256_tree", where + " app"));
    if (!IsLowerHex(tree, 64)) return fail(where + ": app.sha256_tree is not valid");
    metadata.tree_sha256 = tree;
    metadata.source = OptionalString(json, "source");
    metadata.imported_at = OptionalString(json, "imported_at");
    metadata.compatibility_status = OptionalString(json, "compatibility_status");
    metadata.file_sha256 = Sha256Hex(bytes);
    return metadata;
}

Result<std::string> CachedSha256(const Path& file, const Path& cache_dir) {
    struct stat before{};
    if (stat(file.c_str(), &before) != 0) return fail("cannot stat " + file.string() + ": " + StrError(errno));
    const auto identity = [](const struct stat& s) {
        return nlohmann::json{
            {"dev", static_cast<std::uint64_t>(s.st_dev)},
            {"ino", static_cast<std::uint64_t>(s.st_ino)},
            {"size", static_cast<std::int64_t>(s.st_size)},
            {"mtime_s", static_cast<std::int64_t>(s.st_mtim.tv_sec)},
            {"mtime_ns", static_cast<std::int64_t>(s.st_mtim.tv_nsec)},
            {"ctime_s", static_cast<std::int64_t>(s.st_ctim.tv_sec)},
            {"ctime_ns", static_cast<std::int64_t>(s.st_ctim.tv_nsec)}};
    };
    const nlohmann::json key = identity(before);
    const Path record = cache_dir / (std::to_string(before.st_dev) + "-" + std::to_string(before.st_ino) + ".json");
    auto cached = ReadJsonIfExists(record, 64 * 1024);
    if (cached && cached->has_value()) {
        const nlohmann::json& saved = **cached;
        if (saved.contains("sha256") && saved["sha256"].is_string() && saved.contains("identity") &&
            saved["identity"] == key && IsLowerHex(saved["sha256"].get<std::string>(), 64)) {
            return saved["sha256"].get<std::string>();
        }
    }
    NIGHTCAP_TRY(digest, Sha256File(file));
    struct stat after{};
    if (stat(file.c_str(), &after) == 0 && identity(after) == key && MakeDirectories(cache_dir, 0700)) {
        AtomicWriteOptions options;
        options.mode = 0600;
        options.temp_prefix = ".tmp-";
        (void)WriteFileAtomic(record, DumpJson({{"identity", key}, {"sha256", digest}}), options);
    }
    return digest;
}

Result<void> VerifyExecutable(const Path& payload_dir, const PayloadMetadata& metadata, const Path& digest_cache,
                              const ClientKind& kind) {
    const Path executable = ExecutablePath(payload_dir, kind);
    NIGHTCAP_TRY(digest, CachedSha256(executable, digest_cache));
    if (digest != metadata.executable_sha256) return fail(executable.string() + ": executable hash mismatch");
    return {};
}

Result<void> VerifyPayloadFull(const Path& payload_dir, const PayloadMetadata& metadata, const ClientKind& kind) {
    NIGHTCAP_TRY_VOID(CheckLayout(payload_dir, kind));
    const Path app = payload_dir / kind.app;
    NIGHTCAP_TRY(digest, HashTree(app, 0, kind.framework_links));
    const std::string* executable = digest.FindFile(kind.ExecutableInApp());
    if (executable == nullptr || *executable != metadata.executable_sha256) {
        return fail(ExecutablePath(payload_dir, kind).string() + ": executable hash mismatch");
    }
    if (digest.file_count != metadata.file_count || digest.sha256_tree != metadata.tree_sha256) {
        return fail(app.string() + ": the payload files do not match their recorded hash");
    }
    return {};
}

std::string PayloadFingerprint(const PayloadMetadata& metadata) {
    return Sha256Hex("payload_id=" + metadata.payload_id() + "\nmetadata=" + metadata.file_sha256 +
                     "\nexecutable=" + metadata.executable_sha256 + "\napp=" + metadata.tree_sha256 + "\n");
}

}  // namespace nightcap::update
