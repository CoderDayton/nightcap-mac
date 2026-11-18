// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "nightcap/network/fleasion.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <memory>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>
#include <vector>

#include "nightcap/base/scoped_file_descriptor.h"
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

std::optional<std::string> read_source(const fs::path& path) {
  if (!path.is_absolute()) return std::nullopt;
  ScopedFileDescriptor file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK));
  if (file.get() < 0) return std::nullopt;
  struct stat info {};
  if (::fstat(file.get(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 1 ||
      static_cast<std::size_t>(info.st_size) > kMaximumSourceBytes) {
    return std::nullopt;
  }
  std::string contents(static_cast<std::size_t>(info.st_size) + 1, '\0');
  std::size_t total = 0;
  while (total < contents.size()) {
    const ssize_t got = ::read(file.get(), contents.data() + total, contents.size() - total);
    if (got < 0 && errno == EINTR) continue;
    if (got < 0) return std::nullopt;
    if (got == 0) break;
    total += static_cast<std::size_t>(got);
  }
  if (total < 1 || total > kMaximumSourceBytes) return std::nullopt;
  contents.resize(total);
  return contents;
}

BioPtr memory_reader(const std::string& contents) {
  return BioPtr(BIO_new_mem_buf(contents.data(), static_cast<int>(contents.size())));
}

X509Ptr read_one_certificate(const std::string& contents) {
  BioPtr bio = memory_reader(contents);
  if (!bio) return nullptr;
  return X509Ptr(PEM_read_bio_X509(bio.get(), nullptr, no_passphrase, nullptr));
}

std::optional<std::vector<X509Ptr>> read_all_certificates(const std::string& contents) {
  BioPtr bio = memory_reader(contents);
  if (!bio) return std::nullopt;
  std::vector<X509Ptr> certificates;
  ERR_clear_error();
  for (;;) {
    X509* certificate = PEM_read_bio_X509(bio.get(), nullptr, no_passphrase, nullptr);
    if (certificate == nullptr) break;
    certificates.emplace_back(certificate);
  }
  const unsigned long error = ERR_peek_last_error();
  ERR_clear_error();
  if (error != 0 && !(ERR_GET_LIB(error) == ERR_LIB_PEM && ERR_GET_REASON(error) == PEM_R_NO_START_LINE)) {
    return std::nullopt;
  }
  return certificates;
}

bool currently_valid_ca(const X509* certificate, std::time_t now) {
  if (X509_check_ca(certificate) <= 0) return false;
  const ASN1_TIME* not_before = X509_get0_notBefore(certificate);
  const ASN1_TIME* not_after = X509_get0_notAfter(certificate);
  if (not_before == nullptr || not_after == nullptr) return false;
  return ASN1_TIME_cmp_time_t(not_before, now) == -1 && ASN1_TIME_cmp_time_t(not_after, now) == 1;
}

std::optional<std::string> encode(const std::vector<const X509*>& certificates) {
  BioPtr bio(BIO_new(BIO_s_mem()));
  if (!bio) return std::nullopt;
  for (const X509* certificate : certificates) {
    if (PEM_write_bio_X509(bio.get(), certificate) != 1) return std::nullopt;
  }
  char* data = nullptr;
  const long size = BIO_get_mem_data(bio.get(), &data);
  if (size < 0 || (size > 0 && data == nullptr)) return std::nullopt;
  return std::string(data, static_cast<std::size_t>(size));
}

Result<void> install(const fs::path& bundle, const std::string& contents) {
  const std::string failure = "cannot write generated Fleasion CA bundle: " + bundle.string();
  std::error_code error;
  if (bundle.has_parent_path()) fs::create_directories(bundle.parent_path(), error);
  if (error) return fail(failure);
  std::string why;
  const fs::path temporary = runtime::WritePrivateTemporary(bundle, contents, &why);
  if (temporary.empty()) return fail(failure);
  if (::rename(temporary.c_str(), bundle.c_str()) != 0) {
    ::unlink(temporary.c_str());
    return fail(failure);
  }
  return {};
}

bool directory_exists(const fs::path& path) {
  std::error_code error;
  return fs::is_directory(path, error);
}

}

