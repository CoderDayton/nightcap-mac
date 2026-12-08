// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/io/util.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <openssl/evp.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <system_error>
#include <vector>

#include "nightcap/runtime/env.h"

namespace nightcap::update {
namespace {

std::mutex& HookMutex() {
    static std::mutex mutex;
    return mutex;
}

FaultHook& Hook() {
    static FaultHook hook;
    return hook;
}

FreeSpaceFunction& FreeSpace() {
    static FreeSpaceFunction function;
    return function;
}

std::atomic<bool> g_crashed{false};

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0) close(fd_);
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }

private:
    int fd_;
};

std::uint64_t MibCeil(std::uint64_t bytes) { return (bytes + kMiB - 1) / kMiB; }

Result<void> RemoveEntry(const Path& path, std::uint64_t* freed) {
    struct stat info{};
    if (lstat(path.c_str(), &info) != 0) {
        if (errno == ENOENT) return {};
        return fail("cannot stat " + path.string() + ": " + StrError(errno));
    }
    if (S_ISDIR(info.st_mode)) {
        (void)chmod(path.c_str(), (info.st_mode & 07777) | S_IRWXU);
        std::error_code error;
        std::vector<Path> children;
        for (std::filesystem::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
            children.push_back(it->path());
        }
        if (error) return fail("cannot list " + path.string() + ": " + error.message());
        for (const Path& child : children) NIGHTCAP_TRY_VOID(RemoveEntry(child, freed));
        if (rmdir(path.c_str()) != 0 && errno != ENOENT) {
            return fail("cannot remove " + path.string() + ": " + StrError(errno));
        }
        return {};
    }
    if (freed != nullptr && S_ISREG(info.st_mode)) *freed += static_cast<std::uint64_t>(info.st_size);
    if (unlink(path.c_str()) != 0 && errno != ENOENT) {
        return fail("cannot remove " + path.string() + ": " + StrError(errno));
    }
    return {};
}

}  // namespace

void SetFaultHook(FaultHook hook) {
    std::lock_guard<std::mutex> lock(HookMutex());
    Hook() = std::move(hook);
}

bool Crashed() { return g_crashed.load(); }
void ResetCrashed() { g_crashed.store(false); }

bool FaultAt(std::string_view point) {
    FaultHook hook;
    {
        std::lock_guard<std::mutex> lock(HookMutex());
        hook = Hook();
    }
    if (!hook) return false;
    const FaultAction action = hook(point);
    if (action == FaultAction::kCrash) g_crashed.store(true);
    return action != FaultAction::kNone;
}

void SetFreeSpaceFunction(FreeSpaceFunction function) {
    std::lock_guard<std::mutex> lock(HookMutex());
    FreeSpace() = std::move(function);
}

Result<void> RequireFreeSpace(const Path& directory, std::uint64_t needed_bytes) {
    FreeSpaceFunction function;
    {
        std::lock_guard<std::mutex> lock(HookMutex());
        function = FreeSpace();
    }
    std::optional<std::uint64_t> available;
    if (function) {
        available = function(directory);
    } else {
        struct statvfs info{};
        if (statvfs(directory.c_str(), &info) == 0) {
            available = static_cast<std::uint64_t>(info.f_bavail) * static_cast<std::uint64_t>(info.f_frsize);
        }
    }
    if (!available) return fail("cannot read the free space of " + directory.string() + ": " + StrError(errno));
    if (*available < needed_bytes) {
        return fail("not enough free space in " + directory.string() + ": need " +
                    std::to_string(MibCeil(needed_bytes)) + " MiB, have " + std::to_string(*available / kMiB) + " MiB");
    }
    return {};
}

Sha256::Sha256() : context_(EVP_MD_CTX_new()) {
    EVP_DigestInit_ex(static_cast<EVP_MD_CTX*>(context_), EVP_sha256(), nullptr);
}

Sha256::~Sha256() { EVP_MD_CTX_free(static_cast<EVP_MD_CTX*>(context_)); }

void Sha256::Update(const void* data, std::size_t size) {
    EVP_DigestUpdate(static_cast<EVP_MD_CTX*>(context_), data, size);
}

std::string Sha256::FinishHex() {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    EVP_DigestFinal_ex(static_cast<EVP_MD_CTX*>(context_), digest.data(), &length);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(length * 2);
    for (unsigned int i = 0; i < length; ++i) {
        hex.push_back(kHex[digest[i] >> 4]);
        hex.push_back(kHex[digest[i] & 0x0F]);
    }
    return hex;
}

std::string Sha256Hex(std::string_view bytes) {
    Sha256 hash;
    hash.Update(bytes);
    return hash.FinishHex();
}

Result<std::string> Sha256File(const Path& path, std::uint64_t* size) {
    Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (fd.get() < 0) return fail("cannot open " + path.string() + ": " + StrError(errno));
    struct stat info{};
    if (fstat(fd.get(), &info) != 0 || !S_ISREG(info.st_mode)) {
        return fail("not a regular file: " + path.string());
    }
    Sha256 hash;
    std::vector<char> buffer(256 * 1024);
    std::uint64_t total = 0;
    while (true) {
        const ssize_t count = read(fd.get(), buffer.data(), buffer.size());
        if (count < 0) {
            if (errno == EINTR) continue;
            return fail("cannot read " + path.string() + ": " + StrError(errno));
        }
        if (count == 0) break;
        hash.Update(buffer.data(), static_cast<std::size_t>(count));
        total += static_cast<std::uint64_t>(count);
    }
    if (size != nullptr) *size = total;
    return hash.FinishHex();
}

