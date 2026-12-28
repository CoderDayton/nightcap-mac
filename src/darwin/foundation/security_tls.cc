// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// SecureTransport over OpenSSL. The SSL object talks to memory BIOs; this file
// moves bytes between them and the caller's read and write callbacks, one TLS
// record at a time, so a callback is never asked for more than the peer sends.

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <climits>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "registry.h"
#include "security_x509.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using sec::kParam;
using sec::kSuccess;

using ReadFunc = std::int32_t (*)(const void* connection, void* data, std::size_t* length);
using WriteFunc = std::int32_t (*)(const void* connection, const void* data, std::size_t* length);

constexpr std::int32_t kProtocolError = -9800;
constexpr std::int32_t kWouldBlock = -9803;
constexpr std::int32_t kSessionNotFound = -9804;
constexpr std::int32_t kClosedGraceful = -9805;
constexpr std::int32_t kClosedAbort = -9806;
constexpr std::int32_t kChainInvalid = -9807;
constexpr std::int32_t kInternal = -9810;
constexpr std::int32_t kClosedNoNotify = -9816;
constexpr std::int32_t kPeerAuthCompleted = -9841;
constexpr std::int32_t kClientCertRequested = -9842;
constexpr std::int32_t kBadConfiguration = -9848;

enum SessionState : std::uint32_t { kIdle, kHandshake, kConnected, kClosed, kAborted };
enum Option : std::uint32_t { kBreakOnServerAuth, kBreakOnCertRequested, kBreakOnClientAuth };
enum Authenticate : std::uint32_t { kNever, kAlways, kTry };
constexpr std::uint32_t kServerSide = 0;
constexpr std::uint32_t kStreamType = 0;
constexpr std::size_t kRecordHeader = 5;

struct TlsState {
    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;
    BIO* in = nullptr;   // owned by ssl
    BIO* out = nullptr;  // owned by ssl
    bool client = true;
    ReadFunc read = nullptr;
    WriteFunc write = nullptr;
    const void* connection = nullptr;
    std::string record;   // the incoming record being assembled
    std::string pending;  // outgoing bytes the write callback has not taken
    std::string peer_name;
    std::string alpn;  // wire format
    bool options[3] = {};
    std::uint32_t authenticate = kNever;
    int min_version = 0, max_version = 0;
    bool started = false, auth_reported = false, cert_request_reported = false;
    std::uint32_t state = kIdle;
    Id identity = nullptr;
    std::vector<Id> chain;
};

Class g_context_class;

