// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/system_proxy.h"

#include <gtest/gtest.h>

namespace nightcap::runtime {
namespace {

TEST(SystemProxyTest, DirectMeansNoProxy) {
  const SystemProxyResult result = SelectSystemProxy({"direct://"});
  EXPECT_TRUE(result) << result.error;
  EXPECT_FALSE(result.proxy.has_value());
}

TEST(SystemProxyTest, TakesTheFirstCandidate) {
  const SystemProxyResult result = SelectSystemProxy({"http://proxy.example:3128", "direct://"});
  ASSERT_TRUE(result) << result.error;
  ASSERT_TRUE(result.proxy.has_value());
  EXPECT_EQ(result.proxy->host, "proxy.example");
  EXPECT_EQ(result.proxy->port, 3128);
  EXPECT_EQ(result.proxy->scheme, "http");
}

TEST(SystemProxyTest, UsesTheSchemeDefaultPort) {
  const SystemProxyResult result = SelectSystemProxy({"http://proxy.example"});
  ASSERT_TRUE(result) << result.error;
  ASSERT_TRUE(result.proxy.has_value());
  EXPECT_EQ(result.proxy->port, 80);
}

TEST(SystemProxyTest, SkipsCandidatesItCannotUse) {
  const SystemProxyResult result =
      SelectSystemProxy({"socks4://proxy.example:1080", "http://user:pw@proxy.example:1", "http://proxy.example:3128"});
  ASSERT_TRUE(result) << result.error;
  ASSERT_TRUE(result.proxy.has_value());
  EXPECT_EQ(result.proxy->port, 3128);
  EXPECT_FALSE(SelectSystemProxy({"direct://", "http://proxy.example:3128"}).proxy.has_value());
}

TEST(SystemProxyTest, AcceptsSocks5) {
  const SystemProxyResult result = SelectSystemProxy({"socks5://127.0.0.1:1080"});
  ASSERT_TRUE(result) << result.error;
  ASSERT_TRUE(result.proxy.has_value());
  EXPECT_EQ(result.proxy->port, 1080);
}

TEST(SystemProxyTest, RejectsWhatItCannotUse) {
  EXPECT_FALSE(SelectSystemProxy({}));
  EXPECT_FALSE(SelectSystemProxy({"http://user:secret@proxy.example:3128"}));
  EXPECT_FALSE(SelectSystemProxy({"ftp://proxy.example:21"}));
  EXPECT_FALSE(SelectSystemProxy({"not a uri"}));
}

}
}
