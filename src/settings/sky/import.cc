// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <set>

#include "nightcap/update/zip_archive.h"
#include "settings/common/text.h"
#include "sky_internal.h"

namespace nightcap::settings {

using namespace sky_internal;

namespace {

constexpr std::string_view kLayoutFolders[] = {"platformcontent", "content", "pc", "android", "textures", "sky"};

class Importer {
public:
    Importer(const SkyPaths& paths, const std::stop_token& stop, const SkyProgress& progress, ImportLimits limits)
        : paths_(paths), stop_(stop), progress_(progress), limits_(limits), files_left_(limits.max_files) {
        std::error_code error;
        for (const fs::directory_entry& entry : fs::directory_iterator(paths.library, error)) {
            if (fs::exists(KeptMarkerPath(entry.path()), error)) taken_.insert(entry.path().filename().string());
        }
    }

    bool done() const { return stopped_ || stop_.stop_requested(); }

    void Folder(const fs::path& root, const std::string& hint, int level) {
        ScanBudget budget{files_left_, stop_, false};
        Result<std::vector<FaceGroup>> found = FindFaceGroups(root, budget);
        files_left_ = budget.files_left;
        if (!found) return Skip(hint, found.error().message);
        if (budget.exhausted) {
            Skip(hint, "too many files to search; choose the folder that holds the sky packs");
            stopped_ = true;
            return;
        }
        if (done()) return;
        std::vector<const FaceGroup*> packs;
        for (const FaceGroup& group : *found) {
            const bool beside_sky =
                group.prefix == "indoor512" && std::ranges::any_of(*found, [&](const FaceGroup& other) {
                    return other.folder == group.folder && other.prefix == "sky512" && other.complete();
                });
            if (beside_sky) continue;
            if (group.complete()) {
                packs.push_back(&group);
            } else if (group.count() >= 3) {
                Skip(Name(root, hint, group, *found, false), "check " + group.missing());
            }
        }
        for (const FaceGroup* pack : packs) {
            if (done()) return;
            Add(Name(root, hint, *pack, *found, packs.size() == 1), pack->faces(), level == 0);
        }
        if (level >= kMaxZipLevel) return;
        std::error_code error;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
        std::vector<fs::path> zips;
        for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
            if (it.depth() + 1 >= kSearchDepth) it.disable_recursion_pending();
            if (Lower(it->path().extension().string()) == ".zip" && it->is_regular_file(error))
                zips.push_back(it->path());
        }
        std::ranges::sort(zips);
        for (const fs::path& zip : zips) {
            if (done()) return;
            Zip(zip, zip.stem().string(), level + 1);
        }
    }

    void Zip(const fs::path& zip, const std::string& hint, int level) {
        Result<std::vector<update::ZipEntry>> entries = update::ListZipEntries(zip, limits_.max_files);
        if (!entries) return Skip(hint, entries.error().message);
        const fs::path temp = OwnedTemporary(paths_.library, "import");
        std::error_code error;
        fs::create_directory(temp, error);
        if (error) return Skip(hint, error.message());
        for (const update::ZipEntry& entry : *entries) {
            if (done()) break;
            if (entry.directory) continue;
            const fs::path name(entry.name);
            std::uintmax_t limit = 0;
            if (RecognizeFace(name)) {
                limit = kMaxFaceBytes;
            } else if (level < kMaxZipLevel && Lower(name.extension().string()) == ".zip") {
                limit = kMaxPackZipBytes;
            } else {
                continue;
            }
            if (entry.uncompressed_size > limit) {
                Skip(hint, entry.name + " too large (" + std::to_string(entry.uncompressed_size >> 20) + " MiB)");
                continue;
            }
            if (!Spend(entry.uncompressed_size)) break;
            Result<void> extracted =
                update::ExtractZipEntry(zip, entry.name, temp / name, static_cast<std::size_t>(limit));
            if (!extracted) Skip(hint, extracted.error().message);
        }
        if (!done()) Folder(temp, hint, level);
        fs::remove_all(temp, error);
    }

    ImportSummary summary;

private:
    void Skip(std::string item, std::string reason) { summary.skipped.push_back({std::move(item), std::move(reason)}); }

