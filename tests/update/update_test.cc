// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <curl/curl.h>
#include <gtest/gtest.h>
#include <minizip/zip.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <thread>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/update/background_update_process.h"
#include "nightcap/update/http_download.h"
#include "nightcap/update/state_file.h"
#include "nightcap/update/zip_archive.h"

namespace nightcap::update {
namespace {

class TemporaryDirectory final {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/nightcap_update_XXXXXX";
    const char* created = mkdtemp(pattern);
    if (created != nullptr) root_ = created;
  }

  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }

  const std::filesystem::path& root() const { return root_; }

 private:
  std::filesystem::path root_;
};

void Write(const std::filesystem::path& path, std::string_view contents) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << contents;
  // Approval artifacts are rejected when group or world writable, which a
  // permissive umask would otherwise leave them.
  chmod(path.c_str(), 0600);
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
}


bool CreateZip(const std::filesystem::path& path) {
  zipFile archive = zipOpen64(path.c_str(), APPEND_STATUS_CREATE);
  if (archive == nullptr) return false;
  const std::vector<std::pair<std::string, std::string>> entries = {
      {"ignored.txt", "ignored"},
      {"assets/content/first.txt", "first"},
      {"assets/nested/second.txt", "second"},
  };
  for (const auto& [name, contents] : entries) {
    if (zipOpenNewFileInZip64(archive, name.c_str(), nullptr, nullptr, 0,
                              nullptr, 0, nullptr, Z_DEFLATED,
                              Z_DEFAULT_COMPRESSION, 1) != ZIP_OK ||
        zipWriteInFileInZip(archive, contents.data(),
                            static_cast<unsigned int>(contents.size())) !=
            ZIP_OK ||
        zipCloseFileInZip(archive) != ZIP_OK) {
      zipClose(archive, nullptr);
      return false;
    }
  }
  return zipClose(archive, nullptr) == ZIP_OK;
}

TEST(UpdateStateFileTest, ReplacesStateAndRejectsMalformedOrIndirectFiles) {
  TemporaryDirectory temporary;
  const auto state = temporary.root() / "update.json";
  EXPECT_TRUE(ReadStateFile(state).is_null());
  ASSERT_TRUE(WriteStateFile(state, {{"phase", "downloading"}}));
  ASSERT_TRUE(
      WriteStateFile(state, {{"phase", "ready"}, {"version_code", 2998}}));
  EXPECT_EQ(ReadStateFile(state)["phase"], "ready");
  Write(state, "{broken");
  EXPECT_TRUE(ReadStateFile(state).is_null());
  std::filesystem::remove(state);
  const auto target = temporary.root() / "target";
  Write(target, "{}");
  std::filesystem::create_symlink(target, state);
  EXPECT_TRUE(ReadStateFile(state).is_null());
}

TEST(HttpDownloadPolicyTest, RejectsCredentialsAndHostSuffixTricks) {
  const std::vector<std::string> hosts = {"rbxcdn.com"};
  EXPECT_TRUE(IsTrustedHttpsUrl("https://setup.rbxcdn.com/a", hosts));
  EXPECT_FALSE(IsTrustedHttpsUrl("http://setup.rbxcdn.com/a", hosts));
  EXPECT_FALSE(IsTrustedHttpsUrl("https://rbxcdn.com.attacker.test/a", hosts));
  EXPECT_FALSE(IsTrustedHttpsUrl("https://user@rbxcdn.com/a", hosts));
}

TEST(HttpDownloadPolicyTest, PointsAtTheDnsFaqWhenAHostDoesNotResolve) {
  // .invalid never resolves (RFC 6761), so this needs no network.
  HttpTransferRequest request;
  request.url = "https://nightcap-dns-test.invalid/a";
  request.allowed_hosts = {"nightcap-dns-test.invalid"};
  request.maximum_bytes = 1024;
  request.maximum_attempts = 1;
  request.retry_delay_ms = 0;
  const HttpBytesResult result = DownloadBytes(request);
  ASSERT_FALSE(result);
  EXPECT_NE(result.error.find("nightcap-dns-test.invalid"), std::string::npos)
      << result.error;
  EXPECT_NE(result.error.find("your DNS could not find this server"),
            std::string::npos)
      << result.error;
  EXPECT_NE(result.error.find("FAQ"), std::string::npos) << result.error;
}

TEST(HttpDownloadPolicyTest, PointsAtTheDnsFaqWhenAServerAnswersWithoutTls) {
  const std::string described = DescribeCurlFailure(
      CURLE_SSL_CONNECT_ERROR,
      "TLS connect error: error:0A00010B:SSL routines::wrong version number");
  EXPECT_NE(described.find("wrong version number"), std::string::npos)
      << described;
  EXPECT_NE(described.find("not HTTPS"), std::string::npos) << described;
  EXPECT_NE(described.find("FAQ"), std::string::npos) << described;

  const std::string other = DescribeCurlFailure(
      CURLE_SSL_CONNECT_ERROR, "TLS connect error: certificate expired");
  EXPECT_EQ(other, "TLS connect error: certificate expired");
}

