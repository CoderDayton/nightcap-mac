// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/fleasion.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../instance/fixtures.h"
#include "support/environment.h"

namespace nightcap::network {
namespace {

namespace fs = std::filesystem;
using instance::testing::mode_of;
using instance::testing::put;
using instance::testing::slurp;
using instance::testing::TempDir;

constexpr std::time_t kNotBefore = 1'700'000'000;
constexpr std::time_t kNotAfter = 1'800'000'000;
constexpr std::time_t kNow = 1'750'000'000;

using nightcap::test_support::MapEnvironment;

struct KeyDeleter {
    void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
};
struct CertificateDeleter {
    void operator()(X509* certificate) const { X509_free(certificate); }
};
struct BioDeleter {
    void operator()(BIO* bio) const { BIO_free(bio); }
};
using Key = std::unique_ptr<EVP_PKEY, KeyDeleter>;
using Certificate = std::unique_ptr<X509, CertificateDeleter>;
using Bio = std::unique_ptr<BIO, BioDeleter>;

Key make_key() {
    char curve[] = "P-256";
    return Key(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", curve));
}

std::string bio_text(BIO* bio) {
    char* data = nullptr;
    const long size = BIO_get_mem_data(bio, &data);
    return std::string(data, static_cast<std::size_t>(size));
}

std::string key_pem(EVP_PKEY* key) {
    Bio bio(BIO_new(BIO_s_mem()));
    PEM_write_bio_PrivateKey(bio.get(), key, nullptr, nullptr, 0, nullptr, nullptr);
    return bio_text(bio.get());
}

struct Made {
    std::string pem;
    std::string key;
};

Made make_certificate(const std::string& name, bool ca, std::time_t not_before = kNotBefore,
                      std::time_t not_after = kNotAfter) {
    Key key = make_key();
    Certificate certificate(X509_new());
    X509_set_version(certificate.get(), 2);
    ASN1_INTEGER_set_int64(X509_get_serialNumber(certificate.get()),
                           static_cast<std::int64_t>(std::hash<std::string>{}(name) & 0x7fffffff));
    ASN1_TIME_set(X509_getm_notBefore(certificate.get()), not_before);
    ASN1_TIME_set(X509_getm_notAfter(certificate.get()), not_after);
    X509_NAME* subject = X509_NAME_new();
    X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(name.c_str()), -1,
                               -1, 0);
    X509_set_subject_name(certificate.get(), subject);
    X509_set_issuer_name(certificate.get(), subject);
    X509_NAME_free(subject);
    X509_set_pubkey(certificate.get(), key.get());
    X509V3_CTX context;
    X509V3_set_ctx(&context, certificate.get(), certificate.get(), nullptr, nullptr, 0);
    X509_EXTENSION* constraints =
        X509V3_EXT_conf_nid(nullptr, &context, NID_basic_constraints, ca ? "critical,CA:TRUE" : "critical,CA:FALSE");
    X509_add_ext(certificate.get(), constraints, -1);
    X509_EXTENSION_free(constraints);
    X509_sign(certificate.get(), key.get(), EVP_sha256());
    Bio bio(BIO_new(BIO_s_mem()));
    PEM_write_bio_X509(bio.get(), certificate.get());
    return Made{bio_text(bio.get()), key_pem(key.get())};
}

std::vector<std::string> certificates_in(const std::string& text) {
    Bio bio(BIO_new_mem_buf(text.data(), static_cast<int>(text.size())));
    std::vector<std::string> result;
    for (;;) {
        Certificate certificate(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
        if (!certificate) break;
        Bio out(BIO_new(BIO_s_mem()));
        PEM_write_bio_X509(out.get(), certificate.get());
        result.push_back(bio_text(out.get()));
    }
    ERR_clear_error();
    return result;
}

std::set<std::string> names_in(const fs::path& directory) {
    std::set<std::string> names;
    for (const auto& entry : fs::directory_iterator(directory)) names.insert(entry.path().filename().string());
    return names;
}

class FleasionBundleTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ca_ = new Made(make_certificate("Fleasion CA", true));
        roots_ = new std::vector<Made>{
            make_certificate("Root A", true), make_certificate("Root B", true), make_certificate("Root C", true)};
    }
    static void TearDownTestSuite() {
        delete ca_;
        delete roots_;
        ca_ = nullptr;
        roots_ = nullptr;
    }

