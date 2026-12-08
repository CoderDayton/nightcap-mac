// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/io/tree_hash.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

namespace nightcap::update {

const std::string* TreeDigest::FindFile(std::string_view relative_path) const {
    for (const FileDigest& file : files) {
        if (file.path == relative_path) return &file.sha256;
    }
    return nullptr;
}

void TreeHashBuilder::Add(std::string relative_path, std::string file_sha256) {
    files_.push_back({std::move(relative_path), std::move(file_sha256)});
}

TreeDigest TreeHashBuilder::Finish() {
    std::sort(files_.begin(), files_.end(), [](const FileDigest& a, const FileDigest& b) { return a.path < b.path; });
    Sha256 hash;
    for (const FileDigest& file : files_) {
        hash.Update(file.sha256);
        hash.Update("  ");
        hash.Update(file.path);
        hash.Update(std::string_view("\0", 1));
    }
    TreeDigest digest;
    digest.sha256_tree = hash.FinishHex();
    digest.file_count = files_.size();
    digest.files = std::move(files_);
    files_.clear();
    return digest;
}

Result<TreeDigest> HashTree(const Path& directory, unsigned threads) {
    std::vector<std::pair<std::string, Path>> files;
    std::error_code error;
    std::filesystem::recursive_directory_iterator it(directory, std::filesystem::directory_options::none, error);
    if (error) return fail("cannot read " + directory.string() + ": " + error.message());
    for (const std::filesystem::recursive_directory_iterator end; it != end; it.increment(error)) {
        if (error) return fail("cannot read " + directory.string() + ": " + error.message());
        const std::filesystem::file_status status = it->symlink_status(error);
        if (error) return fail("cannot stat " + it->path().string() + ": " + error.message());
        if (std::filesystem::is_directory(status)) continue;
        if (!std::filesystem::is_regular_file(status)) {
            return fail("unsupported entry (symbolic link or special file) in the payload: " + it->path().string());
        }
        files.emplace_back(it->path().lexically_relative(directory).generic_string(), it->path());
    }
    if (error) return fail("cannot read " + directory.string() + ": " + error.message());

    if (threads == 0) threads = std::min(std::max(std::thread::hardware_concurrency(), 1U), 4U);
    threads = std::min<unsigned>(threads, static_cast<unsigned>(std::max<std::size_t>(files.size(), 1)));
    std::vector<std::string> digests(files.size());
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::mutex error_mutex;
    std::string first_error;
    const auto work = [&] {
        while (!failed.load()) {
            const std::size_t index = next.fetch_add(1);
            if (index >= files.size()) return;
            auto digest = Sha256File(files[index].second);
            if (!digest) {
                std::lock_guard<std::mutex> lock(error_mutex);
                if (!failed.exchange(true)) first_error = digest.error().message;
                return;
            }
            digests[index] = std::move(*digest);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < threads; ++i) pool.emplace_back(work);
    work();
    for (std::thread& worker : pool) worker.join();
    if (failed.load()) return fail(first_error);

    TreeHashBuilder builder;
    for (std::size_t i = 0; i < files.size(); ++i) builder.Add(std::move(files[i].first), std::move(digests[i]));
    return builder.Finish();
}

}  // namespace nightcap::update
