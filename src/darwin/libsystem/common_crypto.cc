// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CommonCrypto's random bytes, and its one-shot CCCrypt on OpenSSL. Ciphers come from a private
// library context, so loading the legacy provider (DES, CAST, RC2, RC4,
// Blowfish) doesn't change what the rest of the process negotiates.

#include <openssl/evp.h>
#include <openssl/provider.h>
#include <openssl/rand.h>

#include <cstddef>
#include <cstdint>
#include <memory>

#include "registry.h"

namespace nightcap::darwin {
namespace {

constexpr std::int32_t kCCSuccess = 0;
constexpr std::int32_t kCCParamError = -4300;
constexpr std::int32_t kCCBufferTooSmall = -4301;
constexpr std::int32_t kCCMemoryFailure = -4302;
constexpr std::int32_t kCCAlignmentError = -4303;
constexpr std::int32_t kCCDecodeError = -4304;
constexpr std::int32_t kCCUnimplemented = -4305;
constexpr std::int32_t kCCKeySizeError = -4310;

constexpr std::uint32_t kCCEncrypt = 0;
constexpr std::uint32_t kCCDecrypt = 1;
constexpr std::uint32_t kCCOptionPKCS7Padding = 1;
constexpr std::uint32_t kCCOptionECBMode = 2;

struct Algorithm {
    const char* cbc;
    const char* ecb;  // null for a stream cipher
    std::size_t min_key, max_key;
    bool variable_key;
};

// Indexed by CCAlgorithm: AES, DES, 3DES, CAST, RC4, RC2, Blowfish.
constexpr Algorithm kAlgorithms[] = {
    {nullptr, nullptr, 16, 32, false},
    {"DES-CBC", "DES-ECB", 8, 8, false},
    {"DES-EDE3-CBC", "DES-EDE3-ECB", 24, 24, false},
    {"CAST5-CBC", "CAST5-ECB", 5, 16, true},
    {"RC4", nullptr, 1, 512, true},
    {"RC2-CBC", "RC2-ECB", 1, 128, true},
    {"BF-CBC", "BF-ECB", 8, 56, true},
};

const char* aes_name(std::size_t key, bool ecb) {
    switch (key) {
    case 16: return ecb ? "AES-128-ECB" : "AES-128-CBC";
    case 24: return ecb ? "AES-192-ECB" : "AES-192-CBC";
    case 32: return ecb ? "AES-256-ECB" : "AES-256-CBC";
    default: return nullptr;
    }
}

OSSL_LIB_CTX* crypto_context() {
    static OSSL_LIB_CTX* const context = [] {
        OSSL_LIB_CTX* made = OSSL_LIB_CTX_new();
        if (made != nullptr) {
            OSSL_PROVIDER_load(made, "default");
            OSSL_PROVIDER_load(made, "legacy");
        }
        return made;
    }();
    return context;
}

struct CipherFree {
    void operator()(EVP_CIPHER* cipher) const { EVP_CIPHER_free(cipher); }
    void operator()(EVP_CIPHER_CTX* context) const { EVP_CIPHER_CTX_free(context); }
};

std::int32_t cc_crypt(std::uint32_t op, std::uint32_t algorithm, std::uint32_t options, const void* key,
                      std::size_t key_length, const void* iv, const void* in, std::size_t in_length, void* out,
                      std::size_t out_available, std::size_t* out_moved) {
    if (out_moved != nullptr) *out_moved = 0;
    if ((op != kCCEncrypt && op != kCCDecrypt) || key == nullptr || (in == nullptr && in_length != 0)) {
        return kCCParamError;
    }
    if (algorithm >= std::size(kAlgorithms)) return kCCParamError;
    const Algorithm& spec = kAlgorithms[algorithm];
    if (key_length < spec.min_key || key_length > spec.max_key) return kCCKeySizeError;
    const bool ecb = (options & kCCOptionECBMode) != 0;
    const char* name = algorithm == 0 ? aes_name(key_length, ecb) : (ecb && spec.ecb ? spec.ecb : spec.cbc);
    if (name == nullptr) return kCCKeySizeError;

    OSSL_LIB_CTX* library = crypto_context();
    if (library == nullptr) return kCCMemoryFailure;
    const std::unique_ptr<EVP_CIPHER, CipherFree> cipher(EVP_CIPHER_fetch(library, name, nullptr));
    if (cipher == nullptr) return kCCUnimplemented;

    const auto block = static_cast<std::size_t>(EVP_CIPHER_get_block_size(cipher.get()));
    const bool pad = (options & kCCOptionPKCS7Padding) != 0 && block > 1;
    if (block > 1 && !pad && in_length % block != 0) return kCCAlignmentError;
    const std::size_t needed = op == kCCEncrypt && pad ? (in_length / block + 1) * block : in_length;
    if (out_available < needed) {
        if (out_moved != nullptr) *out_moved = needed;
        return kCCBufferTooSmall;
    }

    const std::unique_ptr<EVP_CIPHER_CTX, CipherFree> context(EVP_CIPHER_CTX_new());
    if (context == nullptr) return kCCMemoryFailure;
    const int encrypt = op == kCCEncrypt ? 1 : 0;
    if (EVP_CipherInit_ex2(context.get(), cipher.get(), nullptr, nullptr, encrypt, nullptr) != 1) {
        return kCCUnimplemented;
    }
    if (spec.variable_key && EVP_CIPHER_CTX_set_key_length(context.get(), static_cast<int>(key_length)) != 1) {
        return kCCKeySizeError;
    }
    // CommonCrypto's RC2 uses the whole key as effective bits; OpenSSL defaults to 128.
    constexpr std::uint32_t kRC2 = 5;
    if (algorithm == kRC2 &&
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_SET_RC2_KEY_BITS, static_cast<int>(key_length * 8), nullptr) != 1) {
        return kCCKeySizeError;
    }
    // CommonCrypto treats a null IV as zeros; OpenSSL keeps the context's.
    const unsigned char zeros[EVP_MAX_IV_LENGTH] = {};
    const auto* vector = static_cast<const unsigned char*>(iv != nullptr ? iv : zeros);
    if (EVP_CipherInit_ex2(context.get(), nullptr, static_cast<const unsigned char*>(key), vector, encrypt, nullptr) !=
        1) {
        return kCCParamError;
    }
    EVP_CIPHER_CTX_set_padding(context.get(), pad ? 1 : 0);

    auto* bytes = static_cast<unsigned char*>(out);
    int written = 0;
    if (in_length != 0 && EVP_CipherUpdate(context.get(), bytes, &written, static_cast<const unsigned char*>(in),
                                           static_cast<int>(in_length)) != 1) {
        return kCCParamError;
    }
    int tail = 0;
    if (EVP_CipherFinal_ex(context.get(), bytes + written, &tail) != 1) {
        return op == kCCDecrypt ? kCCDecodeError : kCCAlignmentError;
    }
    if (out_moved != nullptr) *out_moved = static_cast<std::size_t>(written + tail);
    return kCCSuccess;
}

}

static std::int32_t random_generate_bytes(void* bytes, std::size_t count) {
    constexpr std::int32_t kCCRNGFailure = -4307;
    return RAND_bytes_ex(nullptr, static_cast<unsigned char*>(bytes), count, 0) == 1 ? kCCSuccess : kCCRNGFailure;
}

void register_common_crypto(loader::HostLibrary& library) {
    define(library, "_CCCrypt", &cc_crypt);
    define(library, "_CCRandomGenerateBytes", &random_generate_bytes);
}

}