    void SetUp() override {
        ASSERT_FALSE(directory_.path().empty());
        ca_file_ = directory_.path() / "ca.crt";
        base_file_ = directory_.path() / "base.pem";
        put(ca_file_, ca().pem);
        put(base_file_, root(0).pem + root(1).pem + ca().pem + root(2).pem);
    }

    static const Made& ca() { return *ca_; }
    static const Made& root(std::size_t index) { return (*roots_)[index]; }

    std::string error_of(const fs::path& certificate, const fs::path& base, const fs::path& bundle,
                         std::time_t now = kNow) {
        const auto result = build_fleasion_bundle(certificate, base, bundle, now);
        EXPECT_EQ(ERR_peek_error(), 0u);
        if (result) return "unexpected success";
        return result.error().message;
    }

    std::string ca_error(const fs::path& path) {
        return "cannot read Fleasion CA certificate at " + path.string() +
               "; start Fleasion first or set integrations.fleasion.ca_certificate";
    }

    TempDir directory_;
    fs::path ca_file_;
    fs::path base_file_;

private:
    static Made* ca_;
    static std::vector<Made>* roots_;
};

Made* FleasionBundleTest::ca_ = nullptr;
std::vector<Made>* FleasionBundleTest::roots_ = nullptr;

TEST_F(FleasionBundleTest, KeepsTheBaseOrderDropsTheCaAndAppendsItLast) {
    const fs::path bundle = directory_.path() / "out" / "nested" / "bundle.pem";
    const auto count = build_fleasion_bundle(ca_file_, base_file_, bundle, kNow);
    ASSERT_TRUE(count) << count.error().message;
    EXPECT_EQ(*count, 4);
    EXPECT_EQ(ERR_peek_error(), 0u);
    EXPECT_EQ(certificates_in(slurp(bundle)),
              (std::vector<std::string>{root(0).pem, root(1).pem, root(2).pem, ca().pem}));
    EXPECT_EQ(slurp(bundle), root(0).pem + root(1).pem + root(2).pem + ca().pem);
    EXPECT_EQ(mode_of(bundle), 0600u);
    EXPECT_EQ(names_in(bundle.parent_path()), (std::set<std::string>{"bundle.pem"}));
}

TEST_F(FleasionBundleTest, ABaseWithoutTheCaCountsOnlyItsOwnCertificates) {
    put(base_file_, root(2).pem + root(0).pem);
    const fs::path bundle = directory_.path() / "bundle.pem";
    const auto count = build_fleasion_bundle(ca_file_, base_file_, bundle, kNow);
    ASSERT_TRUE(count);
    EXPECT_EQ(*count, 2);
    EXPECT_EQ(slurp(bundle), root(2).pem + root(0).pem + ca().pem);
}

TEST_F(FleasionBundleTest, TheCaAppearsExactlyOnceAndLast) {
    put(base_file_, ca().pem + root(0).pem + ca().pem + ca().pem + root(1).pem);
    const fs::path bundle = directory_.path() / "bundle.pem";
    const auto count = build_fleasion_bundle(ca_file_, base_file_, bundle, kNow);
    ASSERT_TRUE(count);
    EXPECT_EQ(*count, 5);
    const auto certificates = certificates_in(slurp(bundle));
    ASSERT_FALSE(certificates.empty());
    EXPECT_EQ(std::count(certificates.begin(), certificates.end(), ca().pem), 1);
    EXPECT_EQ(certificates.back(), ca().pem);
}

TEST_F(FleasionBundleTest, IsDeterministic) {
    const fs::path first = directory_.path() / "first.pem";
    const fs::path second = directory_.path() / "second.pem";
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, first, kNow));
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, second, kNow));
    EXPECT_EQ(slurp(first), slurp(second));
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, first, kNow + 12345));
    EXPECT_EQ(slurp(first), slurp(second));
}

