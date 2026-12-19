// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <openssl/types.h>

#include <cstdint>
#include <string>
#include <vector>

#include "fnd.h"

namespace nightcap::darwin::sec {

using fnd::Id;

inline constexpr std::int32_t kSuccess = 0;
inline constexpr std::int32_t kParam = -50;
inline constexpr std::int32_t kAllocate = -108;
inline constexpr std::int32_t kAuthFailed = -25293;
inline constexpr std::int32_t kItemNotFound = -25300;
inline constexpr std::int32_t kNoTrustSettings = -25263;
inline constexpr std::int32_t kDecode = -26275;

// The system CA bundle, read once; borrowed.
const std::vector<X509*>& system_anchors();
// +1 SecCertificate; takes over one reference to x509.
Id new_certificate(X509* x509);
// Borrowed; null when certificate is not one.
X509* certificate_x509(Id certificate);
bool identity_parts(Id identity, X509** certificate, EVP_PKEY** key);
// +1 SecTrust over a presented chain, leaf first; takes over one reference to each.
// A server's trust also checks the leaf against peer_name, when there is one.
Id new_trust(const std::vector<X509*>& chain, bool verifying_client, std::string peer_name = {});

}  // namespace nightcap::darwin::sec
