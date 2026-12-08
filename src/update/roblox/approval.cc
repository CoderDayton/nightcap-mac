// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/approval.h"

#include <sys/stat.h>
#include <unistd.h>

#include "update/io/atomic_file.h"
#include "update/io/elf_build_id.h"

namespace nightcap::update {
namespace {

constexpr std::uint64_t kReceiptLimit = 1 * kMiB;

std::string Generation(const std::string& build_id, const std::string& fingerprint, const std::string& a1,
                       const std::string& a2) {
    return Sha256Hex("runtime_build_id=" + build_id + "\npayload=" + fingerprint + "\ncanary_1=" + a1 +
                     "\ncanary_2=" + a2 + "\n")
        .substr(0, 40);
}

Result<void> WriteImmutable(const Path& file, const std::string& bytes) {
    auto existing = ReadFileIfExists(file, kReceiptLimit);
    if (existing && existing->has_value()) {
        if (**existing == bytes) return {};
        return fail("approval generation collision at " + file.string());
    }
    AtomicWriteOptions options;
    options.mode = 0444;
    options.temp_prefix = ".approval-";
    return WriteFileAtomic(file, bytes, options);
}

Result<void> CheckTrustedFile(const Path& file) {
    struct stat info{};
    if (lstat(file.c_str(), &info) != 0) return fail("approval file " + file.string() + " is missing");
    if (!S_ISREG(info.st_mode)) return fail("approval file " + file.string() + " is not a regular file");
    if (info.st_uid != geteuid()) return fail("approval file " + file.string() + " is not owned by this user");
    if ((info.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) != 0) {
        return fail("approval file " + file.string() + " is writable");
    }
    if (static_cast<std::uint64_t>(info.st_size) > kReceiptLimit) {
        return fail("approval file " + file.string() + " is too large");
    }
    return {};
}

Result<std::string> StringField(const nlohmann::json& object, const char* key, const std::string& file) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string())
        return fail("approval " + file + ": " + key + " is missing or not a string");
    return it->get<std::string>();
}

Result<void> ExpectEqual(const nlohmann::json& object, const char* key, const std::string& expected,
                         const std::string& file) {
    NIGHTCAP_TRY(value, StringField(object, key, file));
    if (value != expected) return fail("approval " + file + ": " + key + " does not match the payload");
    return {};
}

}  // namespace

bool IsApprovalPathShape(std::string_view approval_path, std::string_view payload_id) {
    const std::string prefix = "approvals/" + std::string(payload_id) + "-";
    constexpr std::string_view kSuffix = ".json";
    if (approval_path.size() != prefix.size() + 40 + kSuffix.size()) return false;
    return approval_path.substr(0, prefix.size()) == prefix &&
           approval_path.substr(approval_path.size() - 5) == kSuffix &&
           IsLowerHex(approval_path.substr(prefix.size(), 40), 40);
}

Result<RuntimeIdentity> ReadRuntimeIdentity(const Path& binary) {
    RuntimeIdentity identity;
    NIGHTCAP_TRY(digest, Sha256File(binary));
    NIGHTCAP_TRY(build_id, ReadGnuBuildId(binary));
    identity.sha256 = std::move(digest);
    identity.build_id = std::move(build_id);
    return identity;
}