TEST_F(FleasionBundleTest, IsIdempotent) {
    const fs::path first = directory_.path() / "first.pem";
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, first, kNow));
    const fs::path second = directory_.path() / "second.pem";
    const auto count = build_fleasion_bundle(ca_file_, first, second, kNow);
    ASSERT_TRUE(count);
    EXPECT_EQ(*count, 4);
    EXPECT_EQ(slurp(first), slurp(second));
    const auto before = certificates_in(slurp(first));
    const auto after = certificates_in(slurp(second));
    EXPECT_EQ(std::set<std::string>(before.begin(), before.end()), std::set<std::string>(after.begin(), after.end()));
    const fs::path third = directory_.path() / "third.pem";
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, second, third, kNow));
    EXPECT_EQ(slurp(third), slurp(first));
}

TEST_F(FleasionBundleTest, ReplacesAnExistingBundle) {
    const fs::path bundle = directory_.path() / "bundle.pem";
    put(bundle, "stale");
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, bundle, kNow));
    EXPECT_EQ(slurp(bundle), root(0).pem + root(1).pem + root(2).pem + ca().pem);
    EXPECT_EQ(mode_of(bundle), 0600u);
}

TEST_F(FleasionBundleTest, ValidityBoundsAreStrict) {
    const fs::path bundle = directory_.path() / "bundle.pem";
    const std::string invalid = "Fleasion CA must be a currently valid PEM CA certificate";
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle, kNotBefore), invalid);
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle, kNotAfter), invalid);
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle, kNotBefore - 1), invalid);
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle, kNotAfter + 1), invalid);
    EXPECT_FALSE(fs::exists(bundle));
    EXPECT_TRUE(build_fleasion_bundle(ca_file_, base_file_, bundle, kNotBefore + 1));
    EXPECT_TRUE(build_fleasion_bundle(ca_file_, base_file_, bundle, kNotAfter - 1));
}

TEST_F(FleasionBundleTest, ALeafCertificateIsNotACa) {
    put(ca_file_, make_certificate("Leaf", false).pem);
    EXPECT_EQ(error_of(ca_file_, base_file_, directory_.path() / "bundle.pem"),
              "Fleasion CA must be a currently valid PEM CA certificate");
}

TEST_F(FleasionBundleTest, APrivateKeyBesideTheCertificateIsSkipped) {
    put(ca_file_, ca().key + ca().pem);
    const fs::path bundle = directory_.path() / "bundle.pem";
    ASSERT_TRUE(build_fleasion_bundle(ca_file_, base_file_, bundle, kNow));
    const std::string written = slurp(bundle);
    EXPECT_EQ(written.find("PRIVATE KEY"), std::string::npos);
    EXPECT_EQ(certificates_in(written).back(), ca().pem);
}

TEST_F(FleasionBundleTest, TheBundleMustNotBeASource) {
    const std::string overlap = "Fleasion source certificates must be outside its generated bundle";
    EXPECT_EQ(error_of(ca_file_, base_file_, ca_file_), overlap);
    EXPECT_EQ(error_of(ca_file_, base_file_, base_file_), overlap);
    EXPECT_EQ(error_of(ca_file_, base_file_, directory_.path() / "." / "base.pem"), overlap);
    const fs::path alias = directory_.path() / "alias.pem";
    fs::create_symlink(base_file_, alias);
    EXPECT_EQ(error_of(ca_file_, base_file_, alias), overlap);
    const fs::path hard = directory_.path() / "hard.pem";
    fs::create_hard_link(ca_file_, hard);
    EXPECT_EQ(error_of(ca_file_, base_file_, hard), overlap);
    const fs::path missing = directory_.path() / "missing.pem";
    EXPECT_EQ(error_of(missing, base_file_, missing), overlap);
    EXPECT_EQ(slurp(base_file_), root(0).pem + root(1).pem + ca().pem + root(2).pem);
}