    bool Spend(std::uintmax_t bytes) {
        if (bytes_ + bytes > limits_.max_bytes) {
            if (!stopped_) Skip({}, "Stopped at the import size limit");
            stopped_ = true;
            return false;
        }
        bytes_ += bytes;
        return true;
    }

    std::string Name(const fs::path& root, const std::string& hint, const FaceGroup& group,
                     const std::vector<FaceGroup>& all, bool only) {
        std::string name = hint;
        if (!only) {
            const auto shared = std::ranges::count_if(all, [&](const FaceGroup& other) {
                return other.folder == group.folder && (other.complete() || other.count() >= 3);
            });
            std::error_code error;
            const fs::path rel = fs::relative(group.folder, root, error);
            if (shared > 1 && group.prefix != "sky512") {
                const fs::path& face =
                    *std::ranges::find_if(group.files, [](const auto& f) { return !f.empty(); })->begin();
                const std::string stem = face.stem().string();
                name = stem.substr(0, stem.size() - 3);
            } else if (!error && !rel.empty() && rel != "." &&
                       std::ranges::find(kLayoutFolders, Lower(rel.begin()->string())) == std::end(kLayoutFolders)) {
                name = rel.begin()->string();
            }
        }
        name = CleanName(name);
        std::string unique = name;
        for (int n = 2; taken_.contains(unique); ++n) unique = name + " " + std::to_string(n);
        return unique;
    }

    void Add(std::string name, const Faces& faces, bool spend) {
        taken_.insert(name);
        std::uintmax_t bytes = 0;
        for (const fs::path& face : faces) {
            if (Result<void> checked = CheckFaceImage(face); !checked) return Skip(name, checked.error().message);
            std::error_code error;
            bytes += fs::file_size(face, error);
        }
        if (spend && !Spend(bytes)) return;
        if (progress_) progress_(name);
        Result<void> added = AddPack(paths_.library, name, faces, false, stop_);
        if (added) {
            summary.added.push_back(std::move(name));
        } else if (!stop_.stop_requested()) {
            Skip(name, added.error().message);
        }
    }

    const SkyPaths& paths_;
    const std::stop_token& stop_;
    const SkyProgress& progress_;
    ImportLimits limits_;
    std::size_t files_left_;
    std::uintmax_t bytes_ = 0;
    bool stopped_ = false;
    std::set<std::string> taken_;
};

}

Result<ImportSummary> SkyStore::Import(const std::filesystem::path& source_in, std::stop_token stop,
                                       const SkyProgress& progress, ImportLimits limits) {
    std::string text = source_in.string();
    while (text.size() > 1 && text.back() == '/') text.pop_back();
    const fs::path source(text);
    NIGHTCAP_TRY(lock, LockLibrary(paths_.library));
    NIGHTCAP_TRY_VOID(runtime::RecoverFileTransaction(JournalPath(paths_.library)));
    RemoveStaleTemporaries(paths_.library);
    Importer importer(paths_, stop, progress, limits);
    std::error_code error;
    if (fs::is_directory(source, error)) {
        importer.Folder(source, source.filename().string(), 0);
    } else if (Lower(source.extension().string()) == ".zip" && fs::is_regular_file(source, error)) {
        importer.Zip(source, source.stem().string(), 1);
    } else {
        return fail("Choose a folder or a .zip file.");
    }
    ImportSummary summary = std::move(importer.summary);
    summary.cancelled = stop.stop_requested();
    if (summary.added.empty() && !summary.cancelled) {
        const std::string name = source.filename().string();
        return fail(summary.skipped.empty() ? "No sky packs in " + name + "."
                                            : "No sky in " + name + " could be imported.");
    }
    if (summary.added.size() == 1 && !summary.cancelled) {
        NIGHTCAP_TRY(faces, PickPack(paths_.library / summary.added.front()));
        NIGHTCAP_TRY(kept, KeepHandMade(paths_, stop));
        summary.kept_as = std::move(kept);
        NIGHTCAP_TRY(outcome, Install(paths_, &faces, summary.added.front(), stop, fault_));
        if (outcome == runtime::CommitOutcome::kCommitted) summary.switched_to = summary.added.front();
    }
    return summary;
}

}
