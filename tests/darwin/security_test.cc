// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/pkcs12.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <sys/stat.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/security.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

constexpr int kDuplicate = -25299, kNotFound = -25300, kUnimplemented = -4, kParam = -50;

// Every test sees an empty keychain in its own data directory.
class DarwinSecurity : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ =
            std::filesystem::temp_directory_path() / ("nightcap-keychain-" + std::to_string(::getpid()) + "-" +
                                                      ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::remove_all(directory_);
        std::filesystem::create_directories(directory_);
        ::setenv("XDG_DATA_HOME", directory_.c_str(), 1);
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_security());
        linker_->add_host_library(make_coretext());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "security_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("security_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
    }

    void TearDown() override {
        set_keychain_name("");
        std::filesystem::remove_all(directory_);
    }

    int add(const char* account, const char* secret, int accessible = 1) {
        return probe<int (*)(const char*, const char*, int)>(linker_, "_probe_add")(account, secret, accessible);
    }
    int read(const char* account, std::string& out, int want_data = 1) {
        char buffer[256] = {};
        const int status = probe<int (*)(const char*, char*, int, int)>(linker_, "_probe_read")(
            account, buffer, sizeof buffer, want_data);
        out = buffer;
        return status;
    }
    int remove(const char* account) { return probe<int (*)(const char*)>(linker_, "_probe_delete")(account); }
    int call(const char* name) { return probe<int (*)()>(linker_, name)(); }
    std::filesystem::path store() const { return directory_ / "nightcap" / "keychain"; }

    loader::Linker* linker_ = nullptr;
    std::filesystem::path directory_;
};

TEST_F(DarwinSecurity, AddedItemsAreReadBack) {
    EXPECT_EQ(add("token", "s3cret"), 0);
    std::string secret;
    EXPECT_EQ(read("token", secret), 0);
    EXPECT_EQ(secret, "s3cret");
}

TEST_F(DarwinSecurity, AnEmptySecretIsStoredAndReadBack) {
    EXPECT_EQ(add("empty", ""), 0);
    std::string secret = "x";
    EXPECT_EQ(read("empty", secret), 0);
    EXPECT_EQ(secret, "");
}

TEST_F(DarwinSecurity, AddingTheSameAccountAgainIsADuplicate) {
    EXPECT_EQ(add("token", "one"), 0);
    EXPECT_EQ(add("token", "two"), kDuplicate);
    std::string secret;
    EXPECT_EQ(read("token", secret), 0);
    EXPECT_EQ(secret, "one");
}

TEST_F(DarwinSecurity, ALookupWithoutReturnDataOnlyReportsPresence) {
    EXPECT_EQ(add("token", "one", 0), 0);
    std::string secret;
    EXPECT_EQ(read("token", secret, 0), 0);
    EXPECT_EQ(read("other", secret, 0), kNotFound);
}

TEST_F(DarwinSecurity, MissingItemsAreNotFound) {
    std::string secret;
    EXPECT_EQ(read("nobody", secret), kNotFound);
    EXPECT_EQ(remove("nobody"), kNotFound);
}

TEST_F(DarwinSecurity, DeletingRemovesTheItem) {
    EXPECT_EQ(add("token", "one"), 0);
    EXPECT_EQ(remove("token"), 0);
    std::string secret;
    EXPECT_EQ(read("token", secret), kNotFound);
    EXPECT_EQ(remove("token"), kNotFound);
    EXPECT_EQ(add("token", "two"), 0);
}

TEST_F(DarwinSecurity, OtherItemClassesAreRefused) { EXPECT_EQ(call("_probe_other_class"), kUnimplemented); }

TEST_F(DarwinSecurity, AQueryWithoutAnAccountIsABadParameter) { EXPECT_EQ(call("_probe_missing_account"), kParam); }