TEST_F(FleasionBundleTest, UnreadableCaCertificates) {
    const fs::path bundle = directory_.path() / "bundle.pem";
    EXPECT_EQ(error_of("ca.crt", base_file_, bundle), ca_error("ca.crt"));
    const fs::path missing = directory_.path() / "missing.crt";
    EXPECT_EQ(error_of(missing, base_file_, bundle), ca_error(missing));
    EXPECT_EQ(error_of(directory_.path(), base_file_, bundle), ca_error(directory_.path()));
    const fs::path empty = directory_.path() / "empty.crt";
    put(empty, "");
    EXPECT_EQ(error_of(empty, base_file_, bundle), ca_error(empty));
    const fs::path garbage = directory_.path() / "garbage.crt";
    put(garbage, "not a certificate\n");
    EXPECT_EQ(error_of(garbage, base_file_, bundle), ca_error(garbage));
    const fs::path key_only = directory_.path() / "key.pem";
    put(key_only, ca().key);
    EXPECT_EQ(error_of(key_only, base_file_, bundle), ca_error(key_only));
    const fs::path fifo = directory_.path() / "fifo.crt";
    ASSERT_EQ(::mkfifo(fifo.c_str(), 0600), 0);
    EXPECT_EQ(error_of(fifo, base_file_, bundle), ca_error(fifo));
    EXPECT_FALSE(fs::exists(bundle));
}

TEST_F(FleasionBundleTest, SourcesAreLimitedTo4MiB) {
    const std::size_t limit = 4u << 20;
    const fs::path bundle = directory_.path() / "bundle.pem";
    std::string at_limit = ca().pem;
    at_limit.resize(limit, '\n');
    put(ca_file_, at_limit);
    EXPECT_TRUE(build_fleasion_bundle(ca_file_, base_file_, bundle, kNow));
    put(ca_file_, at_limit + "\n");
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle), ca_error(ca_file_));
    put(ca_file_, ca().pem);
    std::string base = root(0).pem;
    base.resize(limit, '\n');
    put(base_file_, base);
    const auto count = build_fleasion_bundle(ca_file_, base_file_, bundle, kNow);
    ASSERT_TRUE(count);
    EXPECT_EQ(*count, 1);
    put(base_file_, base + "\n");
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle),
              "cannot read base CA bundle for Fleasion: " + base_file_.string());
}

TEST_F(FleasionBundleTest, UnreadableBaseBundles) {
    const fs::path bundle = directory_.path() / "bundle.pem";
    const auto base_error = [](const fs::path& path) {
        return "cannot read base CA bundle for Fleasion: " + path.string();
    };
    EXPECT_EQ(error_of(ca_file_, "base.pem", bundle), base_error("base.pem"));
    const fs::path missing = directory_.path() / "missing.pem";
    EXPECT_EQ(error_of(ca_file_, missing, bundle), base_error(missing));
    put(base_file_, "");
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle), base_error(base_file_));
    put(base_file_, "no certificates here\n");
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle), "base bundle must contain PEM certificates");
    put(base_file_, ca().key);
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle), "base bundle must contain PEM certificates");
    std::string broken = root(1).pem;
    broken.replace(broken.find('\n') + 5, 8, "!!!!!!!!");
    put(base_file_, root(0).pem + broken);
    EXPECT_EQ(error_of(ca_file_, base_file_, bundle), base_error(base_file_));
    EXPECT_FALSE(fs::exists(bundle));
}

TEST_F(FleasionBundleTest, RulesAreCheckedInOrder) {
    const fs::path bundle = directory_.path() / "bundle.pem";
    const fs::path missing = directory_.path() / "missing.pem";
    EXPECT_EQ(error_of(missing, missing, bundle), ca_error(missing));
    put(ca_file_, make_certificate("Leaf", false).pem);
    EXPECT_EQ(error_of(ca_file_, missing, bundle), "Fleasion CA must be a currently valid PEM CA certificate");
}

