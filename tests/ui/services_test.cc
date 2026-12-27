// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "bridge/value_convert.h"
#include "nightcap/runtime/text_file.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

class ServicesBridgeTest : public BridgeTest {};

class MapEnvironment : public runtime::Environment {
public:
    explicit MapEnvironment(std::map<std::string, std::string, std::less<>> values) : values_(std::move(values)) {}
    std::optional<std::string> Get(std::string_view name) const override {
        const auto found = values_.find(name);
        return found == values_.end() ? std::nullopt : std::optional(found->second);
    }

private:
    std::map<std::string, std::string, std::less<>> values_;
};

void WriteProgram(const std::filesystem::path& path, std::string_view text) {
    WriteFile(path, text);
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
}

TEST_F(ServicesBridgeTest, TheStudioMcpCommandFollowsHowNightcapIsInstalled) {
    const std::string bin = (root() / "tools").string();
    const std::filesystem::path program = root() / "opt" / "nightcap";
    const auto command = [&](std::map<std::string, std::string, std::less<>> values) {
        return StudioMcpSetup::Find(MapEnvironment(std::move(values)), program).command.join(u' ');
    };
    EXPECT_EQ(command({{"PATH", bin}}), ToQString(program.string()) + " --studio-mcp");
    WriteProgram(root() / "tools" / "nightcap", "#!/bin/sh\n");
    EXPECT_EQ(command({{"PATH", bin}}), "nightcap --studio-mcp");
    const std::string appimage = (root() / "Night cap.AppImage").string();
    WriteFile(appimage, "");
    EXPECT_EQ(command({{"PATH", bin}, {"APPIMAGE", appimage}}), ToQString(appimage) + " --studio-mcp");
    EXPECT_EQ(command({{"PATH", bin}, {"FLATPAK_ID", "io.example.app"}}), "flatpak run io.example.app --studio-mcp");
    EXPECT_TRUE(StudioMcpSetup::Find(MapEnvironment({{"PATH", bin}}), program).tools.isEmpty());
}

// A desktop session's PATH lacks the folders that only a shell adds.
TEST_F(ServicesBridgeTest, AiToolsAreFoundInTheUsersOwnInstallFolders) {
    const std::filesystem::path home = root() / "someone";
    WriteProgram(home / ".local" / "bin" / "nightcap", "#!/bin/sh\n");
    WriteProgram(home / ".bun" / "bin" / "codex", "#!/bin/sh\n");
    const StudioMcpSetup setup = StudioMcpSetup::Find(
        MapEnvironment({{"HOME", home.string()}, {"PATH", (root() / "empty").string()}}), root() / "opt" / "nightcap");
    EXPECT_EQ(setup.command.join(u' '), "nightcap --studio-mcp");
    ASSERT_EQ(setup.tools.size(), 1);
    EXPECT_EQ(setup.tools.first().name, "Codex");
    EXPECT_TRUE(setup.path.contains(ToQString((home / ".bun" / "bin").string())));
}

TEST_F(ServicesBridgeTest, StudioIsAddedToAnAiToolWithItsOwnCommand) {
    StudioMcpController* mcp = Start().studioMcp();
    EXPECT_EQ(mcp->tools(), (QStringList{"Claude Code", "Codex"}));
    const std::filesystem::path said = root() / "said";
    const std::filesystem::path tools = root() / "home" / ".local" / "bin";
    const std::string record = "#!/bin/sh\necho \"$@\" >> '" + said.string() + "'\n";
    WriteProgram(tools / "claude", record + "echo '{\"mcpServers\":{\"robloxstudio\":{}}}' > '" +
                                       (root() / "home" / ".claude.json").string() + "'\n");
    WriteProgram(tools / "codex", "#!/bin/sh\necho no room >&2\nexit 1\n");
    mcp->add("Claude Code");
    EXPECT_EQ(mcp->busy(), "Claude Code");
    ASSERT_TRUE(WaitFor([&] { return mcp->busy().isEmpty(); }));
    EXPECT_EQ(runtime::ReadTextFile(said, false).text, "mcp add --scope user robloxstudio -- nightcap --studio-mcp\n");
    EXPECT_EQ(mcp->added(), QStringList{"Claude Code"});
    EXPECT_EQ(mcp->touched(), QStringList{"Claude Code"});
    mcp->add("Codex");
    ASSERT_TRUE(WaitFor([&] { return mcp->busy().isEmpty(); }));
    EXPECT_EQ(mcp->error(), "no room");
    EXPECT_EQ(mcp->added(), QStringList{"Claude Code"});
    EXPECT_EQ(mcp->json(),
              "{\n"
              "  \"mcpServers\": {\n"
              "    \"robloxstudio\": {\n"
              "      \"command\": \"nightcap\",\n"
              "      \"args\": [\"--studio-mcp\"]\n"
              "    }\n"
              "  }\n"
              "}");
}