Result<std::string> WriteApproval(const Path& data_root, const ApprovalInput& input) {
    const PayloadMetadata& meta = input.metadata;
    const std::string id = meta.payload_id();
    const std::string fingerprint = PayloadFingerprint(meta);
    std::array<std::string, 2> attestation_bytes;
    std::array<std::string, 2> attestation_sha;
    for (int run = 1; run <= 2; ++run) {
        const std::size_t index = static_cast<std::size_t>(run - 1);
        nlohmann::json attestation = {
            {"schema_version", 1},
            {"status", "passed"},
            {"canary_tier", "C"},
            {"run", run},
            {"run_id",
             id + "-" + std::to_string(run) + "-" + std::to_string(input.epoch) + "-" + std::to_string(getpid())},
            {"payload_id", id},
            {"payload_fingerprint", fingerprint},
            {"runtime_sha256", input.runtime.sha256},
            {"runtime_build_id", input.runtime.build_id},
            {"readiness_log_sha256", input.log_sha256[index]},
        };
        attestation_bytes[index] = DumpJson(attestation);
        attestation_sha[index] = Sha256Hex(attestation_bytes[index]);
    }
    const std::string generation =
        Generation(input.runtime.build_id, fingerprint, attestation_sha[0], attestation_sha[1]);
    nlohmann::json receipt = {
        {"schema_version", 1},
        {"status", "approved"},
        {"payload_id", id},
        {"generation", generation},
        {"payload_path", input.canonical_executable},
        {"macho_uuid", meta.macho_uuid},
        {"payload_sha256", meta.executable_sha256},
        {"payload_fingerprint", fingerprint},
        {"canary_runtime_sha256", input.runtime.sha256},
        {"runtime_sha256", input.runtime.sha256},
        {"runtime_build_id", input.runtime.build_id},
        {"canary_tier", "C"},
        {"successful_runs", 2},
        {"canary_attestation_sha256", nlohmann::json::array({attestation_sha[0], attestation_sha[1]})},
        {"approved_at", UtcTimestamp(input.epoch)},
    };
    const Path directory = data_root / "approvals";
    NIGHTCAP_TRY_VOID(MakeDirectories(directory, 0755));
    const std::string stem = id + "-" + generation;
    NIGHTCAP_TRY_VOID(WriteImmutable(directory / (stem + ".canary-1.json"), attestation_bytes[0]));
    NIGHTCAP_TRY_VOID(WriteImmutable(directory / (stem + ".canary-2.json"), attestation_bytes[1]));
    NIGHTCAP_TRY_VOID(WriteImmutable(directory / (stem + ".json"), DumpJson(receipt)));
    return "approvals/" + stem + ".json";
}