void context_dealloc(Id self, Sel) {
    if (auto* s = state<TlsState>(self)) {
        SSL_free(s->ssl);
        SSL_CTX_free(s->ctx);
        objc::release(s->identity);
        for (Id cert : s->chain) objc::release(cert);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

TlsState* tls_of(Id context) {
    return g_context_class != nullptr && is_kind(context, g_context_class) ? state<TlsState>(context) : nullptr;
}

int to_openssl_version(std::int32_t protocol) {
    switch (protocol) {
    case 2: return SSL3_VERSION;
    case 4: return TLS1_VERSION;
    case 7: return TLS1_1_VERSION;
    case 8: return TLS1_2_VERSION;
    case 10: return TLS1_3_VERSION;
    case 999: return 0;
    default: return -1;
    }
}

std::int32_t from_openssl_version(int version) {
    switch (version) {
    case SSL3_VERSION: return 2;
    case TLS1_VERSION: return 4;
    case TLS1_1_VERSION: return 7;
    case TLS1_2_VERSION: return 8;
    case TLS1_3_VERSION: return 10;
    default: return 0;
    }
}

bool apply_identity(TlsState& s) {
    X509* cert = nullptr;
    EVP_PKEY* key = nullptr;
    if (!sec::identity_parts(s.identity, &cert, &key)) return false;
    if (SSL_use_certificate(s.ssl, cert) != 1 || SSL_use_PrivateKey(s.ssl, key) != 1) return false;
    SSL_clear_chain_certs(s.ssl);
    for (Id extra : s.chain)
        if (X509* x509 = sec::certificate_x509(extra)) SSL_add1_chain_cert(s.ssl, x509);
    return true;
}

int client_cert(SSL* ssl, X509** cert, EVP_PKEY** key) {
    auto* s = static_cast<TlsState*>(SSL_get_app_data(ssl));
    if (s->identity == nullptr) {
        if (s->options[kBreakOnCertRequested] && !s->cert_request_reported) {
            s->cert_request_reported = true;
            return -1;
        }
        return 0;
    }
    X509* own = nullptr;
    EVP_PKEY* own_key = nullptr;
    if (!sec::identity_parts(s->identity, &own, &own_key)) return 0;
    for (Id extra : s->chain)
        if (X509* x509 = sec::certificate_x509(extra)) SSL_add1_chain_cert(ssl, x509);
    X509_up_ref(own);
    EVP_PKEY_up_ref(own_key);
    *cert = own;
    *key = own_key;
    return 1;
}

int select_alpn(SSL* ssl, const unsigned char** out, unsigned char* out_length, const unsigned char* offered,
                unsigned int offered_length, void*) {
    auto* s = static_cast<TlsState*>(SSL_get_app_data(ssl));
    if (s->alpn.empty()) return SSL_TLSEXT_ERR_NOACK;
    unsigned char* chosen = nullptr;
    const auto* ours = reinterpret_cast<const unsigned char*>(s->alpn.data());
    if (SSL_select_next_proto(&chosen, out_length, ours, static_cast<unsigned int>(s->alpn.size()), offered,
                              offered_length) != OPENSSL_NPN_NEGOTIATED)
        return SSL_TLSEXT_ERR_NOACK;
    *out = chosen;
    return SSL_TLSEXT_ERR_OK;
}

int accept_any(int, X509_STORE_CTX*) { return 1; }

bool is_ip_literal(const std::string& name) {
    ASN1_OCTET_STRING* ip = a2i_IPADDRESS(name.c_str());
    const bool parsed = ip != nullptr;
    ASN1_OCTET_STRING_free(ip);
    ERR_clear_error();
    return parsed;
}

// Verifying on our own stands in for SecureTransport's built-in check when the
// caller did not ask to break and judge the peer itself.
void use_system_verification(TlsState& s) {
    X509_STORE* store = SSL_CTX_get_cert_store(s.ctx);
    for (X509* anchor : sec::system_anchors()) X509_STORE_add_cert(store, anchor);
    SSL_set_verify(s.ssl, SSL_VERIFY_PEER, nullptr);
}

bool start(TlsState& s) {
    s.started = true;
    if (SSL_set_min_proto_version(s.ssl, s.min_version) != 1 || SSL_set_max_proto_version(s.ssl, s.max_version) != 1)
        return false;
    if (s.client) {
        SSL_set_connect_state(s.ssl);
        const bool ip = !s.peer_name.empty() && is_ip_literal(s.peer_name);
        if (!s.peer_name.empty() && !ip)
            SSL_ctrl(s.ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name, s.peer_name.data());
        if (!s.alpn.empty() && SSL_set_alpn_protos(s.ssl, reinterpret_cast<const unsigned char*>(s.alpn.data()),
                                                   static_cast<unsigned int>(s.alpn.size())) != 0)
            return false;
        if (s.options[kBreakOnServerAuth]) {
            SSL_set_verify(s.ssl, SSL_VERIFY_NONE, nullptr);
        } else {
            use_system_verification(s);
            X509_VERIFY_PARAM* param = SSL_get0_param(s.ssl);
            if (!s.peer_name.empty() &&
                (ip ? X509_VERIFY_PARAM_set1_ip_asc(param, s.peer_name.c_str())
                    : X509_VERIFY_PARAM_set1_host(param, s.peer_name.c_str(), s.peer_name.size())) != 1)
                return false;
        }
    } else {
        SSL_set_accept_state(s.ssl);
        if (s.authenticate != kNever) {
            int mode = SSL_VERIFY_PEER;
            if (s.authenticate == kAlways) mode |= SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
            if (s.options[kBreakOnClientAuth]) {
                SSL_set_verify(s.ssl, mode, accept_any);
            } else {
                use_system_verification(s);
                SSL_set_verify(s.ssl, mode, nullptr);
            }
        }
    }
    return true;
}

std::int32_t flush(TlsState& s) {
    char chunk[16384];
    for (int n; (n = BIO_read(s.out, chunk, sizeof chunk)) > 0;) s.pending.append(chunk, static_cast<std::size_t>(n));
    while (!s.pending.empty()) {
        if (s.write == nullptr) return kBadConfiguration;
        std::size_t length = s.pending.size();
        const std::int32_t status = s.write(s.connection, s.pending.data(), &length);
        if (length > s.pending.size()) length = s.pending.size();
        s.pending.erase(0, length);
        if (status == kWouldBlock || (status == kSuccess && length == 0))
            return s.pending.empty() ? kSuccess : kWouldBlock;
        if (status != kSuccess) return status;
    }
    return kSuccess;
}

// The full size of the record being assembled, or of its header until that is in.
std::size_t record_size(const std::string& record) {
    if (record.size() < kRecordHeader) return kRecordHeader;
    return kRecordHeader + (static_cast<std::size_t>(static_cast<unsigned char>(record[3])) << 8 |
                            static_cast<unsigned char>(record[4]));
}

// Reads the rest of one record and hands it to OpenSSL.
std::int32_t fill(TlsState& s) {
    if (s.read == nullptr) return kBadConfiguration;
    for (;;) {
        const std::size_t had = s.record.size();
        const std::size_t want = record_size(s.record) - had;
        s.record.resize(had + want);
        std::size_t length = want;
        const std::int32_t status = s.read(s.connection, s.record.data() + had, &length);
        if (length > want) length = want;
        s.record.resize(had + length);
        if (s.record.size() >= kRecordHeader && s.record.size() == record_size(s.record)) {
            BIO_write(s.in, s.record.data(), static_cast<int>(s.record.size()));
            s.record.clear();
            return kSuccess;
        }
        if (status != kSuccess) return status;
        if (length == 0) return kWouldBlock;
    }
}

std::int32_t fail(TlsState& s, std::int32_t status) {
    s.state = kAborted;
    return status;
}

// Runs one OpenSSL call to completion or until the callbacks would block.
template <typename Op>
std::int32_t drive(TlsState& s, Op op) {
    for (;;) {
        ERR_clear_error();
        const int result = op();
        const int error = result > 0 ? SSL_ERROR_NONE : SSL_get_error(s.ssl, result);
        const std::int32_t flushed = flush(s);
        if (flushed != kSuccess && flushed != kWouldBlock) return fail(s, flushed);
        switch (error) {
        case SSL_ERROR_NONE: return flushed;
        case SSL_ERROR_WANT_READ: {
            if (flushed == kWouldBlock) return kWouldBlock;
            const std::int32_t filled = fill(s);
            if (filled == kSuccess) continue;
            if (filled == kWouldBlock) return kWouldBlock;
            if (filled == kClosedGraceful) return fail(s, kClosedNoNotify);
            return fail(s, filled);
        }
        case SSL_ERROR_WANT_WRITE:
            if (flushed == kWouldBlock) return kWouldBlock;
            continue;
        case SSL_ERROR_WANT_X509_LOOKUP: return kClientCertRequested;
        case SSL_ERROR_ZERO_RETURN: s.state = kClosed; return kClosedGraceful;
        default: {
            const bool chain = SSL_get_verify_result(s.ssl) != X509_V_OK;
            ERR_clear_error();
            return fail(s, chain ? kChainInvalid : (s.state == kHandshake ? kProtocolError : kClosedAbort));
        }
        }
    }
}

Id create_context(void*, std::uint32_t side, std::uint32_t type) {
    if (type != kStreamType) return nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        g_context_class = Builder("__NSCFSSLContext", &objc::g_nsobject_class)
                              .ivar("_impl")
                              .method("dealloc", context_dealloc)
                              .finish();
    });
    auto* s = new TlsState;
    s->client = side != kServerSide;
    s->ctx = SSL_CTX_new(TLS_method());
    s->ssl = s->ctx != nullptr ? SSL_new(s->ctx) : nullptr;
    s->in = BIO_new(BIO_s_mem());
    s->out = BIO_new(BIO_s_mem());
    if (s->ssl == nullptr || s->in == nullptr || s->out == nullptr) {
        BIO_free(s->in);
        BIO_free(s->out);
        SSL_free(s->ssl);
        SSL_CTX_free(s->ctx);
        delete s;
        ERR_clear_error();
        return nullptr;
    }
    BIO_set_mem_eof_return(s->in, -1);
    SSL_set_bio(s->ssl, s->in, s->out);
    SSL_set_app_data(s->ssl, s);
    SSL_CTX_set_client_cert_cb(s->ctx, client_cert);
    SSL_CTX_set_alpn_select_cb(s->ctx, select_alpn, nullptr);
    SSL_CTX_set_dh_auto(s->ctx, 1);
    Id context = make_instance(g_context_class);
    state_slot(context) = s;
    return context;
}

