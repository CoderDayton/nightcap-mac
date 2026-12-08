// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/bootstrap.h"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <vector>

#include "keys.h"
#include "nightcap/config/config_file.h"
#include "nightcap/config/load.h"
#include "nightcap/config/yaml_document.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kHeader =
    "# Nightcap configuration. It is created once with mode 0600, and Nightcap\n"
    "# never replaces your edits. Remove the # in front of a setting to use it.\n"
    "version: 1\n";

std::vector<std::string_view> Split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    for (std::size_t start = 0;;) {
        const std::size_t end = std::min(text.find(separator, start), text.size());
        parts.push_back(text.substr(start, end - start));
        if (end == text.size()) return parts;
        start = end + 1;
    }
}

bool AllCommented(std::string_view section) {
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        if (doc.path.starts_with(section) && doc.path.size() > section.size() && doc.path[section.size()] == '.' &&
            !doc.commented) {
            return false;
        }
    }
    return true;
}

std::string Generate() {
    std::string out(kHeader);
    std::vector<std::string_view> open;
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        const std::vector<std::string_view> segments = Split(doc.path, '.');
        const std::size_t sections = segments.size() - 1;
        std::size_t common = 0;
        while (common < open.size() && common < sections && open[common] == segments[common]) ++common;
        open.resize(common);
        for (std::size_t i = common; i < sections; ++i) {
            if (i == 0) out += "\n";
            const std::size_t length =
                static_cast<std::size_t>(segments[i].data() + segments[i].size() - doc.path.data());
            const bool commented = i > 0 && AllCommented(doc.path.substr(0, length));
            out += std::string(2 * i, ' ') + (commented ? "# " : "") + std::string(segments[i]) + ":\n";
            open.push_back(segments[i]);
        }
        const std::string indent(2 * sections, ' ');
        if (!doc.doc.empty()) {
            for (std::string_view line : Split(doc.doc, '\n')) out += indent + "# " + std::string(line) + "\n";
        }
        out +=
            indent + (doc.commented ? "# " : "") + std::string(segments.back()) + ": " + QuotedScalar(doc.value) + "\n";
    }
    return out;
}

class NoEnvironment final : public runtime::Environment {
public:
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

struct Import {
    std::optional<std::string> text;
    std::string warning;
};

Import ReadOldFile(const fs::path& from_0x) {
    const auto skipped = [&](const std::string& reason) {
        return Import{std::nullopt, reason + "; starting from the default settings instead"};
    };
    const ConfigText read = ReadOptionalTextFile(from_0x, kMaximumConfigBytes);
    if (!read) return skipped(read.error);
    if (read.missing) return {};
    const NoEnvironment none;
    if (const LoadResult loaded = LoadText(none, read.text); !loaded) {
        return skipped(from_0x.string() + ": " + loaded.error);
    }
    const std::vector<Edit> retired = RetiredKeyEdits(read.text);
    const TextEdit stripped = ApplyConfigEdits(read.text, retired);
    if (!stripped) return skipped(from_0x.string() + ": " + stripped.error);
    if (const LoadResult loaded = LoadText(none, stripped.text); !loaded) {
        return skipped(from_0x.string() + ": " + loaded.error);
    }
    return {stripped.text, {}};
}

std::string Inspect(const fs::path& file, bool* exists) {
    struct stat info{};
    *exists = false;
    if (::lstat(file.c_str(), &info) != 0) {
        if (errno == ENOENT) return {};
        return runtime::ErrnoMessage("cannot inspect first-run configuration", errno);
    }
    if (S_ISLNK(info.st_mode)) return "refusing symlink runtime configuration";
    if (!S_ISREG(info.st_mode)) return "runtime configuration must be a regular file";
    *exists = true;
    return {};
}

}

std::string_view DefaultConfigYaml() {
    static const std::string text = Generate();
    return text;
}

std::optional<std::string_view> DefaultSettingText(std::string_view key) {
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        if (doc.path != key) continue;
        const bool none = std::ranges::find(keys::kNoDefaultInSettings, key) != std::end(keys::kNoDefaultInSettings);
        return none ? std::string_view() : doc.value;
    }
    return std::nullopt;
}

BootstrapResult EnsureConfigFile(const fs::path& config_file, const fs::path& from_0x) {
    BootstrapResult result;
    if (config_file.empty() || !config_file.has_filename()) {
        result.error = "first-run configuration path must name a file";
        return result;
    }
    bool exists = false;
    result.error = Inspect(config_file, &exists);
    if (!result.error.empty() || exists) return result;
    std::string contents(DefaultConfigYaml());
    if (!from_0x.empty()) {
        Import imported = ReadOldFile(from_0x);
        result.warning = std::move(imported.warning);
        if (imported.text) {
            contents = std::move(*imported.text);
            result.imported = true;
        }
    }
    if (config_file.has_parent_path()) {
        const Result<void> directory =
            runtime::EnsurePrivateDirectory(config_file.parent_path(), runtime::ExistingDirectory::kKeepMode);
        if (!directory) {
            result.error = "cannot create configuration directory: " + directory.error().message;
            return result;
        }
    }
    const Result<bool> created = CreateFileOnce(config_file, contents);
    if (!created) {
        result.error = created.error().message;
        return result;
    }
    result.created = *created;
    if (!*created) {
        result.imported = false;
        result.error = Inspect(config_file, &exists);
        if (result.error.empty() && !exists) result.error = "runtime configuration disappeared during creation";
    }
    return result;
}

}