Result<void> ValidateApproval(const Path& data_root, const std::string& approval_path, const PayloadMetadata& metadata,
                              const std::string& canonical_executable) {
    const std::string id = metadata.payload_id();
    if (!IsApprovalPathShape(approval_path, id)) {
        return fail("approval_path " + approval_path + " is not the approval path of " + id);
    }
    const Path directory = data_root / "approvals";
    struct stat directory_info{};
    if (lstat(directory.c_str(), &directory_info) != 0 || !S_ISDIR(directory_info.st_mode)) {
        return fail("the approvals directory " + directory.string() + " is missing or not a real directory");
    }
    const Path receipt_path = data_root / approval_path;
    std::error_code canonical_error;
    const Path resolved = std::filesystem::weakly_canonical(receipt_path, canonical_error);
    if (canonical_error || resolved.parent_path() != std::filesystem::weakly_canonical(directory, canonical_error)) {
        return fail("approval " + receipt_path.string() + " resolves outside the approvals directory");
    }
    const std::string name = receipt_path.string();
    NIGHTCAP_TRY_VOID(CheckTrustedFile(receipt_path));
    NIGHTCAP_TRY(receipt_bytes, ReadFileBounded(receipt_path, kReceiptLimit));
    NIGHTCAP_TRY(receipt, ParseJsonObject(receipt_bytes, name));

    const auto schema = receipt.find("schema_version");
    if (schema == receipt.end() || !schema->is_number_integer() || schema->get<long long>() != 1) {
        return fail("approval " + name + ": schema_version must be 1");
    }
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "status", "approved", name));
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "payload_id", id, name));
    const std::string generation = approval_path.substr(approval_path.size() - 5 - 40, 40);
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "generation", generation, name));
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "macho_uuid", metadata.macho_uuid, name));
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "payload_sha256", metadata.executable_sha256, name));
    const std::string fingerprint = PayloadFingerprint(metadata);
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "payload_fingerprint", fingerprint, name));
    NIGHTCAP_TRY_VOID(ExpectEqual(receipt, "canary_tier", "C", name));
    const auto runs = receipt.find("successful_runs");
    if (runs == receipt.end() || !runs->is_number_integer() || runs->get<long long>() != 2) {
        return fail("approval " + name + ": successful_runs must be 2");
    }
    NIGHTCAP_TRY(runtime_sha, StringField(receipt, "runtime_sha256", name));
    NIGHTCAP_TRY(canary_runtime_sha, StringField(receipt, "canary_runtime_sha256", name));
    if (!IsLowerHex(runtime_sha, 64) || runtime_sha != canary_runtime_sha) {
        return fail("approval " + name + ": runtime_sha256 is invalid or differs from canary_runtime_sha256");
    }
    NIGHTCAP_TRY(build_id, StringField(receipt, "runtime_build_id", name));
    if (!IsLowerHex(build_id, 40)) return fail("approval " + name + ": runtime_build_id is invalid");
    NIGHTCAP_TRY(recorded_path, StringField(receipt, "payload_path", name));
    const std::string suffix = "/payloads/" + id + "/RobloxPlayer.app/Contents/MacOS/RobloxPlayer";
    const bool path_ok = recorded_path == canonical_executable ||
                         (recorded_path.size() >= suffix.size() &&
                          recorded_path.compare(recorded_path.size() - suffix.size(), suffix.size(), suffix) == 0);
    if (!path_ok) return fail("approval " + name + ": payload_path does not name this payload");

    const auto hashes = receipt.find("canary_attestation_sha256");
    if (hashes == receipt.end() || !hashes->is_array() || hashes->size() != 2 || !(*hashes)[0].is_string() ||
        !(*hashes)[1].is_string()) {
        return fail("approval " + name + ": canary_attestation_sha256 must be two strings");
    }
    std::array<std::string, 2> recorded{(*hashes)[0].get<std::string>(), (*hashes)[1].get<std::string>()};
    std::array<std::string, 2> run_ids;
    const std::string stem = receipt_path.string().substr(0, receipt_path.string().size() - 5);
    for (int run = 1; run <= 2; ++run) {
        const std::size_t index = static_cast<std::size_t>(run - 1);
        const Path attestation_path = stem + ".canary-" + std::to_string(run) + ".json";
        const std::string where = attestation_path.string();
        NIGHTCAP_TRY_VOID(CheckTrustedFile(attestation_path));
        NIGHTCAP_TRY(bytes, ReadFileBounded(attestation_path, kReceiptLimit));
        NIGHTCAP_TRY(attestation, ParseJsonObject(bytes, where));
        if (Sha256Hex(bytes) != recorded[index]) {
            return fail("approval " + where + ": canary_attestation_sha256 does not match the attestation bytes");
        }
        const auto schema_version = attestation.find("schema_version");
        if (schema_version == attestation.end() || !schema_version->is_number_integer() ||
            schema_version->get<long long>() != 1) {
            return fail("approval " + where + ": schema_version must be 1");
        }
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "status", "passed", where));
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "canary_tier", "C", where));
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "payload_id", id, where));
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "payload_fingerprint", fingerprint, where));
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "runtime_sha256", runtime_sha, where));
        NIGHTCAP_TRY_VOID(ExpectEqual(attestation, "runtime_build_id", build_id, where));
        const auto number = attestation.find("run");
        if (number == attestation.end() || !number->is_number_integer() || number->get<long long>() != run) {
            return fail("approval " + where + ": run must be " + std::to_string(run));
        }
        NIGHTCAP_TRY(run_id, StringField(attestation, "run_id", where));
        NIGHTCAP_TRY(log_sha, StringField(attestation, "readiness_log_sha256", where));
        if (!IsLowerHex(log_sha, 64)) return fail("approval " + where + ": readiness_log_sha256 is invalid");
        run_ids[index] = run_id;
    }
    if (run_ids[0] == run_ids[1]) return fail("approval " + name + ": the two test launches share one run_id");
    if (Generation(build_id, fingerprint, recorded[0], recorded[1]) != generation) {
        return fail("approval " + name + ": generation does not match the recorded evidence");
    }
    return {};
}

}  // namespace nightcap::update
