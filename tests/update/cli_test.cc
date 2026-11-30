// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>

#include "update/test_support.h"

extern char** environ;

namespace nightcap::update {
namespace {

using testing::ClientVersion;
using testing::TempDir;

struct CommandResult {
  int code = -1;
  std::string out;
  std::string err;
};

class CliTest : public ::testing::Test {
 protected:
  void SetUp() override {
#ifndef NIGHTCAP_UPDATER_BINARY
    GTEST_SKIP() << "nightcap-updater is not built";
#endif
    for (const char* name : {"config", "data", "cache", "state"}) std::filesystem::create_directories(dir_ / name);
    testing::WriteCatalog(dir_ / "catalog.json", {{"0.746.0.1", ClientVersion('a'), std::string(32, 'a')}});
  }

  CommandResult Run(const std::vector<std::string>& args, const std::vector<std::string>& extra = {}) {
    int out_pipe[2];
    int err_pipe[2];
    EXPECT_EQ(pipe(out_pipe), 0);
    EXPECT_EQ(pipe(err_pipe), 0);
    std::vector<std::string> env = {"NIGHTCAP_CONFIG_ROOT=" + (dir_ / "config").string(),
                                    "NIGHTCAP_DATA_ROOT=" + (dir_ / "data").string(),
                                    "NIGHTCAP_CACHE_ROOT=" + (dir_ / "cache").string(),
                                    "NIGHTCAP_STATE_ROOT=" + (dir_ / "state").string(),
                                    "NIGHTCAP_UPDATE_COMPATIBILITY_PATH=" + (dir_ / "catalog.json").string(),
                                    "NIGHTCAP_SYSTEM_ROOT=" + (dir_ / "system").string(),
                                    "NIGHTCAP_UPDATE_CANARY_BIN=" + (dir_ / "nightcap").string(),
                                    "HOME=" + dir_.path().string(),
                                    "PATH=/usr/bin:/bin"};
    env.insert(env.end(), extra.begin(), extra.end());
    std::vector<char*> envp;
    for (std::string& entry : env) envp.push_back(entry.data());
    envp.push_back(nullptr);
    std::vector<std::string> argv_storage = {"nightcap-updater"};
    argv_storage.insert(argv_storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& entry : argv_storage) argv.push_back(entry.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    posix_spawn_file_actions_addclose(&actions, err_pipe[0]);
    pid_t child = -1;
#ifdef NIGHTCAP_UPDATER_BINARY
    EXPECT_EQ(posix_spawn(&child, NIGHTCAP_UPDATER_BINARY, &actions, nullptr, argv.data(), envp.data()), 0);
#endif
    posix_spawn_file_actions_destroy(&actions);
    close(out_pipe[1]);
    close(err_pipe[1]);
    CommandResult result;
    const auto drain = [](int fd, std::string* into) {
      char buffer[4096];
      ssize_t count;
      while ((count = read(fd, buffer, sizeof(buffer))) > 0) into->append(buffer, static_cast<std::size_t>(count));
      close(fd);
    };
    drain(out_pipe[0], &result.out);
    drain(err_pipe[0], &result.err);
    int status = 0;
    waitpid(child, &status, 0);
    result.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return result;
  }

  TempDir dir_;
};

TEST_F(CliTest, UsageErrorsExitTwoAndPrintUsage) {
  for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
           {}, {"bogus"}, {"update", "--bogus"}, {"status", "extra"}, {"prepare-client", "only-one"},
           {"status", "--product", "roblox"}, {"rollback", "--product", "nightcap"},
           {"update", "--product", "bogus"}, {"check-latest", "--product", "nightcap", "--bogus"}}) {
    const CommandResult result = Run(args);
    EXPECT_EQ(result.code, 2) << (args.empty() ? "" : args[0]);
    EXPECT_NE(result.err.find("usage: nightcap-updater"), std::string::npos) << result.err;
    EXPECT_NE(result.err.find("[native-updater] "), std::string::npos);
  }
  const CommandResult option = Run({"update", "--bogus"});
  EXPECT_NE(option.err.find("[native-updater] unknown option: --bogus"), std::string::npos);
}

TEST_F(CliTest, ForceRunLatestIsRemoved) {
  const CommandResult result = Run({"update", "--force-run-latest"});
  EXPECT_EQ(result.code, 2);
  EXPECT_EQ(result.err, "[native-updater] --force-run-latest is no longer supported\n");
}

TEST_F(CliTest, StatusOnEmptyStoreIsNulls) {
  const CommandResult result = Run({"status"});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, "{\n  \"current\": null,\n  \"previous_good\": null,\n  \"updates\": null\n}\n");
}

TEST_F(CliTest, VerifyCurrentAndRollbackFailOnEmptyStore) {
  const CommandResult verify = Run({"verify-current"});
  EXPECT_EQ(verify.code, 1);
  EXPECT_NE(verify.err.find("[native-updater] "), std::string::npos);
  const CommandResult rollback = Run({"rollback"});
  EXPECT_EQ(rollback.code, 1);
  EXPECT_NE(rollback.err.find("no previous-good payload"), std::string::npos);
}

TEST_F(CliTest, PrepareClientRefusesUnlistedVersions) {
  const CommandResult result = Run({"prepare-client", (dir_ / "out").string(), (dir_ / "x.zip").string(),
                                    ClientVersion('f')});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("the client version is not exact-supported"), std::string::npos) << result.err;
}

TEST_F(CliTest, UpdateWithoutNetworkReportsTheInstalledBuild) {
  const auto built = testing::BuildPayload(dir_ / "data", "0.746.0.1", 'a', std::string(32, 'a'));
  testing::WriteText(dir_ / "data" / "current.json", DumpJson(testing::ManifestFor(built.metadata, "", 5)));
  const CommandResult result = Run({"update", "--no-latest-check"});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, built.metadata.payload_id() + "\n");
  EXPECT_NE(result.err.find("[native-updater] Roblox 0.746.0.1 is installed"), std::string::npos) << result.err;
  const CommandResult verify = Run({"verify-current"});
  EXPECT_EQ(verify.code, 0) << verify.err;
  EXPECT_EQ(verify.out, built.metadata.payload_id() + "\n");
  const CommandResult status = Run({"status"});
  EXPECT_EQ(status.code, 0);
  EXPECT_NE(status.out.find("\"phase\": \"current\""), std::string::npos) << status.out;
}

TEST_F(CliTest, DownloadOnlyExitsWhenTheParentIsGone) {
  const pid_t dead = fork();
  if (dead == 0) _exit(0);
  int status = 0;
  waitpid(dead, &status, 0);
  const CommandResult result = Run({"update", "--download-only"}, {"NIGHTCAP_UPDATE_PARENT_PID=" + std::to_string(dead)});
  EXPECT_EQ(result.code, 0);
  EXPECT_TRUE(result.err.empty()) << result.err;
  EXPECT_FALSE(std::filesystem::exists(dir_ / "data" / "update.json"));
}

}  // namespace
}  // namespace nightcap::update