TEST_F(FleasionBundleTest, AnUnwritableBundleLeavesNothingBehind) {
    const fs::path blocker = directory_.path() / "blocker";
    put(blocker, "file");
    const fs::path inside = blocker / "bundle.pem";
    EXPECT_EQ(error_of(ca_file_, base_file_, inside), "cannot write generated Fleasion CA bundle: " + inside.string());
    const fs::path occupied = directory_.path() / "occupied";
    fs::create_directories(occupied / "child");
    EXPECT_EQ(error_of(ca_file_, base_file_, occupied),
              "cannot write generated Fleasion CA bundle: " + occupied.string());
    EXPECT_EQ(names_in(directory_.path()), (std::set<std::string>{"base.pem", "blocker", "ca.crt", "occupied"}));
    EXPECT_EQ(names_in(occupied), (std::set<std::string>{"child"}));
}

TEST_F(FleasionBundleTest, AClientBundleAddsTheUsersCertificatesToTheSystemOnes) {
    const fs::path system = directory_.path() / "system.pem";
    put(system, root(0).pem + root(2).pem);
    const fs::path source = directory_.path() / "mitm.pem";
    // root(1) is new; root(2) is already a system root and is not repeated.
    put(source, "# proxy CA\n" + ca().key + ca().pem + root(2).pem + root(1).pem);
    const fs::path bundle = directory_.path() / "out" / "cacert.pem";
    const auto count = build_client_bundle(source, system, bundle);
    ASSERT_TRUE(count) << count.error().message;
    EXPECT_EQ(*count, 2);
    EXPECT_EQ(ERR_peek_error(), 0u);
    const std::string written = slurp(bundle);
    EXPECT_EQ(written, root(0).pem + root(2).pem + ca().pem + root(1).pem);
    EXPECT_EQ(written.find("PRIVATE KEY"), std::string::npos);
    EXPECT_EQ(mode_of(bundle), 0600u);
}

TEST_F(FleasionBundleTest, AClientBundleWithoutASystemBundleHoldsTheUsersOnly) {
    const fs::path source = directory_.path() / "mitm.pem";
    put(source, ca().pem);
    const fs::path bundle = directory_.path() / "cacert.pem";
    const auto count = build_client_bundle(source, {}, bundle);
    ASSERT_TRUE(count) << count.error().message;
    EXPECT_EQ(*count, 1);
    EXPECT_EQ(slurp(bundle), ca().pem);
}

TEST_F(FleasionBundleTest, AClientBundleNeedsReadableCertificates) {
    const fs::path bundle = directory_.path() / "cacert.pem";
    const fs::path missing = directory_.path() / "missing.pem";
    auto result = build_client_bundle(missing, base_file_, bundle);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message, "cannot read the CA bundle at " + missing.string());
    const fs::path empty = directory_.path() / "empty.pem";
    put(empty, "not a certificate\n");
    result = build_client_bundle(empty, base_file_, bundle);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message, "the CA bundle at " + empty.string() + " holds no PEM certificates");
    result = build_client_bundle(ca_file_, missing, bundle);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message, "cannot read the system CA bundle at " + missing.string());
    put(bundle, ca().pem);
    result = build_client_bundle(bundle, base_file_, bundle);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message, "the CA bundle must be outside the copy Roblox reads");
    EXPECT_EQ(ERR_peek_error(), 0u);
}

TEST_F(FleasionBundleTest, TheSystemBundleHonorsSslCertFile) {
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", base_file_.string()}})), base_file_);
    // A relative or missing choice falls through to the distro's bundle.
    const fs::path distro = system_ca_bundle(MapEnvironment());
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", "base.pem"}})), distro);
    EXPECT_EQ(system_ca_bundle(MapEnvironment({{"SSL_CERT_FILE", (directory_.path() / "none.pem").string()}})), distro);
}

