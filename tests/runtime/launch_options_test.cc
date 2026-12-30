// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/launch_options.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace nightcap::runtime {
namespace {

using Words = std::vector<std::string>;

TEST(LaunchOptionsTest, SplitsLikeAShellWithoutExpanding) {
    EXPECT_EQ(*SplitCommandLine("  gamescope  -f -- "), (Words{"gamescope", "-f", "--"}));
    EXPECT_EQ(*SplitCommandLine(R"(env 'A B'="c d" e\ f "x\"y" '$HOME')"),
              (Words{"env", "A B=c d", "e f", "x\"y", "$HOME"}));
    EXPECT_EQ(*SplitCommandLine(R"(a "" b)"), (Words{"a", "", "b"}));
    EXPECT_TRUE(SplitCommandLine("").value().empty());
}

TEST(LaunchOptionsTest, RefusesUnclosedQuotesAndATrailingBackslash) {
    EXPECT_FALSE(SplitCommandLine("gamescope 'oops"));
    EXPECT_FALSE(SplitCommandLine("gamescope \"oops"));
    EXPECT_FALSE(SplitCommandLine("gamescope \\"));
}

TEST(LaunchOptionsTest, JoinedWordsSplitBackToTheSameWords) {
    const Words words{"gamescope", "-W", "1920", "it's", "a b", "", "%command%", "--x=1"};
    EXPECT_EQ(JoinCommandLine(words), "gamescope -W 1920 'it'\\''s' 'a b' '' %command% --x=1");
    EXPECT_EQ(*SplitCommandLine(JoinCommandLine(words)), words);
}

TEST(LaunchOptionsTest, TheCommandGoesAtThePlaceholderOrLast) {
    const Words command{"/opt/nightcap", "--play"};
    EXPECT_EQ(WrapCommand(Words{"gamemoderun", "gamescope", "-f", "--"}, command),
              (Words{"gamemoderun", "gamescope", "-f", "--", "/opt/nightcap", "--play"}));
    EXPECT_EQ(WrapCommand(Words{"strace", "-f", "%command%", "-o", "log"}, command),
              (Words{"strace", "-f", "/opt/nightcap", "--play", "-o", "log"}));
    EXPECT_EQ(WrapCommand(Words{"%command%"}, command), command);
}

TEST(LaunchOptionsTest, VariablesKeepSwitchedOffLinesAndReportBadOnes) {
    std::vector<std::string> problems;
    const std::vector<LaunchVariable> variables = ParseLaunchVariables(
        "DXVK_HUD=fps\n#MESA_NO_ERROR=1\n\n  bad line\n1X=2\nEMPTY=\nA=b=c\r\n# a note", &problems);
    EXPECT_EQ(variables,
              (std::vector<LaunchVariable>{
                  {"DXVK_HUD", "fps", true}, {"MESA_NO_ERROR", "1", false}, {"EMPTY", "", true}, {"A", "b=c", true}}));
    EXPECT_EQ(problems, (std::vector<std::string>{"line 4 is not NAME=value", "line 5 is not NAME=value"}));
}

TEST(LaunchOptionsTest, FormattedVariablesParseBackUnchanged) {
    const std::vector<LaunchVariable> variables{{"A", "1", true}, {"B", "x y", false}, {"C", "", true}};
    EXPECT_EQ(FormatLaunchVariables(variables), "A=1\n#B=x y\nC=");
    EXPECT_EQ(ParseLaunchVariables(FormatLaunchVariables(variables)), variables);
}

TEST(LaunchOptionsTest, EditingOneVariableKeepsCommentsAndOtherLines) {
    const std::string text = "# AMD only\nRADV_PERFTEST=gpl\n\n  MESA=1\n";
    EXPECT_EQ(EditLaunchVariables(text, 0, LaunchVariable{"RADV_PERFTEST", "gpl", false}),
              "# AMD only\n#RADV_PERFTEST=gpl\n\n  MESA=1\n");
    EXPECT_EQ(EditLaunchVariables(text, 1, std::nullopt), "# AMD only\nRADV_PERFTEST=gpl\n\n");
    EXPECT_EQ(EditLaunchVariables(text, -1, LaunchVariable{"MESA", "2"}), "# AMD only\nRADV_PERFTEST=gpl\n\nMESA=2\n");
    EXPECT_EQ(EditLaunchVariables(text, -1, LaunchVariable{"NEW", "x"}),
              "# AMD only\nRADV_PERFTEST=gpl\n\n  MESA=1\nNEW=x");
    EXPECT_EQ(EditLaunchVariables("", -1, LaunchVariable{"NEW", "x"}), "NEW=x");
}

TEST(LaunchOptionsTest, NamesNightcapAndTheSessionSetAreManaged) {
    EXPECT_TRUE(IsManagedVariable("NIGHTCAP_METAL"));
    EXPECT_TRUE(IsManagedVariable("WAYLAND_DISPLAY"));
    EXPECT_TRUE(IsManagedVariable("SDL_VIDEODRIVER"));
    EXPECT_FALSE(IsManagedVariable("MESA_SHADER_CACHE_MAX_SIZE"));
    EXPECT_TRUE(IsVariableName("_A1"));
    EXPECT_FALSE(IsVariableName("1A"));
    EXPECT_FALSE(IsVariableName("A-B"));
}

TEST(LaunchOptionsTest, FindsProgramsOnThePath) {
    EXPECT_EQ(FindProgram("sh", "/nonexistent::/bin"), "/bin/sh");
    EXPECT_EQ(FindProgram("/bin/sh", ""), "/bin/sh");
    EXPECT_EQ(FindProgram("no-such-program-here", "/bin:/usr/bin"), "");
    EXPECT_EQ(FindProgram("/etc/hostname", ""), "");
}

TEST(LaunchOptionsTest, ProgramsGoBeforeTheCommandAndComeOutAlone) {
    const Words wrapper{"gamescope", "-f", "--", "%command%", "--x"};
    EXPECT_FALSE(HasProgram(wrapper, "gamemoderun"));
    const Words added = WithProgram(wrapper, "gamemoderun", true);
    EXPECT_EQ(added, (Words{"gamescope", "-f", "--", "gamemoderun", "%command%", "--x"}));
    EXPECT_TRUE(HasProgram(added, "gamemoderun"));
    EXPECT_EQ(WithProgram(added, "gamemoderun", false), wrapper);
    EXPECT_EQ(WithProgram(Words{"/usr/bin/prime-run"}, "prime-run", false), Words{});
    // gamescope's own option values aren't programs.
    EXPECT_FALSE(HasProgram(Words{"gamescope", "-S", "prime-run", "--"}, "prime-run"));
}

TEST(LaunchOptionsTest, GamescopeOptionsReadAndRewriteKeepingTheRest) {
    const Words wrapper{
        "gamemoderun", "/usr/bin/gamescope", "-w", "1280", "--nested-height=960", "-r", "144", "-f", "--", "mangohud"};
    const std::optional<GamescopeOptions> read = ReadGamescope(wrapper);
    ASSERT_TRUE(read);
    GamescopeOptions expected;
    expected.width = 1280;
    expected.height = 960;
    expected.fullscreen = true;
    EXPECT_EQ(*read, expected);

    GamescopeOptions stretched = *read;
    stretched.output_width = 1920;
    stretched.output_height = 1080;
    stretched.scaler = "stretch";
    EXPECT_EQ(WithGamescope(wrapper, stretched),
              (Words{
                  "gamemoderun", "/usr/bin/gamescope", "-w", "1280", "-h", "960", "-W", "1920", "-H", "1080", "-S",
                  "stretch", "-f", "-r", "144", "--", "mangohud"}));
    EXPECT_EQ(WithGamescope(wrapper, std::nullopt), (Words{"gamemoderun", "mangohud"}));
}

TEST(LaunchOptionsTest, NewGamescopeGoesBeforeTheCommand) {
    EXPECT_FALSE(ReadGamescope(Words{"gamemoderun"}));
    GamescopeOptions fullscreen;
    fullscreen.fullscreen = true;
    EXPECT_EQ(WithGamescope(Words{"gamemoderun", "%command%"}, fullscreen),
              (Words{"gamemoderun", "gamescope", "-f", "--", "%command%"}));
}

TEST(LaunchOptionsTest, WaylandCursorsStartAtGamescope3173) {
    EXPECT_TRUE(GamescopeShowsWaylandCursors(
        "[gamescope] [\x1b[0;34mInfo\x1b[0m]  \x1b[0;37mconsole:\x1b[0m gamescope version 3.17.3 (gcc 16.2.1)\n"));
    EXPECT_TRUE(GamescopeShowsWaylandCursors("gamescope version 3.18.0"));
    EXPECT_TRUE(GamescopeShowsWaylandCursors("gamescope version 4.0.0-1-gabc"));
    EXPECT_FALSE(GamescopeShowsWaylandCursors("gamescope version 3.17.1 (gcc 15.2.1)"));
    EXPECT_FALSE(GamescopeShowsWaylandCursors("gamescope version 3.16.20"));
    EXPECT_FALSE(GamescopeShowsWaylandCursors("gamescope version 3.17"));
    EXPECT_FALSE(GamescopeShowsWaylandCursors(""));
}

TEST(LaunchOptionsTest, WaylandCursorFlagsGoInGamescopesOptionsOnce) {
    EXPECT_EQ(WithGamescopeWaylandCursor(Words{"gamescope", "-f", "--", "%command%"}),
              (Words{
                  "gamescope", "--expose-wayland", "--force-grab-cursor", "--hide-cursor-delay", "86400000", "-f", "--",
                  "%command%"}));
    EXPECT_EQ(WithGamescopeWaylandCursor(Words{"gamemoderun", "/usr/bin/gamescope", "--expose-wayland", "--"}),
              (Words{
                  "gamemoderun", "/usr/bin/gamescope", "--force-grab-cursor", "--hide-cursor-delay", "86400000",
                  "--expose-wayland", "--"}));
    for (const Words& delay :
         {Words{"--hide-cursor-delay", "3000"}, Words{"--hide-cursor-delay=3000"}, Words{"-C", "3000"},
          Words{"-C3000"}}) {
        Words all{"gamescope", "--force-grab-cursor", "--expose-wayland"};
        all.insert(all.end(), delay.begin(), delay.end());
        all.emplace_back("--");
        EXPECT_EQ(WithGamescopeWaylandCursor(all), all);
    }
    EXPECT_EQ(WithGamescopeWaylandCursor(Words{"prime-run"}), (Words{"prime-run"}));
    EXPECT_EQ(GamescopeProgram(Words{"gamemoderun", "/usr/bin/gamescope", "--"}), "/usr/bin/gamescope");
    EXPECT_EQ(GamescopeProgram(Words{"prime-run"}), "");
}

}
}
