// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Certificates, identities and trust over OpenSSL. Trust is judged against the
// system CA bundle, or only the anchors the caller sets.

#include "security_x509.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/pkcs12.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>
#include <sys/random.h>

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <mutex>
#include <string>

#include "registry.h"

namespace nightcap::darwin {
namespace sec {
namespace {

using namespace fnd;
using CFIndex = long;

constexpr std::uint32_t kResultInvalid = 0;
constexpr std::uint32_t kResultUnspecified = 4;
constexpr std::uint32_t kResultRecoverable = 5;
constexpr std::uint32_t kDomainSystem = 2;
constexpr std::int32_t kUnimplemented = -4;

struct CertState {
    X509* x509 = nullptr;
};
struct IdentityState {
    Id certificate = nullptr;
    EVP_PKEY* key = nullptr;
};
struct TrustState {
    std::vector<Id> chain;
    std::vector<Id> anchors;
    bool anchors_set = false;
    bool anchors_only = false;
    bool verifying_client = false;
    std::string peer_name;
};

Class g_cert_class, g_identity_class, g_trust_class;
Id g_passphrase, g_keychain_option, g_item_identity, g_item_chain, g_policy_ssl, g_policy_oid, g_policy_client;
const void* g_random_default = nullptr;

void release_all(std::vector<Id>& objects) {
    for (Id object : objects) objc::release(object);
    objects.clear();
}

void cert_dealloc(Id self, Sel) {
    if (auto* s = state<CertState>(self)) {
        X509_free(s->x509);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

signed char cert_is_equal(Id self, Sel, Id other) {
    X509* theirs = certificate_x509(other);
    return theirs != nullptr && X509_cmp(state<CertState>(self)->x509, theirs) == 0 ? 1 : 0;
}

std::uint64_t cert_hash(Id self, Sel) {
    return static_cast<std::uint64_t>(X509_issuer_and_serial_hash(state<CertState>(self)->x509));
}

void identity_dealloc(Id self, Sel) {
    if (auto* s = state<IdentityState>(self)) {
        objc::release(s->certificate);
        EVP_PKEY_free(s->key);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void trust_dealloc(Id self, Sel) {
    if (auto* s = state<TrustState>(self)) {
        release_all(s->chain);
        release_all(s->anchors);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void make_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_cert_class = Builder("__NSCFSecCertificate", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", cert_dealloc)
                           .method("isEqual:", cert_is_equal)
                           .method("hash", cert_hash)
                           .finish();
        g_identity_class = Builder("__NSCFSecIdentity", &objc::g_nsobject_class)
                               .ivar("_impl")
                               .method("dealloc", identity_dealloc)
                               .finish();
        g_trust_class =
            Builder("__NSCFSecTrust", &objc::g_nsobject_class).ivar("_impl").method("dealloc", trust_dealloc).finish();
    });
}

TrustState* trust_of(Id trust) { return is_kind(trust, g_trust_class) ? state<TrustState>(trust) : nullptr; }

Id new_identity(X509* x509, EVP_PKEY* key) {
    make_classes();
    Id identity = make_instance(g_identity_class);
    state_slot(identity) = new IdentityState{new_certificate(x509), key};
    return identity;
}

const std::vector<X509*>& load_system_anchors() {
    static std::vector<X509*>* const anchors = [] {
        auto* list = new std::vector<X509*>;
        std::vector<std::string> paths;
        if (const char* env = std::getenv(X509_get_default_cert_file_env()); env != nullptr && env[0] != '\0')
            paths.emplace_back(env);
        paths.emplace_back(X509_get_default_cert_file());
        paths.emplace_back("/etc/ssl/certs/ca-certificates.crt");
        paths.emplace_back("/etc/pki/tls/certs/ca-bundle.crt");
        paths.emplace_back("/etc/ssl/ca-bundle.pem");
        for (const std::string& path : paths) {
            BIO* file = BIO_new_file(path.c_str(), "r");
            if (file == nullptr) continue;
            while (X509* x509 = PEM_read_bio_X509(file, nullptr, nullptr, nullptr)) list->push_back(x509);
            BIO_free(file);
            if (!list->empty()) break;
        }
        ERR_clear_error();
        return list;
    }();
    return *anchors;
}

Id certificate_create_with_data(void*, Id data) {
    if (!is_kind(data, g_classes.data)) return nullptr;
    const std::string_view bytes = data_view(data);
    const auto* cursor = reinterpret_cast<const unsigned char*>(bytes.data());
    const auto* end = cursor + bytes.size();
    if (bytes.size() > LONG_MAX) return nullptr;
    X509* x509 = d2i_X509(nullptr, &cursor, static_cast<long>(bytes.size()));
    if (x509 == nullptr || cursor != end) {
        X509_free(x509);
        ERR_clear_error();
        return nullptr;
    }
    return new_certificate(x509);
}

Id certificate_copy_data(Id certificate) {
    X509* x509 = certificate_x509(certificate);
    if (x509 == nullptr) return nullptr;
    unsigned char* der = nullptr;
    const int length = i2d_X509(x509, &der);
    if (length <= 0) return nullptr;
    Id data = new_data_from(der, static_cast<std::size_t>(length));
    OPENSSL_free(der);
    return data;
}

std::int32_t trust_set_anchors(Id trust, Id anchors) {
    TrustState* t = trust_of(trust);
    if (t == nullptr) return kParam;
    release_all(t->anchors);
    if (const auto* items = array_items(anchors)) {
        for (Id item : *items)
            if (certificate_x509(item) != nullptr) t->anchors.push_back(objc::retain(item));
    }
    // NULL restores the system's anchors; an empty array trusts none.
    t->anchors_set = t->anchors_only = anchors != nullptr;
    return kSuccess;
}

std::int32_t trust_set_anchors_only(Id trust, unsigned char only) {
    TrustState* t = trust_of(trust);
    if (t == nullptr) return kParam;
    t->anchors_only = only != 0;
    return kSuccess;
}

std::int32_t trust_evaluate(Id trust, std::uint32_t* result) {
    TrustState* t = trust_of(trust);
    if (t == nullptr || result == nullptr) return kParam;
    *result = kResultInvalid;
    std::vector<X509*> presented;
    for (Id cert : t->chain) presented.push_back(certificate_x509(cert));
    if (presented.empty()) {
        *result = kResultRecoverable;
        return kSuccess;
    }
    X509_STORE* store = X509_STORE_new();
    STACK_OF(X509)* untrusted = sk_X509_new_null();
    X509_STORE_CTX* ctx = X509_STORE_CTX_new();
    if (store == nullptr || untrusted == nullptr || ctx == nullptr) {
        X509_STORE_CTX_free(ctx);
        sk_X509_free(untrusted);
        X509_STORE_free(store);
        return kAllocate;
    }
    for (Id anchor : t->anchors) X509_STORE_add_cert(store, certificate_x509(anchor));
    if (!t->anchors_set || !t->anchors_only)
        for (X509* anchor : system_anchors()) X509_STORE_add_cert(store, anchor);
    // Apple accepts an intermediate set as an anchor.
    if (t->anchors_set) X509_STORE_set_flags(store, X509_V_FLAG_PARTIAL_CHAIN);
    for (std::size_t i = 1; i < presented.size(); ++i) sk_X509_push(untrusted, presented[i]);
    bool trusted = false;
    if (X509_STORE_CTX_init(ctx, store, presented[0], untrusted) == 1) {
        X509_STORE_CTX_set_purpose(ctx, t->verifying_client ? X509_PURPOSE_SSL_CLIENT : X509_PURPOSE_SSL_SERVER);
        bool named = true;
        if (!t->verifying_client && !t->peer_name.empty()) {
            X509_VERIFY_PARAM* param = X509_STORE_CTX_get0_param(ctx);
            named = X509_VERIFY_PARAM_set1_ip_asc(param, t->peer_name.c_str()) == 1 ||
                    X509_VERIFY_PARAM_set1_host(param, t->peer_name.c_str(), t->peer_name.size()) == 1;
        }
        trusted = named && X509_verify_cert(ctx) == 1;
        if (trusted) {
            if (STACK_OF(X509)* built = X509_STORE_CTX_get1_chain(ctx)) {
                std::vector<Id> chain;
                for (int i = 0; i < sk_X509_num(built); ++i) chain.push_back(new_certificate(sk_X509_value(built, i)));
                sk_X509_free(built);  // the references moved into the certificates
                release_all(t->chain);
                t->chain = std::move(chain);
            }
        }
    }
    ERR_clear_error();
    X509_STORE_CTX_free(ctx);
    sk_X509_free(untrusted);
    X509_STORE_free(store);
    *result = trusted ? kResultUnspecified : kResultRecoverable;
    return kSuccess;
}

CFIndex trust_get_certificate_count(Id trust) {
    const TrustState* t = trust_of(trust);
    return t != nullptr ? static_cast<CFIndex>(t->chain.size()) : 0;
}

Id trust_get_certificate_at_index(Id trust, CFIndex index) {
    const TrustState* t = trust_of(trust);
    if (t == nullptr || index < 0 || static_cast<std::size_t>(index) >= t->chain.size()) return nullptr;
    return t->chain[static_cast<std::size_t>(index)];
}

// Only the system domain holds certificates; their empty settings mean trusted for everything.
std::int32_t trust_settings_copy_certificates(std::uint32_t domain, Id* out) {
    if (domain != kDomainSystem) return kNoTrustSettings;
    const std::vector<X509*>& anchors = system_anchors();
    if (anchors.empty()) return kNoTrustSettings;
    if (out == nullptr) return kSuccess;
    std::vector<Id> certificates;
    for (X509* anchor : anchors) {
        X509_up_ref(anchor);
        certificates.push_back(new_certificate(anchor));
    }
    *out = new_array(certificates);
    release_all(certificates);
    return kSuccess;
}

std::int32_t trust_settings_copy_trust_settings(Id certificate, std::uint32_t domain, Id* out) {
    if (certificate_x509(certificate) == nullptr || out == nullptr) return kParam;
    if (domain != kDomainSystem) return kItemNotFound;
    *out = new_array({});
    return kSuccess;
}

Id policy_copy_properties(Id policy) {
    if (policy == nullptr) return nullptr;
    return new_dictionary_from({{g_policy_oid, g_policy_ssl}});
}

// StudioMCP checks its own HTTPS connections with these. Its link to Studio is plain local traffic, so they refuse:
// no certificate passes.
Id policy_create_ssl(unsigned char, Id) { return new_dictionary_from({{g_policy_oid, g_policy_ssl}}); }
std::int32_t trust_create_with_certificates(Id, Id, Id* trust) {
    if (trust != nullptr) *trust = nullptr;
    return kUnimplemented;
}
unsigned char trust_evaluate_with_error(Id, Id* error) {
    if (error != nullptr) *error = nullptr;
    return 0;
}
std::int32_t trust_set_refused(Id, Id) { return kUnimplemented; }
Id certificate_copy_subject_summary(Id) { return nullptr; }
Id copy_error_message(std::int32_t status, void*) { return new_string_utf8("OSStatus " + std::to_string(status)); }

std::int32_t pkcs12_import(Id data, Id options, Id* items) {
    if (!is_kind(data, g_classes.data) || items == nullptr) return kParam;
    std::string passphrase;
    if (Id pass = options != nullptr ? msg(options, "objectForKey:", g_passphrase) : nullptr;
        is_kind(pass, g_classes.string)) {
        passphrase = utf8_of(pass);
    }
    const std::string_view bytes = data_view(data);
    if (bytes.size() > INT_MAX) return kDecode;
    BIO* input = BIO_new_mem_buf(bytes.data(), static_cast<int>(bytes.size()));
    PKCS12* p12 = input != nullptr ? d2i_PKCS12_bio(input, nullptr) : nullptr;
    BIO_free(input);
    if (p12 == nullptr) {
        ERR_clear_error();
        return kDecode;
    }
    // An empty passphrase may have been encoded as none at all; a file without a MAC has nothing to check.
    const char* pass = passphrase.c_str();
    if (PKCS12_mac_present(p12) == 1 && PKCS12_verify_mac(p12, pass, static_cast<int>(passphrase.size())) != 1) {
        if (!passphrase.empty() || PKCS12_verify_mac(p12, nullptr, 0) != 1) {
            PKCS12_free(p12);
            ERR_clear_error();
            return kAuthFailed;
        }
        pass = nullptr;
    }
    EVP_PKEY* key = nullptr;
    X509* cert = nullptr;
    STACK_OF(X509)* extra = nullptr;
    const bool parsed = PKCS12_parse(p12, pass, &key, &cert, &extra) == 1;
    PKCS12_free(p12);
    ERR_clear_error();
    if (!parsed) return kDecode;

    std::vector<Id> chain;
    std::vector<std::pair<Id, Id>> entries;
    Id identity = nullptr;
    if (cert != nullptr) {
        X509_up_ref(cert);
        chain.push_back(new_certificate(cert));
        if (key != nullptr) {
            identity = new_identity(cert, key);
            key = nullptr;
            cert = nullptr;
        }
    }
    X509_free(cert);
    EVP_PKEY_free(key);
    for (int i = 0; extra != nullptr && i < sk_X509_num(extra); ++i)
        chain.push_back(new_certificate(sk_X509_value(extra, i)));
    sk_X509_free(extra);
    Id chain_array = chain.empty() ? nullptr : new_array(chain);
    if (identity != nullptr) entries.emplace_back(g_item_identity, identity);
    if (chain_array != nullptr) entries.emplace_back(g_item_chain, chain_array);
    Id entry = entries.empty() ? nullptr : new_dictionary_from(entries);
    *items = entry != nullptr ? new_array({entry}) : new_array({});
    objc::release(entry);
    objc::release(chain_array);
    objc::release(identity);
    release_all(chain);
    return kSuccess;
}

int random_copy_bytes(const void* rnd, std::size_t count, void* bytes) {
    if (rnd != g_random_default || (count > 0 && bytes == nullptr)) return kParam;
    auto* out = static_cast<unsigned char*>(bytes);
    while (count > 0) {
        const ssize_t got = ::getrandom(out, count, 0);
        if (got < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        out += got;
        count -= static_cast<std::size_t>(got);
    }
    return 0;
}

}  // namespace

const std::vector<X509*>& system_anchors() { return load_system_anchors(); }

Id new_certificate(X509* x509) {
    make_classes();
    Id certificate = make_instance(g_cert_class);
    state_slot(certificate) = new CertState{x509};
    return certificate;
}

X509* certificate_x509(Id certificate) {
    make_classes();
    return is_kind(certificate, g_cert_class) ? state<CertState>(certificate)->x509 : nullptr;
}

bool identity_parts(Id identity, X509** certificate, EVP_PKEY** key) {
    make_classes();
    if (!is_kind(identity, g_identity_class)) return false;
    const IdentityState* s = state<IdentityState>(identity);
    *certificate = certificate_x509(s->certificate);
    *key = s->key;
    return true;
}

Id new_trust(const std::vector<X509*>& chain, bool verifying_client, std::string peer_name) {
    make_classes();
    Id trust = make_instance(g_trust_class);
    auto* t = new TrustState;
    for (X509* x509 : chain) t->chain.push_back(new_certificate(x509));
    t->verifying_client = verifying_client;
    t->peer_name = std::move(peer_name);
    state_slot(trust) = t;
    return trust;
}

}  // namespace sec

void register_security_x509(loader::HostLibrary& library) {
    using namespace sec;
    g_passphrase = fnd::constant_string("passphrase");
    g_keychain_option = fnd::constant_string("keychain");
    g_item_identity = fnd::constant_string("identity");
    g_item_chain = fnd::constant_string("chain");
    g_policy_ssl = fnd::constant_string("1.2.840.113635.100.1.3");
    g_policy_oid = fnd::constant_string("SecPolicyOid");
    g_policy_client = fnd::constant_string("SecPolicyClient");
    define(library, "_kSecImportExportPassphrase", &g_passphrase);
    define(library, "_kSecImportExportKeychain", &g_keychain_option);
    define(library, "_kSecImportItemIdentity", &g_item_identity);
    define(library, "_kSecImportItemCertChain", &g_item_chain);
    define(library, "_kSecPolicyAppleSSL", &g_policy_ssl);
    define(library, "_kSecPolicyOid", &g_policy_oid);
    define(library, "_kSecPolicyClient", &g_policy_client);
    define(library, "_kSecRandomDefault", &g_random_default);
    define(library, "_SecCertificateCreateWithData", &certificate_create_with_data);
    define(library, "_SecCertificateCopyData", &certificate_copy_data);
    define(library, "_SecTrustSetAnchorCertificates", &trust_set_anchors);
    define(library, "_SecTrustSetAnchorCertificatesOnly", &trust_set_anchors_only);
    define(library, "_SecTrustEvaluate", &trust_evaluate);
    define(library, "_SecTrustGetCertificateCount", &trust_get_certificate_count);
    define(library, "_SecTrustGetCertificateAtIndex", &trust_get_certificate_at_index);
    define(library, "_SecTrustSettingsCopyCertificates", &trust_settings_copy_certificates);
    define(library, "_SecTrustSettingsCopyTrustSettings", &trust_settings_copy_trust_settings);
    define(library, "_SecPolicyCopyProperties", &policy_copy_properties);
    define(library, "_SecPKCS12Import", &pkcs12_import);
    define(library, "_SecPolicyCreateSSL", &policy_create_ssl);
    define(library, "_SecTrustCreateWithCertificates", &trust_create_with_certificates);
    define(library, "_SecTrustEvaluateWithError", &trust_evaluate_with_error);
    define(library, "_SecTrustSetOCSPResponse", &trust_set_refused);
    define(library, "_SecTrustSetVerifyDate", &trust_set_refused);
    define(library, "_SecCertificateCopySubjectSummary", &certificate_copy_subject_summary);
    define(library, "_SecCopyErrorMessageString", &copy_error_message);
    define(library, "_SecRandomCopyBytes", &random_copy_bytes);
}

}  // namespace nightcap::darwin