bool IsLowerHex(std::string_view text, std::size_t length) {
    if (text.size() != length) return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool IsPayloadIdToken(std::string_view text) {
    if (text.empty() || text.size() > 128 || text.front() == '.') return false;
    for (const char c : text) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
                        c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::string ToLower(std::string_view text) {
    std::string lowered(text);
    for (char& c : lowered) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return lowered;
}

Result<std::optional<std::string>> ReadFileIfExists(const Path& path, std::uint64_t limit) {
    Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (fd.get() < 0) {
        if (errno == ENOENT) return std::optional<std::string>();
        return fail("cannot open " + path.string() + ": " + StrError(errno));
    }
    struct stat info{};
    if (fstat(fd.get(), &info) != 0) return fail("cannot stat " + path.string() + ": " + StrError(errno));
    if (!S_ISREG(info.st_mode)) return fail(path.string() + " is not a regular file");
    if (static_cast<std::uint64_t>(info.st_size) > limit) {
        return fail(path.string() + " is larger than " + std::to_string(limit) + " bytes");
    }
    std::string content;
    std::array<char, 65536> buffer{};
    while (true) {
        const ssize_t count = read(fd.get(), buffer.data(), buffer.size());
        if (count < 0) {
            if (errno == EINTR) continue;
            return fail("cannot read " + path.string() + ": " + StrError(errno));
        }
        if (count == 0) break;
        content.append(buffer.data(), static_cast<std::size_t>(count));
        if (content.size() > limit) return fail(path.string() + " is larger than " + std::to_string(limit) + " bytes");
    }
    return std::optional<std::string>(std::move(content));
}

Result<std::string> ReadFileBounded(const Path& path, std::uint64_t limit) {
    NIGHTCAP_TRY(content, ReadFileIfExists(path, limit));
    if (!content) return fail("cannot open " + path.string() + ": No such file or directory");
    return std::move(*content);
}

Result<nlohmann::json> ParseJsonObject(std::string_view text, const std::string& what) {
    nlohmann::json value = nlohmann::json::parse(text.begin(), text.end(), nullptr, false, true);
    if (value.is_discarded()) return fail(what + " is not valid JSON");
    if (!value.is_object()) return fail(what + " is not a JSON object");
    return value;
}

Result<std::optional<nlohmann::json>> ReadJsonIfExists(const Path& path, std::uint64_t limit) {
    NIGHTCAP_TRY(content, ReadFileIfExists(path, limit));
    if (!content) return std::optional<nlohmann::json>();
    NIGHTCAP_TRY(value, ParseJsonObject(*content, path.string()));
    return std::optional<nlohmann::json>(std::move(value));
}

std::string DumpJson(const nlohmann::json& value) {
    return value.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

std::int64_t NowEpoch() {
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string UtcTimestamp(std::int64_t epoch) {
    const std::time_t seconds = static_cast<std::time_t>(epoch);
    std::tm parts{};
    gmtime_r(&seconds, &parts);
    std::array<char, 32> text{};
    std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%SZ", &parts);
    return text.data();
}

std::uint64_t MonotonicNanoseconds() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

Result<void> MakeDirectories(const Path& path, mode_t mode) {
    struct stat info{};
    if (stat(path.c_str(), &info) == 0) {
        if (S_ISDIR(info.st_mode)) return {};
        return fail(path.string() + " exists and is not a directory");
    }
    if (path.has_parent_path() && path.parent_path() != path)
        NIGHTCAP_TRY_VOID(MakeDirectories(path.parent_path(), mode));
    if (mkdir(path.c_str(), mode) != 0 && errno != EEXIST) {
        return fail("cannot create " + path.string() + ": " + StrError(errno));
    }
    return {};
}

Result<void> SyncDirectory(const Path& directory) {
    Fd fd(open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (fd.get() < 0) return fail("cannot open " + directory.string() + ": " + StrError(errno));
    if (fsync(fd.get()) != 0) return fail("cannot sync " + directory.string() + ": " + StrError(errno));
    return {};
}

Result<void> RemoveTreeWritable(const Path& path, std::uint64_t* freed_bytes) { return RemoveEntry(path, freed_bytes); }

bool TraceEnabled() {
    const runtime::ProcessEnvironment environment;
    for (const char* name : {"NIGHTCAP_UPDATE_TRACE", "NIGHTCAP_TRACE_ALL", "NIGHTCAP_FULL_TRACE"}) {
        if (runtime::enabled(environment, name)) return true;
    }
    return false;
}

void Log(const std::string& line) {
    std::fputs(line.c_str(), stderr);
    std::fputc('\n', stderr);
}

std::string StrError(int error_number) { return std::error_code(error_number, std::generic_category()).message(); }

}  // namespace nightcap::update
