// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "nightcap/diagnostics/support_bundle.h"

#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <nlohmann/json.hpp>
#include <system_error>
#include <vector>

#include "nightcap/diagnostics/log_sanitizer.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::diagnostics {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kPayloadStateBytes = 1u << 20;
constexpr std::size_t kMinimumLogBytes = 1000;
constexpr std::size_t kMaximumLogBytes = 1u << 20;

std::size_t log_bytes(const runtime::Environment& environment) {
    const std::optional<std::string> text = environment.Get("NIGHTCAP_SUPPORT_MAX_LOG_BYTES");
    if (!text || text->empty() || text->size() > 8) return kDefaultSupportLogBytes;
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), value);
    if (error != std::errc() || end != text->data() + text->size()) return kDefaultSupportLogBytes;
    if (value < kMinimumLogBytes || value > kMaximumLogBytes) return kDefaultSupportLogBytes;
    return value;
}

bool is_hex_uuid(std::string_view text) {
    return text.size() == 32 && std::all_of(text.begin(), text.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
           });
}

std::string payload_summary(const fs::path& state_file) {
    const runtime::TextRead state = runtime::ReadTextFile(state_file, true, kPayloadStateBytes);
    if (!state || state.missing || state.text.size() > kPayloadStateBytes) return "status=unavailable\n";
    const nlohmann::json current = nlohmann::json::parse(state.text, nullptr, false, true);
    if (current.is_discarded() || !current.is_object()) return "status=unavailable\n";
    const auto text = [&current](const char* key) -> std::string {
        const auto found = current.find(key);
        return found != current.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    const std::string payload = text("payload_id");
    const std::string version = text("version_name");
    const std::string uuid = text("macho_uuid");
    if (!IsDiagnosticToken(payload) || !IsDiagnosticToken(version) || !is_hex_uuid(uuid)) return "status=unavailable\n";
    return "status=active\npayload_id=" + payload + "\nversion_name=" + version + "\nmacho_uuid=" + uuid + "\n";
}

std::string runtime_summary(const SupportBundleRequest& request) {
    utsname host{};
    const bool named = ::uname(&host) == 0;
    std::string text = "schema=3\nformat=native-directory\ncontext=launch\nreason=";
    text += request.reason == SupportReason::kCrash ? "crash" : "exit-failure";
    text += "\nexit_code=" + std::to_string(request.exit_code) + "\n";
    text += std::string("kernel_name=") + (named ? host.sysname : "unknown") + "\n";
    text += std::string("kernel_release=") + (named ? host.release : "unknown") + "\n";
    text += std::string("architecture=") + (named ? host.machine : "unknown") + "\n";
    return text;
}

bool same_place(const fs::path& a, const fs::path& b) { return a.lexically_normal() == b.lexically_normal(); }

void prune_bundles(const fs::path& root) {
    struct Entry {
        fs::file_time_type modified;
        fs::path path;
    };
    std::vector<Entry> bundles;
    std::error_code error;
    for (fs::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        std::error_code status_error;
        if (!it->path().filename().string().starts_with(kSupportBundlePrefix) || it->is_symlink(status_error) ||
            !it->is_directory(status_error)) {
            continue;
        }
        bundles.push_back({it->last_write_time(status_error), it->path()});
    }
    std::sort(bundles.begin(), bundles.end(), [](const Entry& a, const Entry& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.path.filename() > b.path.filename();
    });
    for (std::size_t i = kSupportBundlesKept; i < bundles.size(); ++i) {
        std::error_code removed;
        fs::remove_all(bundles[i].path, removed);
    }
}

Result<void> write_bundle(const fs::path& bundle, const runtime::Environment& environment, const runtime::Paths& paths,
                          const SupportBundleRequest& request) {
    NIGHTCAP_TRY_VOID(runtime::CreatePrivateFile(bundle / "runtime.txt", runtime_summary(request)));
    NIGHTCAP_TRY_VOID(
        runtime::CreatePrivateFile(bundle / "payload.txt", payload_summary(paths.data_root() / "current.json")));
    std::string tail;
    if (!request.source_log.empty()) {
        tail = runtime::ReadTextTail(request.source_log, log_bytes(environment)).value_or(std::string());
    }
    return runtime::CreatePrivateFile(bundle / "recent.log", SanitizeSupportLog(tail, paths.home().string()));
}

}

Result<std::optional<fs::path>> CollectFailureSupportBundle(const runtime::Environment& environment,
                                                            const runtime::Paths& paths,
                                                            const SupportBundleRequest& request) {
    if (runtime::enabled(environment, "NIGHTCAP_DISABLE_SUPPORT_BUNDLE")) return std::optional<fs::path>();
    if (request.exit_code < 0 || request.exit_code > 255) return fail("invalid support bundle request");
    const std::optional<std::string> chosen = environment.Get("NIGHTCAP_SUPPORT_OUTPUT_ROOT");
    const bool user_root = chosen && !chosen->empty();
    const fs::path root = user_root ? fs::path(*chosen) : paths.state_root() / "support";
    if (!root.is_absolute() || same_place(root, paths.state_root()) || same_place(root, paths.data_root()) ||
        same_place(root, paths.cache_root())) {
        return fail("support output must be a dedicated absolute directory");
    }
    const runtime::ExistingDirectory existing =
        user_root ? runtime::ExistingDirectory::kKeepMode : runtime::ExistingDirectory::kMakePrivate;
    if (const Result<void> made = runtime::EnsurePrivateDirectory(root, existing); !made) {
        return fail("cannot create private support directory: " + made.error().message);
    }
    const fs::path bundle = root / (std::string(kSupportBundlePrefix) + std::to_string(std::time(nullptr)) + "-" +
                                    std::to_string(::getpid()));
    if (::mkdir(bundle.c_str(), S_IRWXU) != 0 || ::chmod(bundle.c_str(), S_IRWXU) != 0) {
        return fail(runtime::ErrnoMessage("cannot create support bundle", errno));
    }
    if (const Result<void> written = write_bundle(bundle, environment, paths, request); !written) {
        std::error_code removed;
        fs::remove_all(bundle, removed);
        return fail("cannot write support-bundle file: " + written.error().message);
    }
    prune_bundles(root);
    std::fprintf(stderr, "[nightcap] support bundle: %s\n", bundle.c_str());
    return std::optional<fs::path>(bundle);
}

}