TEST(FleasionCertificatePathTest, UsesAnAbsoluteXdgConfigHomeOrTheHomeConfig) {
    EXPECT_EQ(fleasion_certificate_path(MapEnvironment({{"XDG_CONFIG_HOME", "/xdg"}}), "/home/u"),
              fs::path("/xdg/Fleasion/proxy_ca/ca.crt"));
    EXPECT_EQ(fleasion_certificate_path(MapEnvironment({{"XDG_CONFIG_HOME", "relative"}}), "/home/u"),
              fs::path("/home/u/.config/Fleasion/proxy_ca/ca.crt"));
    EXPECT_EQ(fleasion_certificate_path(MapEnvironment({{"XDG_CONFIG_HOME", ""}}), "/home/u"),
              fs::path("/home/u/.config/Fleasion/proxy_ca/ca.crt"));
    EXPECT_EQ(fleasion_certificate_path(MapEnvironment(), "/home/u"),
              fs::path("/home/u/.config/Fleasion/proxy_ca/ca.crt"));
}

int listening_socket(int& port) {
    const int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener < 0 || ::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) return -1;
    socklen_t length = sizeof(address);
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    port = ntohs(address.sin_port);
    return listener;
}

TEST(AcceptsConnectionsTest, AListeningPortAccepts) {
    int port = 0;
    const int listener = listening_socket(port);
    ASSERT_GE(listener, 0);
    ASSERT_EQ(::listen(listener, 4), 0);
    EXPECT_TRUE(accepts_connections(port, std::chrono::seconds(5)));
    ::close(listener);
}

TEST(AcceptsConnectionsTest, AClosedPortRefuses) {
    int port = 0;
    const int listener = listening_socket(port);
    ASSERT_GE(listener, 0);
    ::close(listener);
    EXPECT_FALSE(accepts_connections(port, std::chrono::seconds(5)));
}

TEST(AcceptsConnectionsTest, PortsOutsideTheRangeAreRejected) {
    for (const int port : {0, -1, 65536, 1 << 20}) {
        EXPECT_FALSE(accepts_connections(port, std::chrono::seconds(1))) << port;
    }
}

TEST(SoberInstalledTest, AFlatpakSandboxCannotTell) {
    TempDir directory;
    fs::create_directories(directory.path() / "system" / "app" / "org.vinegarhq.Sober" / "current" / "active");
    EXPECT_EQ(sober_installed(MapEnvironment({{"FLATPAK_ID", "io.example.App"}}), directory.path() / "home",
                              directory.path() / "system"),
              std::nullopt);
    EXPECT_EQ(
        sober_installed(MapEnvironment({{"FLATPAK_ID", ""}}), directory.path() / "home", directory.path() / "system"),
        std::optional<bool>(true));
}

TEST(SoberInstalledTest, ChecksTheSystemAndUserInstallations) {
    TempDir directory;
    const fs::path home = directory.path() / "home";
    const fs::path system = directory.path() / "system";
    const fs::path active = fs::path("app") / "org.vinegarhq.Sober" / "current" / "active";
    const MapEnvironment environment;
    EXPECT_EQ(sober_installed(environment, home, system), std::optional<bool>(false));
    fs::create_directories((system / active).parent_path());
    put(system / active, "not a directory");
    EXPECT_EQ(sober_installed(environment, home, system), std::optional<bool>(false));
    fs::create_directories(home / ".local" / "share" / "flatpak" / "app" / "org.vinegarhq.Sober" / "x86_64" / "commit");
    fs::create_directories(home / ".local" / "share" / "flatpak" / active.parent_path());
    fs::create_directory_symlink(
        home / ".local" / "share" / "flatpak" / "app" / "org.vinegarhq.Sober" / "x86_64" / "commit",
        home / ".local" / "share" / "flatpak" / active);
    EXPECT_EQ(sober_installed(environment, home, system), std::optional<bool>(true));
    fs::remove(home / ".local" / "share" / "flatpak" / active);
    fs::remove(system / active);
    fs::create_directories(system / active);
    EXPECT_EQ(sober_installed(environment, home, system), std::optional<bool>(true));
}

}
}
