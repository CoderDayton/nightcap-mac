// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

inline constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t HashBytes(const std::uint8_t* bytes, std::size_t size, std::uint64_t hash = kFnvOffset);
std::uint64_t HashRows(const std::uint8_t* bytes, std::size_t pitch, std::size_t row_bytes, std::uint32_t rows);
std::string HashName(std::uint64_t hash);
std::string OverrideFileName(const OverrideKey& key);
std::optional<OverrideKey> ParseOverrideName(std::string_view stem);

struct PrefetchCandidate {
    OverrideKey key;
    std::filesystem::file_time_type modified;
    std::uintmax_t file_bytes = 0;
};

std::vector<OverrideKey> PrefetchOrder(std::vector<PrefetchCandidate> candidates);

struct CatalogChange {
    std::vector<OverrideKey> added;
    std::vector<OverrideKey> changed;
    std::vector<OverrideKey> removed;
    bool empty() const { return added.empty() && changed.empty() && removed.empty(); }
};

class Catalog {
public:
    using Chain = std::shared_ptr<const std::vector<RgbaImage>>;

    Catalog(std::filesystem::path dir, std::size_t cache_bytes);

    const std::filesystem::path& dir() const { return dir_; }
    bool empty() const;
    std::size_t size() const;
    bool HasSize(std::uint32_t width, std::uint32_t height) const;
    std::optional<std::filesystem::path> Find(const OverrideKey& key) const;
    std::vector<OverrideKey> keys() const;
    std::vector<OverrideKey> prefetch_order() const;
    Chain Load(const OverrideKey& key);
    bool Prefetch(const OverrideKey& key);
    bool Unreadable(const OverrideKey& key) const;
    std::size_t cached_bytes() const;
    bool has_room() const;

    // Reads the folder again; decoded images of changed or removed files are dropped.
    CatalogChange Rescan();

private:
    struct File {
        std::filesystem::path path;
        std::filesystem::file_time_type modified;
        std::uintmax_t bytes = 0;
    };
    struct Index {
        std::map<OverrideKey, File> files;
        std::vector<OverrideKey> prefetch_order;
        std::set<std::pair<std::uint32_t, std::uint32_t>> sizes;
    };
    struct Entry {
        Chain chain;
        std::size_t bytes = 0;
        std::list<OverrideKey>::iterator recent;
    };
    enum class Fill { kEvict, kNoEvict };
    Index Scan();
    Chain Get(const OverrideKey& key, Fill fill, bool* stored);
    bool Insert(const OverrideKey& key, const Chain& chain, Fill fill);
    void Forget(const OverrideKey& key);

    std::filesystem::path dir_;
    std::size_t budget_;
    std::set<std::filesystem::path> reported_;

    mutable std::shared_mutex index_lock_;
    Index index_;

    mutable std::mutex lock_;
    std::map<OverrideKey, Entry> cache_;
    std::list<OverrideKey> recent_;
    std::map<OverrideKey, std::shared_future<Chain>> loading_;
    std::set<OverrideKey> failed_;
    std::size_t cached_bytes_ = 0;
    std::uint64_t epoch_ = 0;
};

}