TEST_F(ServicesBridgeTest, AiToolsAlreadyConnectedAreSeenAndCanBeRemoved) {
    StudioMcpController* mcp = Start().studioMcp();
    const std::filesystem::path home = root() / "home";
    const std::filesystem::path said = root() / "said";
    // One project's own entry is not the one for all projects.
    WriteFile(home / ".claude.json", R"({"projects": {"/a": {"mcpServers": {"robloxstudio": {}}}}})");
    mcp->refresh();
    EXPECT_EQ(mcp->added(), QStringList{});

    WriteFile(home / ".claude.json", R"({"mcpServers": {"robloxstudio": {"command": "x"}}})");
    WriteFile(home / ".codex" / "config.toml", "[mcp_servers.robloxstudio]\ncommand = \"x\"\n");
    mcp->refresh();
    EXPECT_EQ(mcp->added(), (QStringList{"Claude Code", "Codex"}));

    const std::string record = "#!/bin/sh\necho \"$@\" >> '" + said.string() + "'\n";
    WriteProgram(home / ".local" / "bin" / "claude", record);
    WriteProgram(home / ".local" / "bin" / "codex", record);
    mcp->remove("Claude Code");
    ASSERT_TRUE(WaitFor([&] { return mcp->busy().isEmpty(); }));
    mcp->remove("Codex");
    ASSERT_TRUE(WaitFor([&] { return mcp->busy().isEmpty(); }));
    EXPECT_EQ(runtime::ReadTextFile(said, false).text,
              "mcp remove --scope user robloxstudio\nmcp remove robloxstudio\n");
}

TEST_F(ServicesBridgeTest, RecordListsUpdateRowsInPlaceWhenTheKeysMatch) {
    RecordList list({"key", "value"});
    list.Replace({{QStringLiteral("a"), 1}, {QStringLiteral("b"), 2}});
    QSignalSpy rows(&list, &QAbstractItemModel::dataChanged);
    QSignalSpy resets(&list, &QAbstractItemModel::modelReset);
    list.Sync({{QStringLiteral("a"), 1}, {QStringLiteral("b"), 3}}, "key");
    ASSERT_EQ(rows.count(), 1);
    EXPECT_EQ(rows.at(0).at(0).toModelIndex().row(), 1);
    EXPECT_EQ(resets.count(), 0);
    EXPECT_EQ(list.value(1, QStringLiteral("value")).toInt(), 3);
    list.Sync({{QStringLiteral("b"), 3}}, "key");
    EXPECT_EQ(resets.count(), 1);
    EXPECT_EQ(list.count(), 1);
    EXPECT_EQ(list.Find("key", QStringLiteral("b")), 0);
    EXPECT_EQ(list.Find("key", QStringLiteral("a")), -1);
}

// KWin's blur effect can be turned on or off while the launcher runs; coming back to the window notices.
TEST_F(ServicesBridgeTest, TheDesktopBlurSwitchFollowsKWinWhenTheWindowComesBack) {
    Backend& backend = Start();
    bool available = false;
    backend.set_blur_check([&available] { return available; });
    backend.activate();
    EXPECT_FALSE(backend.desktopBlur());
    QSignalSpy changed(&backend, &Backend::desktopBlurChanged);
    available = true;
    backend.activate();
    EXPECT_TRUE(backend.desktopBlur());
    EXPECT_EQ(changed.count(), 1);
    backend.activate();
    EXPECT_EQ(changed.count(), 1);
}

