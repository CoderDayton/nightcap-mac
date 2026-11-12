// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/fleasion.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include <cerrno>
#include <cstdint>
#include <fstream>
#include <memory>
#include <system_error>

#include "nightcap/runtime/text_file.h"

namespace nightcap::runtime {
namespace {

using Bio = std::unique_ptr<BIO, decltype(&BIO_free)>;
using Certificate = std::unique_ptr<X509, decltype(&X509_free)>;

bool ReadCertificates(const std::filesystem::path& path, std::string* contents) {
  std::error_code error;
  if (!path.is_absolute() || !std::filesystem::is_regular_file(path, error)) return false;
  const auto size = std::filesystem::file_size(path, error);
  if (error || size == 0 || size > 4 * 1024 * 1024) return false;
  std::ifstream input(path, std::ios::binary);
  contents->resize(static_cast<std::size_t>(size));
  return static_cast<bool>(input.read(contents->data(), static_cast<std::streamsize>(contents->size())));
}

}  // namespace

bool FleasionProxyReachable(int port, int timeout_ms) {
  if (port < 1 || port > 65535) return false;
  const int descriptor =
      socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  // No socket to probe with says nothing about Fleasion.
  if (descriptor < 0) return true;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bool reachable = false;
  if (connect(descriptor, reinterpret_cast<sockaddr*>(&address),
              sizeof(address)) == 0) {
    reachable = true;
  } else if (errno == EINPROGRESS) {
    pollfd wait{descriptor, POLLOUT, 0};
    int error = 0;
    socklen_t length = sizeof(error);
    int ready;
    do {
      ready = poll(&wait, 1, timeout_ms);
    } while (ready < 0 && errno == EINTR);
    reachable = ready > 0 &&
                getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
                error == 0;
  }
  close(descriptor);
  return reachable;
}

std::filesystem::path DefaultFleasionCertificate(const Environment& environment, const std::filesystem::path& home) {
  std::filesystem::path root = environment.GetOr("XDG_CONFIG_HOME", "");
  if (!root.is_absolute()) root = home / ".config";
  return root / "Fleasion/proxy_ca/ca.crt";
}

FleasionTrust PrepareFleasionTrust(const std::filesystem::path& certificate, const std::filesystem::path& base_bundle,
                                   const std::filesystem::path& bundle) {
  FleasionTrust result;
  result.certificate = certificate;
  result.base_bundle = base_bundle;
  result.bundle = bundle;
  std::error_code same_error;
  if (certificate == bundle || base_bundle == bundle || std::filesystem::equivalent(certificate, bundle, same_error) ||
      std::filesystem::equivalent(base_bundle, bundle, same_error)) {
    result.error = "Fleasion source certificates must be outside its generated bundle";
    return result;
  }
  std::string ca_pem;
  if (!ReadCertificates(certificate, &ca_pem)) {
    result.error = "cannot read Fleasion CA certificate at " + certificate.string() +
                   "; start Fleasion first or set integrations.fleasion.ca_certificate";
    return result;
  }
  Bio ca_input(BIO_new_mem_buf(ca_pem.data(), static_cast<int>(ca_pem.size())), BIO_free);
  Certificate ca(ca_input ? PEM_read_bio_X509(ca_input.get(), nullptr, nullptr, nullptr) : nullptr, X509_free);
  if (!ca || X509_check_ca(ca.get()) <= 0 || X509_cmp_current_time(X509_get0_notBefore(ca.get())) >= 0 ||
      X509_cmp_current_time(X509_get0_notAfter(ca.get())) <= 0) {
    ERR_clear_error();
    result.error = "Fleasion CA must be a currently valid PEM CA certificate";
    return result;
  }
  std::string roots;
  if (!ReadCertificates(base_bundle, &roots)) {
    result.error = "cannot read base CA bundle for Fleasion: " + base_bundle.string();
    return result;
  }
  Bio input(BIO_new_mem_buf(roots.data(), static_cast<int>(roots.size())), BIO_free);
  Bio output(BIO_new(BIO_s_mem()), BIO_free);
  if (!input || !output) {
    result.error = "cannot allocate Fleasion certificate bundle";
    return result;
  }
  for (;;) {
    Certificate root(PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr), X509_free);
    if (!root) break;
    ++result.base_certificates;
    if (X509_cmp(root.get(), ca.get()) != 0 && PEM_write_bio_X509(output.get(), root.get()) != 1) {
      result.error = "cannot encode base CA certificate";
      return result;
    }
  }
  ERR_clear_error();
  if (result.base_certificates == 0 || PEM_write_bio_X509(output.get(), ca.get()) != 1) {
    result.error = "base bundle must contain PEM certificates";
    return result;
  }
  char* bytes = nullptr;
  const long size = BIO_get_mem_data(output.get(), &bytes);
  std::error_code directory_error;
  std::filesystem::create_directories(bundle.parent_path(), directory_error);
  std::string error;
  const std::filesystem::path temporary =
      size > 0 ? WritePrivateTemporary(bundle, std::string_view(bytes, static_cast<std::size_t>(size)), &error)
               : std::filesystem::path{};
  std::error_code renamed;
  if (!temporary.empty()) std::filesystem::rename(temporary, bundle, renamed);
  if (temporary.empty() || renamed) {
    if (!temporary.empty()) std::filesystem::remove(temporary, renamed);
    result.error = "cannot write generated Fleasion CA bundle: " + bundle.string();
  }
  return result;
}

bool MergeFleasionClientSettingsOverrides(std::string_view base_json, std::string* merged_json, std::string* error) {
  nlohmann::json overrides =
      nlohmann::json::parse(base_json.empty() ? std::string_view("{}") : base_json, nullptr, false, true);
  if (overrides.is_discarded() || !overrides.is_object()) {
    *error = "client-settings overrides must be a JSON object";
    return false;
  }
  overrides.emplace("FFlagAssetProviderUseAssetDeliveryV3", "False");
  // Read cacert.pem, which holds Fleasion's CA, not the CAs built into Roblox.
  overrides.emplace("DFFlagHttpUseEmbeddedCaCerts", "False");
  *merged_json = overrides.dump();
  return true;
}

std::optional<bool> SoberInstalled(const Environment& environment, const std::filesystem::path& home,
                                   const std::filesystem::path& system_flatpak) {
  if (environment.HasNonEmpty("FLATPAK_ID")) return std::nullopt;
  for (const auto& root : {system_flatpak, home / ".local/share/flatpak"}) {
    std::error_code error;
    if (std::filesystem::is_directory(root / "app/org.vinegarhq.Sober/current/active", error)) return true;
  }
  return false;
}

}  // namespace nightcap::runtime