std::int32_t set_io_funcs(Id context, ReadFunc read, WriteFunc write) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    s->read = read;
    s->write = write;
    return kSuccess;
}

std::int32_t set_connection(Id context, const void* connection) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    s->connection = connection;
    return kSuccess;
}

std::int32_t set_peer_domain_name(Id context, const char* name, std::size_t length) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    if (s->started) return kBadConfiguration;
    s->peer_name = name != nullptr ? std::string(name, length) : std::string();
    if (const auto nul = s->peer_name.find('\0'); nul != std::string::npos) s->peer_name.resize(nul);
    return kSuccess;
}

std::int32_t set_session_option(Id context, std::uint32_t option, unsigned char value) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    if (option <= kBreakOnClientAuth) s->options[option] = value != 0;
    return kSuccess;
}

std::int32_t set_version(Id context, std::int32_t protocol, bool maximum) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    if (s->started) return kBadConfiguration;
    const int version = to_openssl_version(protocol);
    if (version < 0) return kParam;
    (maximum ? s->max_version : s->min_version) = version;
    return kSuccess;
}

std::int32_t set_version_min(Id context, std::int32_t protocol) { return set_version(context, protocol, false); }
std::int32_t set_version_max(Id context, std::int32_t protocol) { return set_version(context, protocol, true); }

