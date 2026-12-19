// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/ca_bundle.h"

#include <fcntl.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::network {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMaximumSourceBytes = 4u << 20;

struct BioDeleter {
    void operator()(BIO* bio) const { BIO_free(bio); }
};
struct X509Deleter {
    void operator()(X509* certificate) const { X509_free(certificate); }
};
using BioPtr = std::unique_ptr<BIO, BioDeleter>;
using X509Ptr = std::unique_ptr<X509, X509Deleter>;

class ErrorQueueGuard {
public:
    ErrorQueueGuard() { ERR_clear_error(); }
    ErrorQueueGuard(const ErrorQueueGuard&) = delete;
    ErrorQueueGuard& operator=(const ErrorQueueGuard&) = delete;
    ~ErrorQueueGuard() { ERR_clear_error(); }
};

int no_passphrase(char*, int, int, void*) { return -1; }

bool same_file(const fs::path& a, const fs::path& b) {
    if (a.lexically_normal() == b.lexically_normal()) return true;
    std::error_code error;
    return fs::equivalent(a, b, error) && !error;
}

// A regular file of at most 4 MiB, read without following it into a FIFO or tty.
std::optional<std::string> read_pem_file(const fs::path& path) {
    if (!path.is_absolute()) return std::nullopt;
    UniqueFd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK));
    if (file.get() < 0) return std::nullopt;
    struct stat info{};
    if (::fstat(file.get(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 1 ||
        static_cast<std::size_t>(info.st_size) > kMaximumSourceBytes) {
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(info.st_size) + 1, '\0');
    std::size_t total = 0;
    while (total < text.size()) {
        const ssize_t got = ::read(file.get(), text.data() + total, text.size() - total);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return std::nullopt;
        if (got == 0) break;
        total += static_cast<std::size_t>(got);
    }
    if (total < 1 || total > kMaximumSourceBytes) return std::nullopt;
    text.resize(total);
    return text;
}

// Every certificate in the text; keys and comments between them are skipped.
std::optional<std::vector<X509Ptr>> parse_certificates(const std::string& text) {
    BioPtr bio(BIO_new_mem_buf(text.data(), static_cast<int>(text.size())));
    if (!bio) return std::nullopt;
    std::vector<X509Ptr> found;
    ERR_clear_error();
    while (X509* certificate = PEM_read_bio_X509(bio.get(), nullptr, no_passphrase, nullptr)) {
        found.emplace_back(certificate);
    }
    const unsigned long error = ERR_peek_last_error();
    ERR_clear_error();
    const bool at_end = ERR_GET_LIB(error) == ERR_LIB_PEM && ERR_GET_REASON(error) == PEM_R_NO_START_LINE;
    if (error != 0 && !at_end) return std::nullopt;
    return found;
}

Result<std::vector<X509Ptr>> load_bundle(const fs::path& path, const std::string& failure) {
    const std::optional<std::string> text = read_pem_file(path);
    if (!text) return fail(failure);
    std::optional<std::vector<X509Ptr>> found = parse_certificates(*text);
    if (!found) return fail(failure);
    return std::move(*found);
}

Result<void> save_bundle(const fs::path& bundle, const std::vector<const X509*>& certificates,
                         const std::string& failure) {
    BioPtr out(BIO_new(BIO_s_mem()));
    if (!out) return fail(failure);
    for (const X509* certificate : certificates) {
        if (PEM_write_bio_X509(out.get(), certificate) != 1) return fail(failure);
    }
    char* data = nullptr;
    const long size = BIO_get_mem_data(out.get(), &data);
    if (size < 0 || (size > 0 && data == nullptr)) return fail(failure);
    std::error_code error;
    if (bundle.has_parent_path()) fs::create_directories(bundle.parent_path(), error);
    if (error) return fail(failure);
    const Result<fs::path> temporary =
        runtime::WritePrivateTemporary(bundle, std::string_view(data, static_cast<std::size_t>(size)));
    if (!temporary) return fail(failure);
    if (std::rename(temporary->c_str(), bundle.c_str()) != 0) {
        ::unlink(temporary->c_str());
        return fail(failure);
    }
    return {};
}

}

fs::path system_ca_bundle(const runtime::Environment& environment) {
    std::vector<fs::path> candidates;
    if (const auto chosen = environment.Get("SSL_CERT_FILE")) candidates.emplace_back(*chosen);
    candidates.emplace_back(X509_get_default_cert_file());
    // Debian/Arch, Arch/Alpine, Fedora/RHEL and openSUSE layouts.
    for (const char* known :
         {"/etc/ssl/certs/ca-certificates.crt", "/etc/ssl/cert.pem", "/etc/pki/tls/certs/ca-bundle.crt",
          "/etc/ssl/ca-bundle.pem"}) {
        candidates.emplace_back(known);
    }
    const auto usable = std::find_if(candidates.begin(), candidates.end(), [](const fs::path& candidate) {
        std::error_code error;
        return candidate.is_absolute() && fs::is_regular_file(candidate, error);
    });
    return usable == candidates.end() ? fs::path() : *usable;
}

Result<int> build_client_bundle(const fs::path& source, const fs::path& system, const fs::path& bundle) {
    const ErrorQueueGuard guard;
    if (same_file(bundle, source) || same_file(bundle, system)) {
        return fail("the CA bundle must be outside the copy Roblox reads");
    }
    NIGHTCAP_TRY(added, load_bundle(source, "cannot read the CA bundle at " + source.string()));
    if (added.empty()) return fail("the CA bundle at " + source.string() + " holds no PEM certificates");
    std::vector<X509Ptr> roots;
    if (!system.empty()) {
        NIGHTCAP_TRY(read, load_bundle(system, "cannot read the system CA bundle at " + system.string()));
        roots = std::move(read);
    }
    if (roots.size() + added.size() > static_cast<std::size_t>(INT_MAX)) {
        return fail("the CA bundles hold too many certificates");
    }
    std::vector<const X509*> kept;
    kept.reserve(roots.size() + added.size());
    for (const X509Ptr& root : roots) kept.push_back(root.get());
    int count = 0;
    for (const X509Ptr& entry : added) {
        const bool known =
            std::any_of(kept.begin(), kept.end(), [&](const X509* other) { return X509_cmp(other, entry.get()) == 0; });
        if (known) continue;
        kept.push_back(entry.get());
        ++count;
    }
    NIGHTCAP_TRY_VOID(save_bundle(bundle, kept, "cannot write the CA bundle for Roblox: " + bundle.string()));
    return count;
}

}