// Providers that block a site drop, reset or redirect its connections.
TEST(HttpDownloadPolicyTest, PointsAtTheBlockedNetworkFaqWhenAServerIsCutOff) {
  const std::pair<int, const char*> blocked[] = {
      {CURLE_COULDNT_CONNECT,
       "Failed to connect to setup.rbxcdn.com port 443 after 5001 ms"},
      {CURLE_OPERATION_TIMEDOUT, "Connection timed out after 5001 milliseconds"},
      {CURLE_RECV_ERROR, "Recv failure: Connection reset by peer"},
      {CURLE_GOT_NOTHING, "Empty reply from server"},
      {CURLE_SSL_CONNECT_ERROR, "Recv failure: Connection reset by peer"},
      {CURLE_SSL_CONNECT_ERROR,
       "TLS connect error: unexpected eof while reading"},
      {CURLE_PEER_FAILED_VERIFICATION,
       "SSL: no alternative certificate subject name matches target host"},
      {CURLE_PEER_FAILED_VERIFICATION,
       "SSL certificate problem: self-signed certificate"},
  };
  for (const auto& [code, message] : blocked) {
    const std::string described = DescribeCurlFailure(code, message);
    EXPECT_NE(described.find(message), std::string::npos) << described;
    EXPECT_NE(described.find("blocking"), std::string::npos) << described;
    EXPECT_NE(described.find("cannot reach the download server"),
              std::string::npos)
        << described;
  }
  EXPECT_EQ(DescribeCurlFailure(CURLE_WRITE_ERROR, "Failure writing output"),
            "Failure writing output");
  // Slow transfers and local clock or CA problems are not blocks.
  const std::pair<int, const char*> not_blocked[] = {
      {CURLE_OPERATION_TIMEDOUT,
       "Operation too slow. Less than 1024 bytes/sec transferred the last 60 "
       "seconds"},
      {CURLE_PEER_FAILED_VERIFICATION,
       "SSL certificate problem: certificate is not yet valid"},
      {CURLE_PEER_FAILED_VERIFICATION,
       "SSL certificate problem: unable to get local issuer certificate"},
  };
  for (const auto& [code, message] : not_blocked) {
    EXPECT_EQ(DescribeCurlFailure(code, message), message);
  }
}

TEST(ZipArchiveTest, ExtractsSelectedPrefixInOneSequentialPass) {
  TemporaryDirectory temporary;
  const std::filesystem::path archive = temporary.root() / "fixture.zip";
  ASSERT_TRUE(CreateZip(archive));
  std::size_t files = 0;
  std::string error;
  const std::filesystem::path output = temporary.root() / "output";
  ASSERT_TRUE(
      ExtractZipPrefix(archive, "assets/", output, 1024, &files, &error))
      << error;
  EXPECT_EQ(files, 2);
  EXPECT_EQ(ReadFile(output / "content/first.txt"), "first");
  EXPECT_EQ(ReadFile(output / "nested/second.txt"), "second");
  EXPECT_FALSE(std::filesystem::exists(output / "ignored.txt"));
}

TEST(BackgroundUpdateProcessTest, RunsAtLowPriorityAndEndsWithItsParent) {
  ASSERT_EQ(prctl(PR_SET_CHILD_SUBREAPER, 1), 0);
  int report[2] = {-1, -1};
  ASSERT_EQ(pipe(report), 0);
  const pid_t parent = fork();
  ASSERT_GE(parent, 0);
  if (parent == 0) {
    int ready[2] = {-1, -1};
    if (pipe(ready) != 0) _exit(1);
    const pid_t self = getpid();
    if (fork() == 0) {
      const int entered = EnterBackgroundUpdateMode(self) ? 1 : 0;
      const int observed[3] = {entered, getpriority(PRIO_PROCESS, 0),
                               static_cast<int>(getpid())};
      (void)!write(report[1], observed, sizeof(observed));
      (void)!write(ready[1], "r", 1);
      pause();
      _exit(0);
    }
    char byte = 0;
    (void)!read(ready[0], &byte, 1);
    _exit(0);
  }
  close(report[1]);
  int observed[3] = {};
  ASSERT_EQ(read(report[0], observed, sizeof(observed)),
            static_cast<ssize_t>(sizeof(observed)));
  close(report[0]);
  int status = 0;
  ASSERT_EQ(waitpid(parent, &status, 0), parent);
  // The orphaned updater is reparented to this process, the subreaper.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  pid_t reaped = 0;
  while ((reaped = waitpid(observed[2], &status, WNOHANG)) == 0 &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (reaped == 0) {
    kill(observed[2], SIGKILL);
    waitpid(observed[2], nullptr, 0);
  }
  ASSERT_EQ(prctl(PR_SET_CHILD_SUBREAPER, 0), 0);
  EXPECT_EQ(observed[0], 1);
  EXPECT_EQ(observed[1], 19);
  ASSERT_EQ(reaped, observed[2]) << "the updater outlived its parent";
  ASSERT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGTERM);
}

TEST(BackgroundUpdateProcessTest, RefusesToRunWhenItsParentIsAlreadyGone) {
  const pid_t child = fork();
  ASSERT_GE(child, 0);
  // getpid() is never the caller's parent, as after a reparent.
  if (child == 0) _exit(EnterBackgroundUpdateMode(getpid()) ? 0 : 1);
  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  ASSERT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 1);
}

}  // namespace
}  // namespace nightcap::update