// The first element is the identity, the rest its chain.
std::int32_t set_certificate(Id context, Id certificates) {
    TlsState* s = tls_of(context);
    const auto* items = array_items(certificates);
    if (s == nullptr || items == nullptr || items->empty()) return kParam;
    X509* cert = nullptr;
    EVP_PKEY* key = nullptr;
    if (!sec::identity_parts(items->front(), &cert, &key)) return kParam;
    objc::release(s->identity);
    for (Id old : s->chain) objc::release(old);
    s->chain.clear();
    s->identity = objc::retain(items->front());
    for (std::size_t i = 1; i < items->size(); ++i)
        if (sec::certificate_x509((*items)[i]) != nullptr) s->chain.push_back(objc::retain((*items)[i]));
    if (!apply_identity(*s)) {
        ERR_clear_error();
        return kBadConfiguration;
    }
    return kSuccess;
}

std::int32_t set_client_side_authenticate(Id context, std::uint32_t authenticate) {
    TlsState* s = tls_of(context);
    if (s == nullptr || authenticate > kTry) return kParam;
    s->authenticate = authenticate;
    return kSuccess;
}

// OpenSSL picks its own group; the caller's PKCS #3 parameters are not needed.
std::int32_t set_diffie_hellman_params(Id context, const void*, std::size_t) {
    return tls_of(context) != nullptr ? kSuccess : kParam;
}

