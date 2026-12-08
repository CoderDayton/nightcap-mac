// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/update_validator.h"

#include "settings/editor_fixture.h"

namespace nightcap::settings::testing {
namespace {

TEST_F(EditorTest, TheUpdaterRefusesAnUpdatesValueItCannotRead) {
    Open("version: 1\n", {UpdatesValidator()});
    const std::string before = Disk();
    const Result<ChangeSet> refused = editor().Set("updates.automatic", std::string("sometimes"));
    ASSERT_FALSE(refused.has_value());
    EXPECT_EQ(refused.error().message, "updates.automatic must be true or false");
    EXPECT_EQ(Disk(), before);
    Put("updates.automatic", false);
    EXPECT_TRUE(editor().IsChanged("updates.automatic"));
}

}
}
