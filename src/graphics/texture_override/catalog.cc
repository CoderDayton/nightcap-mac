// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <system_error>
#include <vector>

#include "png_io.h"
#include "resample.h"

namespace nightcap::graphics::texture {
namespace {

std::optional<std::uint32_t> ParseDecimal(std::string_view text) {
    if (text.empty() || text.front() < '0' || text.front() > '9') return std::nullopt;
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size() || value == 0) return std::nullopt;
    return value;
}

bool IsPng(const std::filesystem::path& path) {
    const std::string extension = path.extension().string();
    return extension.size() == 4 && std::equal(extension.begin(), extension.end(), ".png", [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == b;
           });
}

}

std::uint64_t HashBytes(const std::uint8_t* bytes, std::size_t size, std::uint64_t hash) {
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= kFnvPrime;
    }
    return hash;
}

std::uint64_t HashRows(const std::uint8_t* bytes, std::size_t pitch, std::size_t row_bytes, std::uint32_t rows) {
    std::uint64_t hash = kFnvOffset;
    for (std::uint32_t row = 0; row < rows; ++row) hash = HashBytes(bytes + row * pitch, row_bytes, hash);
    return hash;
}

std::string HashName(std::uint64_t hash) {
    std::array<char, 17> text{};
    std::snprintf(text.data(), text.size(), "%016llx", static_cast<unsigned long long>(hash));
    return text.data();
}

std::string OverrideFileName(const OverrideKey& key) {
    return HashName(key.hash) + "_" + std::to_string(key.width) + "x" + std::to_string(key.height) + ".png";
}

std::optional<OverrideKey> ParseOverrideName(std::string_view stem) {
    constexpr std::size_t kHexDigits = 16;
    if (stem.size() < kHexDigits + 4 || stem[kHexDigits] != '_') return std::nullopt;
    OverrideKey key;
    const std::string_view hex = stem.substr(0, kHexDigits);
    if (!std::all_of(hex.begin(), hex.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); })) {
        return std::nullopt;
    }
    std::from_chars(hex.data(), hex.data() + hex.size(), key.hash, 16);
    const std::string_view size = stem.substr(kHexDigits + 1);
    const std::size_t x = size.find('x');
    if (x == std::string_view::npos) return std::nullopt;
    const std::optional<std::uint32_t> width = ParseDecimal(size.substr(0, x));
    const std::optional<std::uint32_t> height = ParseDecimal(size.substr(x + 1));
    if (!width || !height) return std::nullopt;
    key.width = *width;
    key.height = *height;
    return key;
}

Catalog::Catalog(std::filesystem::path dir, std::size_t cache_bytes)
    : dir_(std::move(dir)), budget_(cache_bytes), index_(Scan()) {}

// A file is reported once, not again on every rescan.
Catalog::Index Catalog::Scan() {
    Index index;
    if (dir_.empty()) return index;
    std::error_code error;
    std::vector<std::filesystem::path> pngs;
    for (std::filesystem::directory_iterator it(dir_, error), end; !error && it != end; it.increment(error)) {
        // Its own error: a dangling link must not end the scan.
        std::error_code type_error;
        if (IsPng(it->path()) && it->is_regular_file(type_error)) pngs.push_back(it->path());
    }
    std::sort(pngs.begin(), pngs.end());
    std::vector<PrefetchCandidate> candidates;
    std::set<std::filesystem::path> reported;
    for (const std::filesystem::path& path : pngs) {
        const bool fresh = !reported_.contains(path);
        const std::optional<OverrideKey> key = ParseOverrideName(path.stem().native());
        if (!key) {
            if (fresh) {
                std::fprintf(
                    stderr,
                    "  [texture] override skipped: %s; name it <hash>_<width>x<height>.png with the original size, "
                    "as NIGHTCAP_TEXTURE_DUMP_DIR writes it\n",
                    path.c_str());
            }
            reported.insert(path);
            continue;
        }
        std::error_code ignored;
        File file{path, std::filesystem::last_write_time(path, ignored), std::filesystem::file_size(path, ignored)};
        if (ignored) file.bytes = 0;
        const auto [kept, inserted] = index.files.emplace(*key, file);
        if (!inserted) {
            if (fresh) {
                std::fprintf(stderr, "  [texture] override duplicate: %s has the same hash and size as %s; using %s\n",
                             path.c_str(), kept->second.path.c_str(), kept->second.path.c_str());
            }
            reported.insert(path);
            continue;
        }
        index.sizes.emplace(key->width, key->height);
        candidates.push_back({*key, file.modified, file.bytes});
    }
    reported_ = std::move(reported);
    index.prefetch_order = PrefetchOrder(std::move(candidates));
    return index;
}

CatalogChange Catalog::Rescan() {
    Index next = Scan();
    CatalogChange change;
    {
        const std::unique_lock guard(index_lock_);
        for (const auto& [key, file] : next.files) {
            const auto was = index_.files.find(key);
            if (was == index_.files.end()) {
                change.added.push_back(key);
            } else if (was->second.path != file.path || was->second.modified != file.modified ||
                       was->second.bytes != file.bytes) {
                change.changed.push_back(key);
            }
        }
        for (const auto& [key, file] : index_.files) {
            if (!next.files.contains(key)) change.removed.push_back(key);
        }
        index_ = std::move(next);
    }
    const std::lock_guard guard(lock_);
    ++epoch_;
    for (const OverrideKey& key : change.added) failed_.erase(key);
    for (const OverrideKey& key : change.changed) Forget(key);
    for (const OverrideKey& key : change.removed) Forget(key);
    return change;
}

