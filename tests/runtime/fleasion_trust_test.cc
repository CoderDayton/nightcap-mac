// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <sys/stat.h>
#include <unistd.h>

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "nightcap/runtime/fleasion.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

// A self-signed certificate, valid from an hour ago for `days` days.
std::string MakeCertificate(const char* name, bool ca, long days = 1) {
  std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), EVP_PKEY_free);
  std::unique_ptr<X509, decltype(&X509_free)> cert(X509_new(), X509_free);
  X509_set_version(cert.get(), 2);
  ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1);
  X509_gmtime_adj(X509_getm_notBefore(cert.get()), -3600);
  X509_gmtime_adj(X509_getm_notAfter(cert.get()), days * 86400);
  std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> subject(X509_NAME_new(), X509_NAME_free);
  X509_NAME_add_entry_by_txt(subject.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(name), -1, -1, 0);
  X509_set_subject_name(cert.get(), subject.get());
  X509_set_issuer_name(cert.get(), subject.get());
  X509_set_pubkey(cert.get(), key.get());
  X509V3_CTX context;
  X509V3_set_ctx(&context, cert.get(), cert.get(), nullptr, nullptr, 0);
  X509_EXTENSION* constraints =
      X509V3_EXT_conf_nid(nullptr, &context, NID_basic_constraints, ca ? "critical,CA:TRUE" : "CA:FALSE");
  X509_add_ext(cert.get(), constraints, -1);
  X509_EXTENSION_free(constraints);
  X509_sign(cert.get(), key.get(), EVP_sha256());
  std::unique_ptr<BIO, decltype(&BIO_free)> out(BIO_new(BIO_s_mem()), BIO_free);
  PEM_write_bio_X509(out.get(), cert.get());
  char* bytes = nullptr;
  const long size = BIO_get_mem_data(out.get(), &bytes);
  return std::string(bytes, static_cast<std::size_t>(size));
}

std::string Read(const fs::path& file) {
  std::ifstream in(file);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

class FleasionTrustTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::path(::testing::TempDir()) / ("fleasion_trust_" + std::to_string(getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    ca_ = Write("ca.crt", MakeCertificate("Fleasion", true));
    roots_text_ = MakeCertificate("Root A", true) + MakeCertificate("Root B", true);
    roots_ = Write("roots.pem", roots_text_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  fs::path Write(const char* name, const std::string& text) {
    std::ofstream(dir_ / name) << text;
    return dir_ / name;
  }

  fs::path dir_, ca_, roots_;
  std::string roots_text_;
};

TEST_F(FleasionTrustTest, TheBundleHoldsTheRootsAndFleasionsCa) {
  const fs::path bundle = dir_ / "out/cacert.pem";
  const FleasionTrust trust = PrepareFleasionTrust(ca_, roots_, bundle);
  ASSERT_TRUE(trust) << trust.error;
  EXPECT_EQ(trust.base_certificates, 2);
  EXPECT_EQ(Read(bundle), roots_text_ + Read(ca_));
  struct stat info{};
  ASSERT_EQ(::stat(bundle.c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777, 0600u);
}

TEST_F(FleasionTrustTest, AnOldFleasionCaInTheRootsIsNotRepeated) {
  const fs::path roots = Write("with_ca.pem", roots_text_ + Read(ca_));
  const fs::path bundle = dir_ / "cacert.pem";
  const FleasionTrust trust = PrepareFleasionTrust(ca_, roots, bundle);
  ASSERT_TRUE(trust) << trust.error;
  EXPECT_EQ(trust.base_certificates, 3);
  EXPECT_EQ(Read(bundle), roots_text_ + Read(ca_));
}

TEST_F(FleasionTrustTest, AMissingCaSaysToStartFleasion) {
  const FleasionTrust trust = PrepareFleasionTrust(dir_ / "none.crt", roots_, dir_ / "cacert.pem");
  EXPECT_NE(trust.error.find("start Fleasion first"), std::string::npos) << trust.error;
}

TEST_F(FleasionTrustTest, ALeafCertificateIsNotACa) {
  const fs::path leaf = Write("leaf.crt", MakeCertificate("leaf", false));
  const FleasionTrust trust = PrepareFleasionTrust(leaf, roots_, dir_ / "cacert.pem");
  EXPECT_FALSE(trust);
  EXPECT_FALSE(fs::exists(dir_ / "cacert.pem"));
}

TEST_F(FleasionTrustTest, TheBundleCannotBeItsOwnSource) {
  EXPECT_FALSE(PrepareFleasionTrust(ca_, roots_, roots_));
  EXPECT_EQ(Read(roots_), roots_text_);
}

TEST(FleasionTrustPathTest, TheCaIsInFleasionsConfigFolder) {
  class Empty final : public Environment {
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
  } environment;
  EXPECT_EQ(DefaultFleasionCertificate(environment, "/home/u"), "/home/u/.config/Fleasion/proxy_ca/ca.crt");
}

std::string Merged(const std::string& base, const char* key) {
  std::string merged;
  std::string error;
  EXPECT_TRUE(MergeFleasionClientSettingsOverrides(base, &merged, &error)) << error;
  return nlohmann::json::parse(merged).value(key, std::string());
}

TEST(FleasionFlagsTest, TheClientReadsTheBundleAndTheAssetApiFleasionRewrites) {
  EXPECT_EQ(Merged("{}", "DFFlagHttpUseEmbeddedCaCerts"), "False");
  EXPECT_EQ(Merged("{}", "FFlagAssetProviderUseAssetDeliveryV3"), "False");
  EXPECT_EQ(Merged(R"({"FIntTargetRefreshRate":"144"})", "FIntTargetRefreshRate"), "144");
}

TEST(FleasionFlagsTest, AValueTheUserSetWins) {
  EXPECT_EQ(Merged(R"({"DFFlagHttpUseEmbeddedCaCerts":"True"})", "DFFlagHttpUseEmbeddedCaCerts"), "True");
}

TEST(FleasionFlagsTest, OverridesMustBeAnObject) {
  std::string merged;
  std::string error;
  EXPECT_FALSE(MergeFleasionClientSettingsOverrides("[]", &merged, &error));
  EXPECT_FALSE(error.empty());
}

}  // namespace
}  // namespace nightcap::runtime
