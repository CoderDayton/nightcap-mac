// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/file_transaction.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <string>

#include "support/scratch.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::ScratchDir;
using test_support::WriteFile;

std::map<std::string, std::string> Tree(const fs::path& root) {
    std::map<std::string, std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) files[fs::relative(entry.path(), root).string()] = ReadFile(entry.path());
    }
    return files;
}

class FileTransactionTest : public ::testing::Test {
protected:
    void SetUp() override {
        WriteFile(dir() / "a", "old a");
        WriteFile(dir() / "b", "old b");
        WriteFile(dir() / "source", "copied");
    }

    fs::path dir() const { return scratch_.path() / "files"; }
    fs::path journal() const { return scratch_.path() / "journal"; }

    FileTransaction Change() const {
        FileTransaction transaction(journal());
        transaction.Write(dir() / "a", "new a");
        transaction.Copy(dir() / "c", dir() / "source");
        transaction.Remove(dir() / "b");
        return transaction;
    }

    std::map<std::string, std::string> Old() const { return {{"a", "old a"}, {"b", "old b"}, {"source", "copied"}}; }
    std::map<std::string, std::string> New() const { return {{"a", "new a"}, {"c", "copied"}, {"source", "copied"}}; }

    ScratchDir scratch_;
};

TEST_F(FileTransactionTest, CommitsEveryChangeAndLeavesNoJournal) {
    ASSERT_EQ(Change().Commit().value(), CommitOutcome::kCommitted);
    EXPECT_EQ(Tree(dir()), New());
    EXPECT_FALSE(fs::exists(journal()));
}

TEST_F(FileTransactionTest, AKillAtAnyStepRecoversToTheOldOrTheNewStateWhole) {
    const CommitStep steps[] = {CommitStep::kJournalWritten, CommitStep::kStaged,    CommitStep::kMovedAside,
                                CommitStep::kCommitted,      CommitStep::kInstalled, CommitStep::kCleanedUp};
    for (const CommitStep step : steps) {
        for (std::size_t index = 0; index < 3; ++index) {
            SetUp();
            fs::remove(dir() / "c");
            bool fired = false;
            const auto result = Change().Commit({}, [&](CommitStep at, std::size_t i) {
                fired = fired || (at == step && i == index);
                return at == step && i == index;
            });
            if (!fired) continue;
            EXPECT_FALSE(result.has_value());
            const auto recovered = RecoverFileTransaction(journal());
            ASSERT_TRUE(recovered.has_value()) << recovered.error().message;
            const bool forward = step >= CommitStep::kCommitted;
            EXPECT_EQ(*recovered, step == CommitStep::kCleanedUp ? RecoveryOutcome::kNothingToDo
                                  : forward                      ? RecoveryOutcome::kRolledForward
                                                                 : RecoveryOutcome::kRolledBack);
            EXPECT_EQ(Tree(dir()), forward ? New() : Old()) << static_cast<int>(step) << " " << index;
            EXPECT_FALSE(fs::exists(journal()));
        }
    }
}

TEST_F(FileTransactionTest, ACancelBeforeTheCommitPointLeavesTheOldState) {
    std::stop_source stop;
    stop.request_stop();
    ASSERT_EQ(Change().Commit(stop.get_token()).value(), CommitOutcome::kCancelled);
    EXPECT_EQ(Tree(dir()), Old());
    EXPECT_FALSE(fs::exists(journal()));
}

TEST_F(FileTransactionTest, AFailedStageRollsBackAtOnce) {
    FileTransaction transaction(journal());
    transaction.Write(dir() / "a", "new a");
    transaction.Copy(dir() / "c", dir() / "missing");
    EXPECT_FALSE(transaction.Commit().has_value());
    EXPECT_EQ(Tree(dir()), Old());
    EXPECT_FALSE(fs::exists(journal()));
}

TEST_F(FileTransactionTest, ANextCommitFinishesAnInterruptedOneFirst) {
    (void)Change().Commit({}, [](CommitStep at, std::size_t) { return at == CommitStep::kCommitted; });
    FileTransaction next(journal());
    next.Write(dir() / "d", "d");
    ASSERT_TRUE(next.Commit().has_value());
    auto expected = New();
    expected["d"] = "d";
    EXPECT_EQ(Tree(dir()), expected);
}

TEST_F(FileTransactionTest, AJournalThatIsNotOneIsAnError) {
    WriteFile(journal(), "something else\n");
    EXPECT_FALSE(RecoverFileTransaction(journal()).has_value());
    EXPECT_EQ(RecoverFileTransaction(scratch_.path() / "none").value(), RecoveryOutcome::kNothingToDo);
}

TEST_F(FileTransactionTest, PathsWithTabsAndNewlinesSurviveTheJournal) {
    const fs::path odd = dir() / "odd\tname\n%";
    FileTransaction transaction(journal());
    transaction.Write(odd, "x");
    (void)transaction.Commit({}, [](CommitStep at, std::size_t) { return at == CommitStep::kCommitted; });
    ASSERT_TRUE(RecoverFileTransaction(journal()).has_value());
    EXPECT_EQ(ReadFile(odd), "x");
}

}
}
