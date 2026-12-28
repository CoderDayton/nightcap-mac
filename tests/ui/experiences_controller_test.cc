// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>

#include "bridge/experiences_controller.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui {
namespace {

class ExperiencesControllerTest : public testing::BridgeTest {
protected:
    std::unique_ptr<ExperiencesController> Open() {
        ExperiencesController::Places places;
        places.preferences = root() / "preferences.plist";
        places.thumbnails = root() / "thumbnails";
        return std::make_unique<ExperiencesController>(std::move(places), nullptr, false);
    }

    static void Answer(ExperiencesController& experiences, ExperiencesController::ReadSignedIn read) {
        experiences.set_fetch(std::move(read), [](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
            return std::string();
        });
        experiences.refresh();
    }

    static bool Settled(const ExperiencesController& experiences) {
        return WaitFor([&] { return !experiences.loading(); });
    }

    static Result<std::optional<std::string>> OneExperience(const std::string& url, const std::atomic<bool>&) {
        if (url.ends_with("canmanage"))
            return std::optional<std::string>(R"({"data":[{"id":7,"name":"Studio Club"}]})");
        if (url.contains("/groups/"))
            return std::optional<std::string>(R"({"data":[{"id":9,"rootPlaceId":90,"name":"Club Arena"}]})");
        return std::optional<std::string>(R"({"data":[{"id":2,"rootPlaceId":20,"name":"Glowseed Garden"}]})");
    }
};

TEST_F(ExperiencesControllerTest, TheLastListIsShownWhenRobloxCannotBeReached) {
    {
        const auto first = Open();
        Answer(*first, OneExperience);
        ASSERT_TRUE(Settled(*first));
        ASSERT_EQ(first->games()->count(), 2);
    }
    const auto next = Open();
    Answer(*next, [](const std::string&, const std::atomic<bool>&) -> Result<std::optional<std::string>> {
        return fail("offline");
    });
    ASSERT_TRUE(Settled(*next));
    EXPECT_EQ(next->games()->count(), 2);
    EXPECT_EQ(next->owners().size(), 3);
    EXPECT_EQ(next->error(), QStringLiteral("offline"));
}

TEST_F(ExperiencesControllerTest, EverythingIsListedUntilAnOwnerIsPicked) {
    const auto experiences = Open();
    Answer(*experiences, OneExperience);
    ASSERT_TRUE(Settled(*experiences));
    EXPECT_EQ(experiences->owner(), QStringLiteral("-1"));
    EXPECT_EQ(experiences->games()->count(), 2);
    // Only the group's card names its owner, and only while the list is mixed.
    const auto details = [&] {
        QStringList all;
        for (int row = 0; row < experiences->games()->count(); ++row)
            all << experiences->games()->value(row, QStringLiteral("detail")).toString();
        return all;
    };
    EXPECT_EQ(details().filter(QStringLiteral("Studio Club")).size(), 1);
    experiences->choose(QStringLiteral("7"));
    EXPECT_EQ(experiences->games()->count(), 1);
    EXPECT_TRUE(details().filter(QStringLiteral("Studio Club")).isEmpty());
    experiences->choose(QStringLiteral("0"));
    EXPECT_EQ(experiences->games()->count(), 1);
}

TEST_F(ExperiencesControllerTest, SigningOutForgetsTheKeptList) {
    {
        const auto first = Open();
        Answer(*first, OneExperience);
        ASSERT_TRUE(Settled(*first));
    }
    const std::filesystem::path kept = root() / "thumbnails" / "experiences.json";
    ASSERT_TRUE(std::filesystem::exists(kept));
    const auto next = Open();
    Answer(*next, [](const std::string&, const std::atomic<bool>&) -> Result<std::optional<std::string>> {
        return std::optional<std::string>();
    });
    ASSERT_TRUE(Settled(*next));
    EXPECT_TRUE(next->signedOut());
    EXPECT_EQ(next->games()->count(), 0);
    EXPECT_FALSE(std::filesystem::exists(kept));
}

}
}
