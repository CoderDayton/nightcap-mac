// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/ca_bundle.h"

#include <gtest/gtest.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <ctime>
#include <filesystem>
#include <memory>
#include <string>

#include "../instance/fixtures.h"
#include "support/environment.h"

namespace nightcap::network {
namespace {

namespace fs = std::filesystem;
using instance::testing::mode_of;
using instance::testing::put;
using instance::testing::slurp;
using instance::testing::TempDir;
using nightcap::test_support::MapEnvironment;

template <class T, void (*Free)(T*)>
struct Freer {
    void operator()(T* p) const { Free(p); }
};
using Key = std::unique_ptr<EVP_PKEY, Freer<EVP_PKEY, EVP_PKEY_free>>;
using Certificate = std::unique_ptr<X509, Freer<X509, X509_free>>;

struct BioFreer {
    void operator()(BIO* bio) const { BIO_free(bio); }
};
using Bio = std::unique_ptr<BIO, BioFreer>;

std::string drain(BIO* bio) {
    char* data = nullptr;
    const long size = BIO_get_mem_data(bio, &data);
    return std::string(data, static_cast<std::size_t>(size));
}

// A self-signed CA in PEM, with its private key beside it.
struct Authority {
    std::string pem;
    std::string key;
};

Authority make_authority(const std::string& name) {
    char curve[] = "P-256";
    Key key(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", curve));
    Certificate certificate(X509_new());
    X509_set_version(certificate.get(), 2);
    ASN1_INTEGER_set_int64(X509_get_serialNumber(certificate.get()),
                           static_cast<std::int64_t>(std::hash<std::string>{}(name) & 0x7fffffff));
    ASN1_TIME_set(X509_getm_notBefore(certificate.get()), 1'700'000'000);
    ASN1_TIME_set(X509_getm_notAfter(certificate.get()), 1'800'000'000);
    X509_NAME* subject = X509_NAME_new();
    X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(name.c_str()), -1,
                               -1, 0);
    X509_set_subject_name(certificate.get(), subject);
    X509_set_issuer_name(certificate.get(), subject);
    X509_NAME_free(subject);
    X509_set_pubkey(certificate.get(), key.get());
    X509V3_CTX context;
    X509V3_set_ctx(&context, certificate.get(), certificate.get(), nullptr, nullptr, 0);
    X509_EXTENSION* constraints = X509V3_EXT_conf_nid(nullptr, &context, NID_basic_constraints, "critical,CA:TRUE");
    X509_add_ext(certificate.get(), constraints, -1);
    X509_EXTENSION_free(constraints);
    X509_sign(certificate.get(), key.get(), EVP_sha256());
    Bio cert_out(BIO_new(BIO_s_mem()));
    PEM_write_bio_X509(cert_out.get(), certificate.get());
    Bio key_out(BIO_new(BIO_s_mem()));
    PEM_write_bio_PrivateKey(key_out.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr);
    return {drain(cert_out.get()), drain(key_out.get())};
}

class ClientBundleTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        proxy_ = new Authority(make_authority("Proxy CA"));
        for (int i = 0; i < 3; ++i) roots_[i] = new Authority(make_authority("Root " + std::to_string(i)));
    }
    static void TearDownTestSuite() {
        delete proxy_;
        for (Authority*& root : roots_) delete std::exchange(root, nullptr);
    }

    static const Authority& proxy() { return *proxy_; }
    static const Authority& root(int index) { return *roots_[index]; }
    fs::path file(const char* name) const { return directory_.path() / name; }

    TempDir directory_;

private:
    static inline Authority* proxy_ = nullptr;
    static inline Authority* roots_[3] = {};
};

TEST_F(ClientBundleTest, AddsTheUsersCertificatesAfterTheSystemOnes) {
    put(file("system.pem"), root(0).pem + root(2).pem);
    // root(1) is new; root(2) is already a system root and is not repeated.
    put(file("mine.pem"), "# proxy CA\n" + proxy().key + proxy().pem + root(2).pem + root(1).pem);
    const fs::path bundle = directory_.path() / "out" / "cacert.pem";
    const Result<int> count = build_client_bundle(file("mine.pem"), file("system.pem"), bundle);
    ASSERT_TRUE(count) << count.error().message;
    EXPECT_EQ(*count, 2);
    EXPECT_EQ(ERR_peek_error(), 0u);
    const std::string written = slurp(bundle);
    EXPECT_EQ(written, root(0).pem + root(2).pem + proxy().pem + root(1).pem);
    EXPECT_EQ(written.find("PRIVATE KEY"), std::string::npos);
    EXPECT_EQ(mode_of(bundle), 0600u);
}

TEST_F(ClientBundleTest, WithoutASystemBundleHoldsTheUsersOnly) {
    put(file("mine.pem"), proxy().pem);
    const Result<int> count = build_client_bundle(file("mine.pem"), {}, file("cacert.pem"));
    ASSERT_TRUE(count) << count.error().message;
    EXPECT_EQ(*count, 1);
    EXPECT_EQ(slurp(file("cacert.pem")), proxy().pem);
}

TEST_F(ClientBundleTest, NeedsReadableCertificates) {
    const fs::path bundle = file("cacert.pem");
    const fs::path missing = file("missing.pem");
    put(file("system.pem"), root(0).pem);
    put(file("mine.pem"), proxy().pem);
    put(file("empty.pem"), "not a certificate\n");
    const auto error_of = [&](const fs::path& source, const fs::path& system) {
        const Result<int> result = build_client_bundle(source, system, bundle);
        return result ? std::string("unexpected success") : result.error().message;
    };
    EXPECT_EQ(error_of(missing, file("system.pem")), "cannot read the CA bundle at " + missing.string());
    EXPECT_EQ(error_of(file("empty.pem"), file("system.pem")),
              "the CA bundle at " + file("empty.pem").string() + " holds no PEM certificates");
    EXPECT_EQ(error_of(file("mine.pem"), missing), "cannot read the system CA bundle at " + missing.string());
    put(bundle, proxy().pem);
    EXPECT_EQ(error_of(bundle, file("system.pem")), "the CA bundle must be outside the copy Roblox reads");
    EXPECT_EQ(ERR_peek_error(), 0u);
}

TEST_F(ClientBundleTest, TheSystemBundleHonorsSslCertFile) {
    put(file("system.pem"), root(0).pem);
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", file("system.pem").string()}})), file("system.pem"));
    // A relative or missing choice falls through to the distro's bundle.
    const fs::path distro = system_ca_bundle(MapEnvironment());
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", "system.pem"}})), distro);
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", file("none.pem").string()}})), distro);
}

}
}