fs::path fleasion_certificate_path(const runtime::Environment& environment, const fs::path& home) {
  const auto configured = environment.Get("XDG_CONFIG_HOME");
  const fs::path root =
      configured && fs::path(*configured).is_absolute() ? fs::path(*configured) : home / ".config";
  return root / "Fleasion" / "proxy_ca" / "ca.crt";
}

Result<int> build_fleasion_bundle(const fs::path& certificate, const fs::path& base_bundle, const fs::path& bundle,
                                  std::time_t now) {
  const ErrorQueueGuard guard;
  if (same_file(bundle, certificate) || same_file(bundle, base_bundle)) {
    return fail("Fleasion source certificates must be outside its generated bundle");
  }
  const std::string unreadable_ca = "cannot read Fleasion CA certificate at " + certificate.string() +
                                    "; start Fleasion first or set integrations.fleasion.ca_certificate";
  const auto ca_text = read_source(certificate);
  if (!ca_text) return fail(unreadable_ca);
  const X509Ptr ca = read_one_certificate(*ca_text);
  if (!ca) return fail(unreadable_ca);
  if (!currently_valid_ca(ca.get(), now)) return fail("Fleasion CA must be a currently valid PEM CA certificate");
  const std::string unreadable_base = "cannot read base CA bundle for Fleasion: " + base_bundle.string();
  const auto base_text = read_source(base_bundle);
  if (!base_text) return fail(unreadable_base);
  auto base = read_all_certificates(*base_text);
  if (!base) return fail(unreadable_base);
  if (base->empty()) return fail("base bundle must contain PEM certificates");
  if (base->size() > static_cast<std::size_t>(INT_MAX)) return fail(unreadable_base);
  std::vector<const X509*> kept;
  kept.reserve(base->size() + 1);
  for (const X509Ptr& entry : *base) {
    if (X509_cmp(entry.get(), ca.get()) != 0) kept.push_back(entry.get());
  }
  kept.push_back(ca.get());
  const auto contents = encode(kept);
  if (!contents) return fail("cannot write generated Fleasion CA bundle: " + bundle.string());
  NIGHTCAP_TRY_VOID(install(bundle, *contents));
  return static_cast<int>(base->size());
}

Result<std::string> merge_fleasion_flags(std::string_view base_json) {
  nlohmann::json flags =
      nlohmann::json::parse(base_json.empty() ? std::string_view("{}") : base_json, nullptr, false, true);
  if (flags.is_discarded() || !flags.is_object()) return fail("client-settings overrides must be a JSON object");
  for (const char* key : {"FFlagAssetProviderUseAssetDeliveryV3", "DFFlagHttpUseEmbeddedCaCerts"}) {
    if (!flags.contains(key)) flags[key] = "False";
  }
  return flags.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

bool accepts_connections(int port, std::chrono::milliseconds timeout) {
  if (port < 1 || port > 65535) return false;
  ScopedFileDescriptor socket(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
  if (socket.get() < 0) return true;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::connect(socket.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) return true;
  if (errno != EINPROGRESS && errno != EINTR) return false;
  const auto deadline = std::chrono::steady_clock::now() + std::max(timeout, std::chrono::milliseconds(0));
  for (;;) {
    const auto remaining =
        std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    pollfd entry{socket.get(), POLLOUT, 0};
    const int ready = ::poll(&entry, 1, static_cast<int>(std::clamp<long long>(remaining, 0, INT_MAX)));
    if (ready < 0 && errno == EINTR) continue;
    if (ready <= 0) return false;
    break;
  }
  int error = 0;
  socklen_t length = sizeof(error);
  if (::getsockopt(socket.get(), SOL_SOCKET, SO_ERROR, &error, &length) != 0) return false;
  return error == 0;
}

std::optional<bool> sober_installed(const runtime::Environment& environment, const fs::path& home,
                                    const fs::path& system_flatpak) {
  if (environment.HasNonEmpty("FLATPAK_ID")) return std::nullopt;
  const fs::path active = fs::path("app") / "org.vinegarhq.Sober" / "current" / "active";
  return directory_exists(system_flatpak / active) ||
         directory_exists(home / ".local" / "share" / "flatpak" / active);
}

}