TEST_F(DarwinSecurity, ItemsAreWrittenToAPrivateFile) {
    EXPECT_EQ(add("token", "persisted"), 0);
    struct stat info{};
    ASSERT_EQ(::stat(store().c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
    std::ifstream file(store());
    std::stringstream text;
    text << file.rdbuf();
    EXPECT_NE(text.str().find("746f6b656e 706572736973746564"), std::string::npos) << text.str();
    EXPECT_FALSE(std::filesystem::exists(store().string() + ".tmp"));
}

TEST_F(DarwinSecurity, ANamedKeychainKeepsItsItemsApartFromTheDefault) {
    EXPECT_EQ(add("https://www.roblox.com/:SharedROBLOSECURITYForStudio", "player"), 0);
    set_keychain_name("studio");
    std::string secret;
    EXPECT_EQ(read("https://www.roblox.com/:SharedROBLOSECURITYForStudio", secret), kNotFound);
    EXPECT_EQ(add("token", "studio"), 0);
    EXPECT_TRUE(std::filesystem::exists(directory_ / "nightcap" / "studio" / "keychain"));
    set_keychain_name("");
    EXPECT_EQ(read("token", secret), kNotFound);
    EXPECT_EQ(read("https://www.roblox.com/:SharedROBLOSECURITYForStudio", secret), 0);
    EXPECT_EQ(secret, "player");
}

TEST_F(DarwinSecurity, AStoreFromAnEarlierRunIsReadAndUnreadableLinesAreSkipped) {
    std::filesystem::create_directories(store().parent_path());
    std::ofstream(store()) << "746f6b656e 706572736973746564 -\nnot-hex zz\n6f74686572 6162 -\n";
    std::string secret;
    EXPECT_EQ(read("token", secret), 0);
    EXPECT_EQ(secret, "persisted");
    EXPECT_EQ(read("other", secret), 0);
    EXPECT_EQ(secret, "ab");
    EXPECT_EQ(remove("token"), 0);
    EXPECT_EQ(read("token", secret), kNotFound);
    EXPECT_EQ(read("other", secret), 0);
}

TEST_F(DarwinSecurity, AFailedWriteLeavesTheTableUnchanged) {
    std::filesystem::create_directories(store().parent_path());
    std::filesystem::create_directory(store());  // a directory where the file belongs: rename fails
    EXPECT_EQ(add("token", "one"), -36);
    std::string secret;
    EXPECT_EQ(read("token", secret), kNotFound);
}

// Talks to the desktop's Secret Service and may prompt to unlock it, so it only runs on request.
TEST_F(DarwinSecurity, TheDesktopKeyringHoldsItemsWhenAskedTo) {
    if (std::getenv("NIGHTCAP_KEYRING_TEST") == nullptr)
        GTEST_SKIP() << "set NIGHTCAP_KEYRING_TEST=1 to use the desktop keyring";
    ::setenv("NIGHTCAP_KEYRING", "1", 1);
    const std::string account = "nightcap-test-" + std::to_string(::getpid());
    std::string secret;
    EXPECT_EQ(read(account.c_str(), secret), kNotFound);
    EXPECT_EQ(add(account.c_str(), "kept in the keyring"), 0);
    EXPECT_EQ(add(account.c_str(), "again"), kDuplicate);
    EXPECT_EQ(read(account.c_str(), secret), 0);
    EXPECT_EQ(secret, "kept in the keyring");
    EXPECT_FALSE(std::filesystem::exists(store())) << "nothing is written to the private file";
    EXPECT_EQ(remove(account.c_str()), 0);
    EXPECT_EQ(remove(account.c_str()), kNotFound);
    EXPECT_EQ(add(account.c_str(), ""), 0);
    EXPECT_EQ(read(account.c_str(), secret), 0);
    EXPECT_EQ(secret, "");
    EXPECT_EQ(remove(account.c_str()), 0);
    ::unsetenv("NIGHTCAP_KEYRING");
}

TEST_F(DarwinSecurity, CoreTextTypeIdsAreDistinct) { EXPECT_EQ(call("_probe_coretext_ids"), 1); }

// A self-signed localhost identity as PKCS12, protected by passphrase.
std::vector<unsigned char> make_pkcs12(const char* passphrase, const char* san = "DNS:localhost") {
    EVP_PKEY* key = EVP_EC_gen("P-256");
    X509* cert = X509_new();
    X509_set_version(cert, X509_VERSION_3);
    ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
    X509_gmtime_adj(X509_getm_notBefore(cert), -60);
    X509_gmtime_adj(X509_getm_notAfter(cert), 3600);
    X509_NAME* name = X509_NAME_new();
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("localhost"), -1, -1,
                               0);
    X509_set_subject_name(cert, name);
    X509_set_issuer_name(cert, name);
    X509_NAME_free(name);
    X509_set_pubkey(cert, key);
    X509_EXTENSION* alt = X509V3_EXT_conf_nid(nullptr, nullptr, NID_subject_alt_name, san);
    X509_add_ext(cert, alt, -1);
    X509_EXTENSION_free(alt);
    X509_sign(cert, key, EVP_sha256());
    PKCS12* p12 = PKCS12_create(passphrase, "test", key, cert, nullptr, 0, 0, 0, 0, 0);
    std::vector<unsigned char> der(static_cast<std::size_t>(i2d_PKCS12(p12, nullptr)));
    unsigned char* out = der.data();
    i2d_PKCS12(p12, &out);
    PKCS12_free(p12);
    X509_free(cert);
    EVP_PKEY_free(key);
    return der;
}

struct TlsReport {
    int step;
    int status;
    int anchored;
    int unanchored;
    long peer_chain;
    char alpn[16];
    char echoed[8];
    int restored;
};

constexpr int kTrustUnspecified = 4, kTrustRecoverable = 5, kRequirementFailed = -67050, kAuthFailed = -25293;

TEST_F(DarwinSecurity, RandomBytesComeFromTheDefaultGeneratorOnly) { EXPECT_EQ(call("_probe_random"), 1); }

TEST_F(DarwinSecurity, TheSandboxRequirementFailsSoQtSeesNoSandbox) {
    int plain = -1;
    EXPECT_EQ(probe<int (*)(int*)>(linker_, "_probe_sandbox_check")(&plain), kRequirementFailed);
    EXPECT_EQ(plain, 0);
}

TEST_F(DarwinSecurity, Pkcs12ImportChecksThePassphrase) {
    const std::vector<unsigned char> blob = make_pkcs12("pw");
    const auto import = probe<int (*)(const unsigned char*, long, const char*, long*)>(linker_, "_probe_pkcs12");
    long chain = 0;
    EXPECT_EQ(import(blob.data(), static_cast<long>(blob.size()), "pw", &chain), 0);
    EXPECT_EQ(chain, 1);
    EXPECT_EQ(import(blob.data(), static_cast<long>(blob.size()), "wrong", &chain), kAuthFailed);
}

TEST_F(DarwinSecurity, ASecureTransportClientAndServerHandshakeAndExchangeData) {
    const std::vector<unsigned char> blob = make_pkcs12("pw");
    TlsReport report{};
    probe<void (*)(const unsigned char*, long, TlsReport*)>(linker_, "_probe_tls")(
        blob.data(), static_cast<long>(blob.size()), &report);
    ASSERT_EQ(report.step, 0) << "status " << report.status;
    EXPECT_EQ(report.peer_chain, 1);
    EXPECT_EQ(report.anchored, kTrustUnspecified);
    EXPECT_EQ(report.unanchored, kTrustRecoverable);
    EXPECT_STREQ(report.alpn, "http/1.1");
    EXPECT_STREQ(report.echoed, "pong");
}

TEST_F(DarwinSecurity, PeerTrustRejectsACertificateForAnotherHost) {
    const std::vector<unsigned char> blob = make_pkcs12("pw", "DNS:example.com");
    TlsReport report{};
    probe<void (*)(const unsigned char*, long, TlsReport*)>(linker_, "_probe_tls")(
        blob.data(), static_cast<long>(blob.size()), &report);
    ASSERT_EQ(report.step, 0) << "status " << report.status;
    EXPECT_EQ(report.anchored, kTrustRecoverable);
}

TEST_F(DarwinSecurity, TheBuiltInCheckAcceptsOnlyTheNameOrAddressAskedFor) {
    const std::vector<unsigned char> blob = make_pkcs12("pw", "DNS:localhost,IP:127.0.0.1");
    const unsigned char* cursor = blob.data();
    PKCS12* p12 = d2i_PKCS12(nullptr, &cursor, static_cast<long>(blob.size()));
    EVP_PKEY* key = nullptr;
    X509* cert = nullptr;
    ASSERT_EQ(PKCS12_parse(p12, "pw", &key, &cert, nullptr), 1);
    // The system's certificates are read once per process, so this stands in for them.
    const std::string anchors = directory_ / "anchors.pem";
    BIO* file = BIO_new_file(anchors.c_str(), "w");
    ASSERT_EQ(PEM_write_bio_X509(file, cert), 1);
    BIO_free(file);
    X509_free(cert);
    EVP_PKEY_free(key);
    PKCS12_free(p12);
    ::setenv("SSL_CERT_FILE", anchors.c_str(), 1);

    const auto handshake = probe<int (*)(const unsigned char*, long, const char*)>(linker_, "_probe_tls_builtin");
    const auto with = [&](const char* peer) { return handshake(blob.data(), static_cast<long>(blob.size()), peer); };
    constexpr int kWouldBlock = -9803;
    EXPECT_EQ(with("localhost"), 0);
    EXPECT_EQ(with("127.0.0.1"), 0);
    for (const char* other : {"example.com", "127.0.0.2"}) {
        const int status = with(other);
        EXPECT_NE(status, 0) << other;
        EXPECT_NE(status, kWouldBlock) << other;
    }

    TlsReport report{};
    report.restored = -1;
    probe<void (*)(const unsigned char*, long, TlsReport*)>(linker_, "_probe_tls")(
        blob.data(), static_cast<long>(blob.size()), &report);
    ASSERT_EQ(report.step, 0) << "status " << report.status;
    EXPECT_EQ(report.unanchored, kTrustRecoverable);
    EXPECT_EQ(report.restored, kTrustUnspecified);
    ::unsetenv("SSL_CERT_FILE");
}

}  // namespace
}  // namespace nightcap::darwin