std::int32_t set_alpn_protocols(Id context, Id protocols) {
    TlsState* s = tls_of(context);
    const auto* items = array_items(protocols);
    if (s == nullptr || items == nullptr) return kParam;
    std::string wire;
    for (Id item : *items) {
        if (!is_kind(item, g_classes.string)) return kParam;
        const std::string name = utf8_of(item);
        if (name.empty() || name.size() > 255) return kParam;
        wire.push_back(static_cast<char>(name.size()));
        wire += name;
    }
    s->alpn = std::move(wire);
    return kSuccess;
}

std::int32_t copy_alpn_protocols(Id context, Id* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    const unsigned char* chosen = nullptr;
    unsigned int length = 0;
    SSL_get0_alpn_selected(s->ssl, &chosen, &length);
    if (chosen == nullptr || length == 0) {
        *out = new_array({});
    } else {
        Id name = new_string_utf8(std::string_view(reinterpret_cast<const char*>(chosen), length));
        *out = new_array({name});
        objc::release(name);
    }
    return kSuccess;
}

std::int32_t handshake(Id context) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    if (s->state == kClosed) return kClosedGraceful;
    if (s->state == kAborted) return kClosedAbort;
    if (s->state != kConnected) {
        if (!s->started && !start(*s)) {
            ERR_clear_error();
            return fail(*s, kBadConfiguration);
        }
        s->state = kHandshake;
        const std::int32_t status = drive(*s, [s] { return SSL_do_handshake(s->ssl); });
        if (status != kSuccess) return status;
        s->state = kConnected;
    }
    const bool breaks =
        s->client ? s->options[kBreakOnServerAuth] : s->options[kBreakOnClientAuth] && s->authenticate != kNever;
    if (breaks && !s->auth_reported) {
        s->auth_reported = true;
        return kPeerAuthCompleted;
    }
    return kSuccess;
}

std::int32_t ensure_connected(TlsState& s, Id context) {
    if (s.state == kConnected) return kSuccess;
    // A break the caller asked for reaches it here too, so no data moves before it judges the peer.
    return handshake(context);
}

std::int32_t ssl_read(Id context, void* data, std::size_t length, std::size_t* processed) {
    TlsState* s = tls_of(context);
    if (s == nullptr || processed == nullptr || (data == nullptr && length > 0)) return kParam;
    *processed = 0;
    if (s->state == kClosed) return kClosedGraceful;
    if (s->state == kAborted) return kClosedAbort;
    if (const std::int32_t status = ensure_connected(*s, context); status != kSuccess) return status;
    if (length == 0) return kSuccess;
    std::size_t got = 0;
    const std::int32_t status = drive(*s, [&] { return SSL_read_ex(s->ssl, data, length, &got); });
    *processed = got;
    return status;
}

std::int32_t ssl_write(Id context, const void* data, std::size_t length, std::size_t* processed) {
    TlsState* s = tls_of(context);
    if (s == nullptr || processed == nullptr || (data == nullptr && length > 0)) return kParam;
    *processed = 0;
    if (s->state == kClosed) return kClosedGraceful;
    if (s->state == kAborted) return kClosedAbort;
    if (const std::int32_t status = ensure_connected(*s, context); status != kSuccess) return status;
    if (length == 0) return flush(*s);
    std::size_t written = 0;
    const std::int32_t status = drive(*s, [&] { return SSL_write_ex(s->ssl, data, length, &written); });
    *processed = written;
    return status;
}

std::int32_t ssl_close(Id context) {
    TlsState* s = tls_of(context);
    if (s == nullptr) return kParam;
    if (s->state == kConnected) {
        SSL_shutdown(s->ssl);
        ERR_clear_error();
        const std::int32_t flushed = flush(*s);
        s->state = kClosed;
        return flushed == kWouldBlock ? kSuccess : flushed;
    }
    s->state = kClosed;
    return kSuccess;
}

std::int32_t get_session_state(Id context, std::uint32_t* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    *out = s->state;
    return kSuccess;
}