TEST_F(ServicesBridgeTest, ThePagesFollowTheLayoutAndEveryRowHoldsItsSettings) {
    Backend& backend = Start();
    RecordList* pages = backend.pages();
    ASSERT_EQ(pages->count(), 9);
    EXPECT_EQ(pages->value(0, QStringLiteral("title")).toString(), QStringLiteral("Game"));
    EXPECT_EQ(pages->value(0, QStringLiteral("heading")).toString(), QStringLiteral("Play"));
    const int flags = pages->Find("pageId", QStringLiteral("fflags"));
    ASSERT_GE(flags, 0);
    EXPECT_EQ(pages->value(flags, QStringLiteral("kind")).toString(), QStringLiteral("flags"));
    auto* game = pages->value(0, QStringLiteral("cards")).value<RecordList*>();
    EXPECT_EQ(game->value(0, QStringLiteral("heading")).toString(), QStringLiteral("Display"));
    EXPECT_EQ(game->value(1, QStringLiteral("heading")).toString(), QString());
    EXPECT_EQ(game->value(2, QStringLiteral("heading")).toString(), QStringLiteral("Controls"));
    auto* graphics =
        pages->value(pages->Find("pageId", QStringLiteral("graphics")), QStringLiteral("cards")).value<RecordList*>();
    ASSERT_NE(graphics, nullptr);
    EXPECT_EQ(graphics->value(1, QStringLiteral("heading")).toString(), QStringLiteral("Image quality"));
    EXPECT_EQ(graphics->value(2, QStringLiteral("heading")).toString(), QString());
    const int drawn = pages->Find("pageId", QStringLiteral("graphics"));
    EXPECT_EQ(pages->value(drawn, QStringLiteral("studioSection")).toString(), QStringLiteral("Create"));
    auto* studio = pages->value(drawn, QStringLiteral("studioCards")).value<RecordList*>();
    ASSERT_NE(studio, nullptr);
    ASSERT_EQ(studio->count(), 2);
    EXPECT_EQ(studio->value(0, QStringLiteral("cardId")).toString(), QStringLiteral("frame_rate"));
    EXPECT_EQ(studio->value(1, QStringLiteral("cardId")).toString(), QStringLiteral("performance"));
    EXPECT_EQ(studio->value(1, QStringLiteral("heading")).toString(), QStringLiteral("Performance"));
    auto* frames = studio->value(0, QStringLiteral("rows")).value<RecordList*>();
    EXPECT_EQ(frames->value(0, QStringLiteral("keys")).toStringList(), QStringList{QStringLiteral("graphics.vsync")});
    EXPECT_EQ(frames->value(2, QStringLiteral("keys")).toStringList(),
              QStringList{QStringLiteral("studio.frame_rate_limit")});
    int rows_seen = 0;
    for (int page = 0; page < pages->count(); ++page) {
        auto* cards = pages->value(page, QStringLiteral("cards")).value<RecordList*>();
        ASSERT_NE(cards, nullptr);
        for (int card = 0; card < cards->count(); ++card) {
            auto* rows = cards->value(card, QStringLiteral("rows")).value<RecordList*>();
            ASSERT_NE(rows, nullptr);
            for (int row = 0; row < rows->count(); ++row) {
                ++rows_seen;
                EXPECT_FALSE(rows->value(row, QStringLiteral("label")).toString().isEmpty());
                EXPECT_FALSE(rows->value(row, QStringLiteral("items")).value<QList<QObject*>>().isEmpty());
            }
        }
    }
    EXPECT_GT(rows_seen, 30);
}

TEST_F(ServicesBridgeTest, SearchFindsSettingsAndFlagsAndSaysWhereTheyLive) {
    Backend& backend = Start();
    SearchIndex* search = backend.search();
    search->setQuery(QStringLiteral("vsync"));
    ASSERT_GT(search->results()->count(), 0);
    EXPECT_EQ(search->results()->value(0, QStringLiteral("key")).toString(), QStringLiteral("graphics.vsync"));
    EXPECT_EQ(search->results()->value(0, QStringLiteral("page")).toInt(),
              backend.pages()->Find("pageId", QStringLiteral("graphics")));
    EXPECT_FALSE(search->results()->value(0, QStringLiteral("card")).toString().isEmpty());
    search->setQuery(QStringLiteral("FIntDebugForceMSAASamples"));
    ASSERT_EQ(search->results()->count(), 1);
    EXPECT_EQ(search->total(), 1);
    EXPECT_EQ(search->results()->value(0, QStringLiteral("page")).toInt(),
              backend.pages()->Find("pageId", QStringLiteral("fflags")));
    search->setQuery(QStringLiteral("e"));
    EXPECT_EQ(search->results()->count(), SearchIndex::kMaximumResults);
    EXPECT_GT(search->total(), SearchIndex::kMaximumResults) << "the total counts past the cut";
    search->setQuery(QStringLiteral("proxy password"));
    EXPECT_GT(search->results()->count(), 0);
    search->setQuery(QStringLiteral("   "));
    EXPECT_EQ(search->results()->count(), 0);
    search->setQuery(QStringLiteral("a"));
    EXPECT_LE(search->results()->count(), SearchIndex::kMaximumResults);
}

