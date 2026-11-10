// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>
#include <string_view>

#include "fnd.h"

namespace nightcap::darwin::fnd {

struct UrlParts {
  std::string scheme, userinfo, host, path, query, fragment;
  int port = -1;
  bool has_scheme = false, has_authority = false, has_query = false, has_fragment = false;

  std::string string() const;
};

enum class PercentSet { kPath, kQuery, kFragment, kHost, kUser, kUnreservedOnly };

std::string percent_encode(std::string_view text, PercentSet set);
std::string percent_decode(std::string_view text);

// The URL resolved against its base.
UrlParts url_parts(Id url);
Id url_with_parts(const UrlParts& parts);  // autoreleased

void define_url();
void define_net();
void define_files();
void define_tasks();

}