std::int32_t copy_peer_trust(Id context, Id* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    *out = nullptr;
    if (s->state != kConnected && s->state != kClosed) return kSuccess;
    X509* leaf = SSL_get0_peer_certificate(s->ssl);
    if (leaf == nullptr) return kSuccess;
    std::vector<X509*> chain{leaf};
    X509_up_ref(leaf);
    if (STACK_OF(X509)* presented = SSL_get_peer_cert_chain(s->ssl)) {
        for (int i = 0; i < sk_X509_num(presented); ++i) {
            X509* x509 = sk_X509_value(presented, i);
            if (X509_cmp(x509, leaf) == 0) continue;
            X509_up_ref(x509);
            chain.push_back(x509);
        }
    }
    *out = sec::new_trust(chain, !s->client, s->client ? s->peer_name : std::string());
    return kSuccess;
}

std::int32_t get_negotiated_cipher(Id context, std::uint32_t* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    const SSL_CIPHER* cipher = s->state == kConnected ? SSL_get_current_cipher(s->ssl) : nullptr;
    if (cipher == nullptr) return kSessionNotFound;
    *out = SSL_CIPHER_get_protocol_id(cipher) & 0xffff;
    return kSuccess;
}

std::int32_t get_negotiated_protocol_version(Id context, std::int32_t* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    *out = s->state == kConnected ? from_openssl_version(SSL_version(s->ssl)) : 0;
    return kSuccess;
}

std::int32_t get_number_supported_ciphers(Id context, std::size_t* out) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr) return kParam;
    const STACK_OF(SSL_CIPHER)* ciphers = SSL_get_ciphers(s->ssl);
    *out = ciphers != nullptr ? static_cast<std::size_t>(sk_SSL_CIPHER_num(ciphers)) : 0;
    return kSuccess;
}

std::int32_t get_supported_ciphers(Id context, std::uint32_t* out, std::size_t* count) {
    TlsState* s = tls_of(context);
    if (s == nullptr || out == nullptr || count == nullptr) return kParam;
    const STACK_OF(SSL_CIPHER)* ciphers = SSL_get_ciphers(s->ssl);
    const std::size_t total = ciphers != nullptr ? static_cast<std::size_t>(sk_SSL_CIPHER_num(ciphers)) : 0;
    if (*count < total) return kParam;
    for (std::size_t i = 0; i < total; ++i)
        out[i] = SSL_CIPHER_get_protocol_id(sk_SSL_CIPHER_value(ciphers, static_cast<int>(i))) & 0xffff;
    *count = total;
    return kSuccess;
}

}  // namespace

void register_security_tls(loader::HostLibrary& library) {
    define(library, "_SSLCreateContext", &create_context);
    define(library, "_SSLSetIOFuncs", &set_io_funcs);
    define(library, "_SSLSetConnection", &set_connection);
    define(library, "_SSLSetPeerDomainName", &set_peer_domain_name);
    define(library, "_SSLSetSessionOption", &set_session_option);
    define(library, "_SSLSetProtocolVersionMin", &set_version_min);
    define(library, "_SSLSetProtocolVersionMax", &set_version_max);
    define(library, "_SSLSetCertificate", &set_certificate);
    define(library, "_SSLSetClientSideAuthenticate", &set_client_side_authenticate);
    define(library, "_SSLSetDiffieHellmanParams", &set_diffie_hellman_params);
    define(library, "_SSLSetALPNProtocols", &set_alpn_protocols);
    define(library, "_SSLCopyALPNProtocols", &copy_alpn_protocols);
    define(library, "_SSLHandshake", &handshake);
    define(library, "_SSLRead", &ssl_read);
    define(library, "_SSLWrite", &ssl_write);
    define(library, "_SSLClose", &ssl_close);
    define(library, "_SSLGetSessionState", &get_session_state);
    define(library, "_SSLCopyPeerTrust", &copy_peer_trust);
    define(library, "_SSLGetNegotiatedCipher", &get_negotiated_cipher);
    define(library, "_SSLGetNegotiatedProtocolVersion", &get_negotiated_protocol_version);
    define(library, "_SSLGetNumberSupportedCiphers", &get_number_supported_ciphers);
    define(library, "_SSLGetSupportedCiphers", &get_supported_ciphers);
}

}  // namespace nightcap::darwin