TEST_F(ServicesBridgeTest, SearchShowsOnlyWhatTheSideReads) {
    Backend& backend = Start();
    SearchIndex* search = backend.search();
    search->setQuery(QStringLiteral("bloom"));
    EXPECT_GT(search->results()->count(), 0);
    search->setStudio(true);
    EXPECT_EQ(search->results()->count(), 0);
    search->setQuery(QStringLiteral("frame rate limit"));
    QStringList keys;
    for (int row = 0; row < search->results()->count(); ++row)
        keys.append(search->results()->value(row, QStringLiteral("key")).toString());
    EXPECT_TRUE(keys.contains(QStringLiteral("studio.frame_rate_limit")));
    EXPECT_FALSE(keys.contains(QStringLiteral("graphics.frame_rate_limit")));
}

TEST_F(ServicesBridgeTest, SearchKeepsToThePagesItIsGiven) {
    Backend& backend = Start();
    SearchIndex* search = backend.search();
    search->setQuery(QStringLiteral("vsync"));
    ASSERT_GT(search->results()->count(), 0);
    const int system = backend.pages()->Find("pageId", QStringLiteral("system"));
    search->setPages({system});
    EXPECT_EQ(search->results()->count(), 0) << "the query runs again for the new pages";
    search->setQuery(QStringLiteral("disturb"));
    ASSERT_GT(search->results()->count(), 0);
    for (int row = 0; row < search->results()->count(); ++row)
        EXPECT_EQ(search->results()->value(row, QStringLiteral("page")).toInt(), system);
    search->setPages({});
    search->setQuery(QStringLiteral("vsync"));
    EXPECT_GT(search->results()->count(), 0);
}

TEST_F(ServicesBridgeTest, APickedCursorShowsUpAndResetGoesBackToRoblox) {
    std::string png("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\0\x20\0\0\0\x20\x08\x06\0\0\0", 29);
    WriteFile(root() / "picked" / "arrow.png",
              png + std::string(32, '\0') + std::string("\0\0\0\0IEND\xae\x42\x60\x82", 12));
    ReplacementsController* replacements = Start().replacements();
    const auto arrow = [&] { return replacements->cursors().front().toMap(); };
    replacements->load();
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy(); }));
    EXPECT_EQ(replacements->cursors().size(), 3);
    EXPECT_EQ(replacements->sounds().size(), 8);
    EXPECT_FALSE(arrow()["custom"].toBool());

    replacements->choose(QStringLiteral("arrow"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy(); }));
    EXPECT_TRUE(replacements->error().isEmpty()) << replacements->error().toStdString();
    EXPECT_TRUE(arrow()["custom"].toBool());
    EXPECT_EQ(arrow()["name"].toString(), QStringLiteral("arrow.png"));

    replacements->choose(QStringLiteral("jump"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy(); }));
    EXPECT_EQ(replacements->error(), QStringLiteral("arrow.png is not an OGG, MP3 or WAV sound."));

    replacements->reset(QStringLiteral("arrow"));
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy(); }));
    EXPECT_FALSE(arrow()["custom"].toBool());

    replacements->load();
    replacements->choose(QStringLiteral("arrow"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy() && arrow()["custom"].toBool(); }));

    // A refusal stays on the card while a pick queued behind it runs.
    replacements->choose(QStringLiteral("jump"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    replacements->choose(QStringLiteral("text"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    ASSERT_TRUE(
        WaitFor([&] { return !replacements->busy() && replacements->cursors()[2].toMap()["custom"].toBool(); }));
    EXPECT_EQ(replacements->error(), QStringLiteral("arrow.png is not an OGG, MP3 or WAV sound."));
}

TEST_F(ServicesBridgeTest, ResetAllSoundsLeavesTheCursorsAlone) {
    std::string png("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\0\x20\0\0\0\x20\x08\x06\0\0\0", 29);
    WriteFile(root() / "picked" / "arrow.png",
              png + std::string(32, '\0') + std::string("\0\0\0\0IEND\xae\x42\x60\x82", 12));
    WriteFile(root() / "picked" / "beep.wav", std::string("RIFF\0\0\0\0WAVEfmt ", 16) + std::string(64, '\0'));
    ReplacementsController* replacements = Start().replacements();
    const auto picked = [](const QVariantList& list) {
        return std::count_if(list.begin(), list.end(),
                             [](const QVariant& each) { return each.toMap()["custom"].toBool(); });
    };
    const QUrl beep = QUrl::fromLocalFile(ToQString(root() / "picked" / "beep.wav"));
    replacements->choose(QStringLiteral("arrow"), QUrl::fromLocalFile(ToQString(root() / "picked" / "arrow.png")));
    replacements->choose(QStringLiteral("death"), beep);
    replacements->choose(QStringLiteral("jump"), beep);
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy() && picked(replacements->sounds()) == 2; }));

    replacements->resetAll(QStringLiteral("sound"));
    ASSERT_TRUE(WaitFor([&] { return !replacements->busy(); }));
    EXPECT_TRUE(replacements->error().isEmpty()) << replacements->error().toStdString();
    EXPECT_EQ(picked(replacements->sounds()), 0);
    EXPECT_EQ(picked(replacements->cursors()), 1);
}