void Catalog::Forget(const OverrideKey& key) {
    failed_.erase(key);
    const auto hit = cache_.find(key);
    if (hit == cache_.end()) return;
    cached_bytes_ -= hit->second.bytes;
    recent_.erase(hit->second.recent);
    cache_.erase(hit);
}

std::vector<OverrideKey> PrefetchOrder(std::vector<PrefetchCandidate> candidates) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const PrefetchCandidate& a, const PrefetchCandidate& b) {
        if (a.modified != b.modified) return a.modified > b.modified;
        return a.file_bytes < b.file_bytes;
    });
    std::vector<OverrideKey> order;
    order.reserve(candidates.size());
    for (const PrefetchCandidate& each : candidates) order.push_back(each.key);
    return order;
}

bool Catalog::empty() const {
    const std::shared_lock guard(index_lock_);
    return index_.files.empty();
}

std::size_t Catalog::size() const {
    const std::shared_lock guard(index_lock_);
    return index_.files.size();
}

bool Catalog::HasSize(std::uint32_t width, std::uint32_t height) const {
    const std::shared_lock guard(index_lock_);
    return index_.sizes.contains({width, height});
}

std::optional<std::filesystem::path> Catalog::Find(const OverrideKey& key) const {
    const std::shared_lock guard(index_lock_);
    const auto found = index_.files.find(key);
    if (found == index_.files.end()) return std::nullopt;
    return found->second.path;
}

std::vector<OverrideKey> Catalog::keys() const {
    const std::shared_lock guard(index_lock_);
    std::vector<OverrideKey> keys;
    keys.reserve(index_.files.size());
    for (const auto& [key, file] : index_.files) keys.push_back(key);
    return keys;
}

std::vector<OverrideKey> Catalog::prefetch_order() const {
    const std::shared_lock guard(index_lock_);
    return index_.prefetch_order;
}

bool Catalog::Unreadable(const OverrideKey& key) const {
    const std::lock_guard guard(lock_);
    return failed_.contains(key);
}

std::size_t Catalog::cached_bytes() const {
    const std::lock_guard guard(lock_);
    return cached_bytes_;
}

bool Catalog::has_room() const {
    const std::lock_guard guard(lock_);
    return cached_bytes_ < budget_;
}

bool Catalog::Insert(const OverrideKey& key, const Chain& chain, Fill fill) {
    std::size_t bytes = 0;
    for (const RgbaImage& level : *chain) bytes += level.pixels.size();
    if (bytes > budget_) return false;
    if (fill == Fill::kNoEvict && cached_bytes_ + bytes > budget_) return false;
    recent_.push_front(key);
    cache_.emplace(key, Entry{chain, bytes, recent_.begin()});
    cached_bytes_ += bytes;
    while (cached_bytes_ > budget_ && !recent_.empty()) {
        const auto oldest = cache_.find(recent_.back());
        cached_bytes_ -= oldest->second.bytes;
        cache_.erase(oldest);
        recent_.pop_back();
    }
    return true;
}

Catalog::Chain Catalog::Load(const OverrideKey& key) { return Get(key, Fill::kEvict, nullptr); }

bool Catalog::Prefetch(const OverrideKey& key) {
    bool stored = true;
    Get(key, Fill::kNoEvict, &stored);
    return stored;
}

Catalog::Chain Catalog::Get(const OverrideKey& key, Fill fill, bool* stored) {
    const std::optional<std::filesystem::path> path = Find(key);
    if (!path) return nullptr;
    std::unique_lock guard(lock_);
    if (const auto hit = cache_.find(key); hit != cache_.end()) {
        if (fill == Fill::kEvict) recent_.splice(recent_.begin(), recent_, hit->second.recent);
        return hit->second.chain;
    }
    if (failed_.contains(key)) return nullptr;
    if (const auto waiting = loading_.find(key); waiting != loading_.end()) {
        const std::shared_future<Chain> future = waiting->second;
        guard.unlock();
        return future.get();
    }
    std::promise<Chain> promise;
    loading_.emplace(key, promise.get_future().share());
    const std::uint64_t epoch = epoch_;
    guard.unlock();

    Result<RgbaImage> decoded = ReadPng(*path);
    Chain chain;
    if (decoded) {
        if (fill == Fill::kEvict) {
            std::fprintf(stderr, "  [texture] override loaded: %s (%ux%u)\n", path->c_str(), decoded->width,
                         decoded->height);
        }
        if (std::uint64_t{decoded->width} * key.height != std::uint64_t{decoded->height} * key.width) {
            std::fprintf(stderr,
                         "  [texture] override shape: %s is %ux%u but its name says %ux%u, so it shows stretched\n",
                         path->c_str(), decoded->width, decoded->height, key.width, key.height);
        }
        const std::uint32_t levels = FullMipCount(decoded->width, decoded->height);
        chain = std::make_shared<const std::vector<RgbaImage>>(BuildMipChain(std::move(*decoded), levels));
    } else {
        std::fprintf(stderr, "  [texture] override unreadable: %s: %s\n", path->c_str(),
                     decoded.error().message.c_str());
    }

    guard.lock();
    loading_.erase(key);
    // The file changed while it was read; keep nothing from the old one.
    if (epoch != epoch_) {
        guard.unlock();
        promise.set_value(chain);
        return chain;
    }
    if (chain != nullptr) {
        const bool kept = Insert(key, chain, fill);
        if (stored != nullptr) *stored = kept;
    } else {
        failed_.insert(key);
        if (stored != nullptr) *stored = false;
    }
    guard.unlock();
    promise.set_value(chain);
    return chain;
}

}