TEST_F(ServicesBridgeTest, TheCacheIsMeasuredAndClearedOffTheGuiThread) {
    WriteFile(root() / "roblox" / "rbx-storage" / "a", std::string(2048, 'x'));
    StorageController* storage = Start().storage();
    EXPECT_FALSE(storage->canClear());
    storage->measure();
    ASSERT_TRUE(WaitFor([&] { return storage->canClear(); }));
    EXPECT_TRUE(storage->usage().startsWith(QStringLiteral("Using ")));
    storage->clear();
    EXPECT_TRUE(storage->busy());
    ASSERT_TRUE(WaitFor([&] { return !storage->busy(); }));
    EXPECT_TRUE(storage->message().startsWith(QStringLiteral("Cleared ")));
    EXPECT_EQ(storage->usage(), QStringLiteral("Nothing to clear"));
    EXPECT_FALSE(storage->canClear());
}

TEST_F(ServicesBridgeTest, AFileThatIsNotAFontIsRefusedAndTheFontIsUnchanged) {
    WriteFile(root() / "not-a-font.ttf", "hello");
    FontController* font = Start().font();
    font->load();
    ASSERT_TRUE(WaitFor([&] { return !font->busy(); }));
    EXPECT_FALSE(font->installed());
    EXPECT_EQ(font->family(), QStringLiteral("Roblox's fonts"));
    font->choose(QUrl::fromLocalFile(QString::fromStdString((root() / "not-a-font.ttf").string())));
    ASSERT_TRUE(WaitFor([&] { return !font->busy(); }));
    EXPECT_EQ(font->error(), QStringLiteral("not-a-font.ttf is not a font Nightcap can read."));
    EXPECT_FALSE(font->installed());
}

TEST_F(ServicesBridgeTest, TheRecentLogIsCutToItsLastLinesAndCopied) {
    EXPECT_EQ(AppInfo::LastLines(QStringLiteral("a\nb\nc\n"), 2), QStringLiteral("b\nc\n"));
    EXPECT_EQ(AppInfo::LastLines(QStringLiteral("a\nb\nc"), 2), QStringLiteral("b\nc"));
    EXPECT_EQ(AppInfo::LastLines(QStringLiteral("a\nb"), 5), QStringLiteral("a\nb"));
    EXPECT_EQ(AppInfo::LastLines(QString(), 5), QString());
    AppInfo* app = Start().app();
    EXPECT_TRUE(app->version().startsWith(QStringLiteral("Nightcap ")));
    app->copyVersion();
    EXPECT_EQ(QGuiApplication::clipboard()->text(), app->version());
    app->openLogFolder();
    ASSERT_EQ(opened_.size(), 1U);
    EXPECT_TRUE(std::filesystem::is_directory(root() / "state" / "logs"));
}

TEST_F(ServicesBridgeTest, NothingRunningMeansNoRestartButtonAndChangesAreCounted) {
    Backend& backend = Start();
    RestartController* restart = backend.restart();
    EXPECT_FALSE(restart->visible());
    restart->probe();
    ASSERT_TRUE(backend.config()->item(QStringLiteral("graphics.vsync"))->choose(QStringLiteral("off")));
    ASSERT_TRUE(WaitFor([&] { return !backend.worker()->busy(); }));
    EXPECT_FALSE(restart->canRestart());
    EXPECT_EQ(restart->state(), settings::RunningState::kNotRunning);
}

}
}
