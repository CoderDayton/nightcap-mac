// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/editor.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>

#include "nightcap/config/bootstrap.h"
#include "nightcap/config/load.h"

namespace nightcap::config {
namespace {

class EmptyEnvironment final : public runtime::Environment {
 public:
  std::optional<std::string> Get(std::string_view) const override {
    return std::nullopt;
  }
};

// Booleans and whole numbers are set as their plain text, the way the
// settings window sets them.
TextEdit SetBool(std::string_view text, std::string_view key, bool value) {
  return SetConfigString(text, key, value ? "true" : "false");
}

TextEdit SetInteger(std::string_view text, std::string_view key, long long value) {
  return SetConfigString(text, key, std::to_string(value));
}

LoadResult Load(std::string_view contents) {
  char pattern[] = "/tmp/nightcap_config_editor_XXXXXX";
  const char* created = mkdtemp(pattern);
  const std::filesystem::path directory = created != nullptr ? created : "";
  const std::filesystem::path file = directory / "config.yaml";
  { std::ofstream(file) << contents; }
  LoadResult result = config::Load(EmptyEnvironment(), file);
  std::error_code error;
  std::filesystem::remove_all(directory, error);
  return result;
}

std::size_t LineCount(std::string_view text) {
  return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}

bool Contains(std::string_view text, std::string_view needle) {
  return text.find(needle) != std::string_view::npos;
}

TEST(ConfigEditorTest, ReplacesAnActiveValueAndNothingElse) {
  const std::string before =
      "# top comment\n"
      "graphics:\n"
      "  # String: backend.\n"
      "  backend: direct-vulkan\n"
      "window:\n"
      "  width: 1280\n";

  const TextEdit edit =
      SetConfigString(before, "graphics.backend", "opengl");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "# top comment\n"
            "graphics:\n"
            "  # String: backend.\n"
            "  backend: opengl\n"
            "window:\n"
            "  width: 1280\n");
}

TEST(ConfigEditorTest, TellsSameNamedKeysInDifferentSectionsApart) {
  const std::string before =
      "integrations:\n"
      "  fleasion:\n"
      "    enabled: false\n"
      "  discord_rpc:\n"
      "    enabled: true\n";

  const TextEdit edit =
      SetBool(before, "integrations.discord_rpc.enabled", false);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "integrations:\n"
            "  fleasion:\n"
            "    enabled: false\n"
            "  discord_rpc:\n"
            "    enabled: false\n");
}

TEST(ConfigEditorTest, UncommentsAKeyInPlace) {
  const std::string before =
      "graphics:\n"
      "  backend: direct-vulkan\n"
      "  # Optional presentation override: auto, on, or off.\n"
      "  # vsync: off\n"
      "performance:\n"
      "  gamemode: auto\n";

  const TextEdit edit =
      SetConfigString(before, "graphics.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "graphics:\n"
            "  backend: direct-vulkan\n"
            "  # Optional presentation override: auto, on, or off.\n"
            "  vsync: on\n"
            "performance:\n"
            "  gamemode: auto\n");
}

TEST(ConfigEditorTest, UncommentsTheSectionAboveANestedKey) {
  const std::string before =
      "integrations:\n"
      "  discord_rpc:\n"
      "    enabled: true\n"
      "    # text:\n"
      "    #   browsing: Browsing experiences\n"
      "    #   playing: \"Playing {place_name}\"\n"
      "    # images:\n"
      "    #   large: \"{place_icon}\"\n";

  const TextEdit edit = SetConfigString(
      before, "integrations.discord_rpc.text.playing", "In {place_name}");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "integrations:\n"
            "  discord_rpc:\n"
            "    enabled: true\n"
            "    text:\n"
            "    #   browsing: Browsing experiences\n"
            "      playing: \"In {place_name}\"\n"
            "    # images:\n"
            "    #   large: \"{place_icon}\"\n");
}

TEST(ConfigEditorTest, PrefersAnActiveKeyOverACommentedOne) {
  const std::string before =
      "graphics:\n"
      "  # vsync: off\n"
      "  vsync: auto\n";

  const TextEdit edit =
      SetConfigString(before, "graphics.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "graphics:\n"
            "  # vsync: off\n"
            "  vsync: on\n");
}

TEST(ConfigEditorTest, AddsAMissingKeyAtTheEndOfItsSection) {
  const std::string before =
      "input:\n"
      "  touch: false\n"
      "\n"
      "window:\n"
      "  width: 1280\n";

  const TextEdit edit =
      SetBool(before, "input.system_cursor", true);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "input:\n"
            "  touch: false\n"
            "  system_cursor: true\n"
            "\n"
            "window:\n"
            "  width: 1280\n");
}

TEST(ConfigEditorTest, AddsAMissingSectionAtTheEndOfTheFile) {
  const TextEdit edit = SetInteger(
      "window:\n  width: 1280", "performance.memory_limit_mb", 6144);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "window:\n"
            "  width: 1280\n"
            "performance:\n"
            "  memory_limit_mb: 6144\n");
}

TEST(ConfigEditorTest, AddsMissingNestedSections) {
  const TextEdit edit = SetBool(
      "integrations:\n  fleasion:\n    enabled: false\n",
      "integrations.discord_rpc.join.enabled", false);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "integrations:\n"
            "  fleasion:\n"
            "    enabled: false\n"
            "  discord_rpc:\n"
            "    join:\n"
            "      enabled: false\n");
}

TEST(ConfigEditorTest, QuotesOnlyStringsThatNeedIt) {
  const std::string before = "window:\n  title: Roblox\n";

  EXPECT_EQ(SetConfigString(before, "window.title", "My Game").text,
            "window:\n  title: My Game\n");
  EXPECT_EQ(SetConfigString(before, "window.title", "").text,
            "window:\n  title: \"\"\n");
  EXPECT_EQ(SetConfigString(before, "window.title", "a: b #c").text,
            "window:\n  title: \"a: b #c\"\n");
  EXPECT_EQ(
      SetConfigString(before, "window.title", "say \"hi\" \\ bye").text,
      "window:\n  title: \"say \\\"hi\\\" \\\\ bye\"\n");
  EXPECT_EQ(SetConfigString(before, "window.title", " padded ").text,
            "window:\n  title: \" padded \"\n");
}

TEST(ConfigEditorTest, KeepsACommentAfterTheValue) {
  const TextEdit edit = SetInteger(
      "window:\n  width: 1280  # my monitor\n", "window.width", 1920);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "window:\n  width: 1920  # my monitor\n");
}

TEST(ConfigEditorTest, DoesNotTreatAHashInsideQuotesAsAComment) {
  const TextEdit edit = SetConfigString(
      "window:\n  title: \"a # b\"\n", "window.title", "plain");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "window:\n  title: plain\n");
}

TEST(ConfigEditorTest, TurnsASectionIntoAValueAndKeepsItsLines) {
  const std::string before =
      "device:\n"
      "  type: mobile\n"
      "  # a note\n"
      "  name: Pixel\n"
      "window:\n"
      "  width: 1280\n";

  const TextEdit edit =
      SetConfigString(before, "device", "pc-windows-11");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "device: pc-windows-11\n"
            "#   type: mobile\n"
            "  # a note\n"
            "#   name: Pixel\n"
            "window:\n"
            "  width: 1280\n");
}

TEST(ConfigEditorTest, TurnsAValueIntoASection) {
  const TextEdit edit = SetConfigString(
      "device: pc-windows-11  # preset\nwindow:\n  width: 1280\n",
      "device.type", "mobile");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "device:  # preset\n"
            "  type: mobile\n"
            "window:\n"
            "  width: 1280\n");
}

TEST(ConfigEditorTest, ASectionCanGoToAValueAndBack) {
  const std::string section = "device:\n  type: mobile\n  name: Pixel\n";

  const TextEdit value =
      SetConfigString(section, "device", "pc");
  ASSERT_TRUE(value) << value.error;
  const TextEdit back =
      SetConfigString(value.text, "device.type", "console");
  ASSERT_TRUE(back) << back.error;
  EXPECT_EQ(back.text, "device:\n  type: console\n#   name: Pixel\n");
}

TEST(ConfigEditorTest, DoesNotUncommentASectionTheFileAlreadyHas) {
  // Uncommenting "# device:" would give the file two device keys.
  const std::string before =
      "device: pc\n"
      "# device:\n"
      "#   type: mobile\n";

  const TextEdit edit =
      SetConfigString(before, "device.type", "console");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "device:\n"
            "  type: console\n"
            "# device:\n"
            "#   type: mobile\n");
}

TEST(ConfigEditorTest, FillsASectionThatHoldsOnlyComments) {
  const TextEdit edit = SetBool(
      "input:\n  # nothing set\nwindow:\n  width: 1\n", "input.system_cursor",
      true);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "input:\n  # nothing set\n  system_cursor: true\nwindow:\n  width: 1\n");
}

TEST(ConfigEditorTest, UnsetCommentsTheKeyOut) {
  const std::string before =
      "graphics:\n"
      "  backend: opengl\n"
      "  vsync: on\n"
      "window:\n"
      "  width: 1280\n";

  const TextEdit edit =
      UnsetConfigValue(before, "graphics.vsync");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "graphics:\n"
            "  backend: opengl\n"
            "  # vsync: on\n"
            "window:\n"
            "  width: 1280\n");
  EXPECT_EQ(SetConfigString(edit.text, "graphics.vsync", "on").text,
            before);
}

TEST(ConfigEditorTest, UnsetOfAnAbsentKeyChangesNothing) {
  const std::string before = "graphics:\n  # vsync: off\n";
  const TextEdit edit =
      UnsetConfigValue(before, "graphics.vsync");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, before);
  EXPECT_EQ(UnsetConfigValue(before, "audio.output_device").text,
            before);
}

TEST(ConfigEditorTest, UnsetOfTheLastKeyCommentsItsSectionOutToo) {
  const std::string before =
      "integrations:\n"
      "  discord_rpc:\n"
      "    enabled: true\n"
      "    text:\n"
      "      playing: \"In {place_name}\"\n";

  const TextEdit edit = UnsetConfigValue(
      before, "integrations.discord_rpc.text.playing");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "integrations:\n"
            "  discord_rpc:\n"
            "    enabled: true\n"
            "    # text:\n"
            "      # playing: \"In {place_name}\"\n");

  const TextEdit again = SetConfigString(
      edit.text, "integrations.discord_rpc.text.playing", "In {place_name}");
  ASSERT_TRUE(again) << again.error;
  EXPECT_EQ(again.text, before);
}

TEST(ConfigEditorTest, UnsetOfASectionCommentsOutAllOfIt) {
  const TextEdit edit = UnsetConfigValue(
      "a:\n  keep: 1\n  drop:\n    x: 1\n\n    y: |\n      text\n  tail: 2\n",
      "a.drop");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "a:\n  keep: 1\n  # drop:\n  #   x: 1\n\n  #   y: |\n"
            "  #     text\n  tail: 2\n");
}

TEST(ConfigEditorTest, KeepsWindowsLineEndings) {
  const std::string before =
      "graphics:\r\n  backend: direct-vulkan\r\n  # vsync: off\r\n"
      "window:\r\n  width: 1280\r\n";

  TextEdit edit =
      SetConfigString(before, "graphics.backend", "opengl");
  ASSERT_TRUE(edit) << edit.error;
  edit = SetConfigString(edit.text, "graphics.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  edit = SetBool(edit.text, "input.system_cursor", true);
  ASSERT_TRUE(edit) << edit.error;
  edit = SetInteger(edit.text, "window.height", 720);
  ASSERT_TRUE(edit) << edit.error;
  edit = UnsetConfigValue(edit.text, "window.width");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "graphics:\r\n  backend: opengl\r\n  vsync: on\r\n"
            "window:\r\n  # width: 1280\r\n  height: 720\r\n"
            "input:\r\n  system_cursor: true\r\n");
}

TEST(ConfigEditorTest, KeepsAByteOrderMarkAndOldMacLineEndings) {
  const TextEdit edit = SetInteger(
      "\xef\xbb\xbfwindow:\r  width: 1280\r", "window.height", 720);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "\xef\xbb\xbfwindow:\r  width: 1280\r  height: 720\r");

  const TextEdit top =
      SetConfigString("\xef\xbb\xbftitle: a\n", "title", "b");
  ASSERT_TRUE(top) << top.error;
  EXPECT_EQ(top.text, "\xef\xbb\xbftitle: b\n");
}

TEST(ConfigEditorTest, FindsValuesAfterNonAsciiText) {
  const TextEdit edit = SetConfigString(
      "# caf\xc3\xa9 \xe2\x9c\x93\nwindow:\n  title: \"\xc2\xb5 \xe6\x97\xa5\"  "
      "# \xc3\xa9\n  width: 1280\n",
      "window.width", "1920");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "# caf\xc3\xa9 \xe2\x9c\x93\nwindow:\n  title: \"\xc2\xb5 "
            "\xe6\x97\xa5\"  # \xc3\xa9\n  width: 1920\n");
}

TEST(ConfigEditorTest, ReplacesValuesWrittenInAnyYamlStyle) {
  const std::string before =
      "a:\n"
      "  single: 'it''s # here'  # note\n"
      "  literal: |\n"
      "    line one\n"
      "    key: not a key\n"
      "\n"
      "  folded: >-\n"
      "    one\n"
      "    two\n"
      "  spread: first\n"
      "    second\n"
      "  \"quoted key\": 1\n"
      "  last: 2\n";

  TextEdit edit = SetConfigString(before, "a.single", "x");
  ASSERT_TRUE(edit) << edit.error;
  edit = SetConfigString(edit.text, "a.literal", "y");
  ASSERT_TRUE(edit) << edit.error;
  edit = SetConfigString(edit.text, "a.folded", "z");
  ASSERT_TRUE(edit) << edit.error;
  edit = SetConfigString(edit.text, "a.spread", "w");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "a:\n"
            "  single: x  # note\n"
            "  literal: y\n"
            "\n"
            "  folded: z\n"
            "  spread: w\n"
            "  \"quoted key\": 1\n"
            "  last: 2\n");
}

TEST(ConfigEditorTest, IgnoresCommentLookalikesInsideAValue) {
  const std::string before =
      "a:\n"
      "  note: |\n"
      "    # vsync: off\n"
      "  other: 1\n";

  const TextEdit edit = SetConfigString(before, "a.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text,
            "a:\n"
            "  note: |\n"
            "    # vsync: off\n"
            "  other: 1\n"
            "  vsync: on\n");
}

TEST(ConfigEditorTest, EditsCompactMappings) {
  const std::string before = "graphics: {backend: direct-vulkan, vsync: off}\n";

  EXPECT_EQ(SetConfigString(before, "graphics.vsync", "on").text,
            "graphics: {backend: direct-vulkan, vsync: on}\n");
  EXPECT_EQ(SetBool(before, "graphics.hdr", true).text,
            "graphics: {backend: direct-vulkan, vsync: off, hdr: true}\n");
  EXPECT_EQ(SetBool(before, "graphics.a.b", true).text,
            "graphics: {backend: direct-vulkan, vsync: off, a: {b: true}}\n");
  EXPECT_EQ(SetBool(before, "graphics.vsync.deep", true).text,
            "graphics: {backend: direct-vulkan, vsync: {deep: true}}\n");
  EXPECT_EQ(UnsetConfigValue(before, "graphics.backend").text,
            "graphics: {vsync: off}\n");
  EXPECT_EQ(UnsetConfigValue(before, "graphics.vsync").text,
            "graphics: {backend: direct-vulkan}\n");
  EXPECT_EQ(SetBool("graphics: {}\n", "graphics.hdr", true).text,
            "graphics: {hdr: true}\n");
  EXPECT_EQ(SetConfigString(before, "graphics", "none").text,
            "graphics: none\n");
}

TEST(ConfigEditorTest, ReplacesAListWhereASectionIsNeeded) {
  const TextEdit edit = SetBool(
      "a:\n  - one\n  - two\nb: 1\n", "a.flag", true);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "a:\n#   - one\n#   - two\n  flag: true\nb: 1\n");
}

TEST(ConfigEditorTest, StartsAFileThatHasNoSettings) {
  EXPECT_EQ(SetBool("", "input.system_cursor", true).text,
            "input:\n  system_cursor: true\n");
  EXPECT_EQ(
      SetBool("# only a comment", "input.system_cursor", true).text,
      "# only a comment\ninput:\n  system_cursor: true\n");
}

TEST(ConfigEditorTest, RefusesAFileItCannotRead) {
  EXPECT_FALSE(SetBool("a:\n\tb: 1\n", "a.b", true));
  EXPECT_FALSE(SetBool("- a\n- b\n", "a.b", true));
  EXPECT_FALSE(SetBool("a: [1, 2\n", "a", true));
  const TextEdit edit =
      SetBool("\xff\xfe" "a\0:\0", "a", true);
  EXPECT_FALSE(edit);
  EXPECT_TRUE(edit.text.empty());
}

TEST(ConfigEditorTest, RejectsAMalformedKey) {
  EXPECT_FALSE(SetBool("a: 1\n", "", true));
  EXPECT_FALSE(SetBool("a: 1\n", "a..b", true));
  EXPECT_FALSE(SetBool("a: 1\n", "a.b c", true));
}

TEST(ConfigEditorTest, EditsToTheFirstRunFileLoadWithTheNewValues) {
  std::string text(DefaultConfigYaml());
  const std::size_t lines = LineCount(text);

  const auto apply = [&text](const TextEdit& edit) {
    ASSERT_TRUE(edit) << edit.error;
    text = edit.text;
  };
  apply(SetConfigString(text, "audio.output_device", "Speakers"));
  apply(SetConfigString(text, "graphics.vsync", "on"));
  apply(SetInteger(text, "graphics.frame_rate_limit", 144));
  apply(SetBool(text, "input.system_cursor", true));
  apply(SetConfigString(text, "performance.gamemode", "off"));
  apply(SetBool(text, "integrations.discord_rpc.enabled", false));
  apply(SetConfigString(text, "integrations.discord_rpc.text.playing",
                               "In {place_name}"));
  apply(SetConfigString(text, "integrations.discord_rpc.images.small",
                               ""));

  // Every one of these keys ships in the template, active or commented.
  EXPECT_EQ(LineCount(text), lines);
  EXPECT_FALSE(Contains(text, "# vsync:"));

  const LoadResult loaded = Load(text);
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_TRUE(loaded.ignored.empty());
  const Settings& settings = loaded.settings;
  EXPECT_EQ(settings.audio.output_device, "Speakers");
  EXPECT_EQ(settings.graphics.vsync, Vsync::kOn);
  EXPECT_EQ(settings.graphics.frame_rate_limit, (FrameRateLimit{FrameRateLimit::Mode::kFixed, 144}));
  EXPECT_TRUE(settings.input.system_cursor);
  EXPECT_EQ(settings.performance.gamemode, GameMode::kOff);
  EXPECT_FALSE(settings.fleasion.enabled);
  EXPECT_FALSE(settings.discord_rpc.enabled);
  EXPECT_EQ(settings.discord_rpc.text.playing, "In {place_name}");
  EXPECT_EQ(settings.discord_rpc.text.browsing, "Browsing experiences");
  EXPECT_EQ(settings.discord_rpc.images.small, "");
  EXPECT_EQ(settings.discord_rpc.images.large, "{place_icon}");
}

TEST(ConfigEditorTest, FirstRunFileLoadsAfterEverySetAndUnset) {
  const std::pair<const char*, const char*> keys[] = {
      {"audio.output_device", "Speakers"},
      {"graphics.vsync", "on"},
      {"input.system_cursor", "true"},
      {"performance.gamemode", "off"},
      {"integrations.discord_rpc.enabled", "false"},
      {"integrations.discord_rpc.text.playing", "In {place_name}"},
      {"integrations.discord_rpc.images.small", ""},
  };
  for (const char* eol : {"\n", "\r\n"}) {
    std::string text;
    for (const char c : DefaultConfigYaml()) {
      text += c == '\n' ? std::string(eol) : std::string(1, c);
    }
    for (const auto& [key, value] : keys) {
      for (int round = 0; round < 3; ++round) {
        const TextEdit edit =
            round == 1 ? UnsetConfigValue(text, key)
                       : SetConfigString(text, key, value);
        ASSERT_TRUE(edit) << key << " round " << round << ": " << edit.error;
        text = edit.text;
        const LoadResult loaded = Load(text);
        ASSERT_TRUE(loaded) << key << " round " << round << ": "
                            << loaded.error;
      }
    }
    EXPECT_FALSE(Contains(text, eol[0] == '\r' ? "x\ny" : "\r"));
  }
}

TEST(ConfigEditorTest, GetsTheValueOfAKey) {
  const std::string text =
      "graphics:\n"
      "  backend: opengl  # note\n"
      "  # vsync: off\n"
      "  empty:\n"
      "window: {title: \"My \\\"game\\\"\", width: 1280}\n";

  KeyValue value = GetConfigValue(text, "graphics.backend");
  ASSERT_TRUE(value) << value.error;
  EXPECT_TRUE(value.found);
  EXPECT_EQ(value.value, "opengl");

  value = GetConfigValue(text, "window.title");
  EXPECT_TRUE(value.found);
  EXPECT_EQ(value.value, "My \"game\"");

  // Commented out, absent, a section, and a key with nothing after it are
  // all not set.
  EXPECT_FALSE(GetConfigValue(text, "graphics.vsync").found);
  EXPECT_FALSE(GetConfigValue(text, "audio.output_device").found);
  EXPECT_FALSE(GetConfigValue(text, "graphics").found);
  EXPECT_FALSE(GetConfigValue(text, "graphics.empty").found);
  EXPECT_TRUE(GetConfigValue(text, "graphics.vsync"));
  EXPECT_FALSE(GetConfigValue("", "graphics.vsync").found);
}

TEST(ConfigEditorTest, GetReportsAFileItCannotRead) {
  const KeyValue value =
      GetConfigValue("a: [1, 2\n", "a");
  EXPECT_FALSE(value);
  EXPECT_FALSE(value.found);
}

TEST(ConfigEditorTest, GetReadsBackWhatSetWrote) {
  const std::string odd = "a: \"b\" #c \xc2\xb5\nnext";
  const TextEdit edit =
      SetConfigString("window:\n  width: 1\n", "window.title", odd);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(GetConfigValue(edit.text, "window.title").value, odd);
}

TEST(ConfigEditorTest, EscapesLineBreaksAndControlCharactersInAValue) {
  const TextEdit edit = SetConfigString(
      "k: v\n", "k", "one\ntwo\tx\xc2\x85y\xe2\x80\xa8z");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "k: \"one\\x0Atwo\\x09x\\x85y\\Lz\"\n");
}

TEST(ConfigEditorTest, RefusesAFileWhoseAliasesLoop) {
  EXPECT_FALSE(SetConfigString("a: &x [*x]\nb: 2\n", "b", "3"));
  EXPECT_FALSE(
      SetConfigString("a: &x\n  y: 1\n  z: *x\nb: 2\n", "b", "3"));
}

TEST(ConfigEditorTest, RefusesAFileThatSetsAKeyTwice) {
  const TextEdit edit =
      SetConfigString("k: 1\nz: 2\nk: 3\n", "z", "4");
  EXPECT_FALSE(edit);
  EXPECT_TRUE(Contains(edit.error, "k is set twice")) << edit.error;
}

TEST(ConfigEditorTest, ChangesAKeyThatHoldsAnAlias) {
  EXPECT_EQ(SetConfigString("a: &x 1\nb: *x\n", "b", "2").text,
            "a: &x 1\nb: 2\n");
  EXPECT_EQ(UnsetConfigValue("a: &x 1\nb: *x\nc: 1\n", "b").text,
            "a: &x 1\n# b: *x\nc: 1\n");
  EXPECT_EQ(
      UnsetConfigValue("a: &x 1\ng: {p: 1, q: *x}\n", "g.q").text,
      "a: &x 1\ng: {p: 1}\n");
  EXPECT_EQ(SetConfigString("a: &x 1\ng: {q: *x, p: 1}\n", "g.q", "2")
                .text,
            "a: &x 1\ng: {q: 2, p: 1}\n");
  EXPECT_EQ(
      SetConfigString("base: &b\n  x: 1\nother: *b\n", "other", "v")
          .text,
      "base: &b\n  x: 1\nother: v\n");

  // A key reached through an alias lives in another section's lines.
  const TextEdit through = SetConfigString(
      "base: &b\n  x: 1\nother: *b\n", "other.x", "2");
  EXPECT_FALSE(through);
  EXPECT_TRUE(Contains(through.error, "alias")) << through.error;
}

TEST(ConfigEditorTest, KeepsAnAnchorOnAChangedValue) {
  EXPECT_EQ(SetConfigString("a: &x 1\nb: 2\n", "a", "3").text,
            "a: &x 3\nb: 2\n");
  EXPECT_EQ(SetConfigString("a: &x\n  y: 1\nb: 2\n", "a", "3").text,
            "a: &x 3\n#   y: 1\nb: 2\n");
  // Changing a value that an alias copies would change the alias too.
  EXPECT_FALSE(SetConfigString("a: &x 1\nb: *x\n", "a", "3"));
}

TEST(ConfigEditorTest, StartsAFileThatHasOnlyADocumentMarker) {
  EXPECT_EQ(SetConfigString("---\n", "b", "2").text, "---\nb: 2\n");
}

TEST(ConfigEditorTest, AddsAKeyBelowABlockValueThatKeepsBlankLines) {
  const TextEdit edit = SetInteger(
      "a:\n  k: |+\n    text\n\nz: 1\n", "a.n", 2);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "a:\n  k: |+\n    text\n\n  n: 2\nz: 1\n");
}

TEST(ConfigEditorTest, UnsetsTheOnlyKeyOfACompactMapping) {
  EXPECT_EQ(UnsetConfigValue("g: {a: 1,}\n", "g.a").text, "g: {}\n");
  EXPECT_EQ(UnsetConfigValue("g: { a: 1 }\n", "g.a").text, "g: {}\n");
}

TEST(ConfigEditorTest, KeepsCommentsAroundAReplacedBlockValue) {
  EXPECT_EQ(SetConfigString(
                "a:\n  k: |\n    text\n\n  # keep me\n  z: 1\n", "a.k", "y")
                .text,
            "a:\n  k: y\n\n  # keep me\n  z: 1\n");
}

TEST(ConfigEditorTest, KeepsABlockValueThatEndsAFileWithNoLineBreak) {
  // The added line break would otherwise join the value.
  const TextEdit edit =
      SetInteger("note: |\n  text", "width", 1);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "note: |-\n  text\nwidth: 1\n");
}

TEST(ConfigEditorTest, DoesNotReadACommentedKeyAsItsUnclesChild) {
  const std::string before =
      "a: 1\n"
      "# b:\n"
      "#   c:\n"
      "#     b: 2\n";

  // "#     b" belongs to the commented c, so b.b is absent.
  const TextEdit edit = SetInteger(before, "b.b", 3);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, before + "b:\n  b: 3\n");
}

TEST(ConfigEditorTest, UncommentsAKeyAtItsSectionsOwnIndentation) {
  const TextEdit edit = SetConfigString(
      "a:\n#   vsync: off\n    backend: x\n", "a.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, "a:\n    vsync: on\n    backend: x\n");
}

TEST(ConfigEditorTest, LeavesACommentedKeyThatWouldSplitASection) {
  const std::string before =
      "a:\n"
      "# b: 1\n"
      "  c: 2\n";

  const TextEdit edit = SetInteger(before, "b", 5);
  ASSERT_TRUE(edit) << edit.error;
  EXPECT_EQ(edit.text, before + "b: 5\n");
}

// Writes random but valid config files in many YAML styles.
class RandomConfig {
 public:
  RandomConfig(unsigned seed, std::string eol)
      : random_(seed), eol_(std::move(eol)) {}

  std::string Build() {
    std::string text;
    if (Chance(4)) {
      text += "# header: not a key" + eol_;
    }
    Mapping(0, 0, &text);
    if (Chance(5) && text.size() >= eol_.size()) {
      text.resize(text.size() - eol_.size());
    }
    return text;
  }

  std::string Key() { return "k" + std::to_string(random_() % 5); }
  bool Chance(unsigned one_in) { return random_() % one_in == 0; }
  unsigned Pick(unsigned count) { return static_cast<unsigned>(random_() % count); }

 private:
  void Mapping(std::size_t indent, int depth, std::string* text) {
    const std::string pad(indent, ' ');
    bool any = false;
    for (int index = 0; index < 5; ++index) {
      const std::string key = "k" + std::to_string(index);
      if (Chance(3) && (any || index < 4)) {
        if (Chance(3)) {
          *text += pad + "# " + key + ": commented" + eol_;
        }
        continue;
      }
      any = true;
      if (Chance(4)) {
        *text += eol_;
      }
      if (Chance(4)) {
        *text += pad + "# note: about " + key + eol_;
      }
      switch (depth < 2 ? Pick(9) : 2 + Pick(7)) {
        case 0:
        case 1:
          *text += pad + key + ":" + eol_;
          Mapping(indent + 2, depth + 1, text);
          break;
        case 2:
          *text += pad + key + ": plain words" + eol_;
          break;
        case 3:
          *text += pad + key + ": \"quoted # \\\" text\"  # trailing" + eol_;
          break;
        case 4:
          *text += pad + key + ": 'single # ''quote'" + eol_;
          break;
        case 5:
          *text += pad + key + ": |" + eol_ + pad + "  first: line" + eol_ +
                   pad + "  # second" + eol_;
          if (Chance(2)) {
            *text += eol_;
          }
          break;
        case 6:
          *text += pad + key + ":" + eol_;
          break;
        case 7:
          *text += pad + key + ": {k0: 1, k1: \"two\", k2: {k3: x}}" + eol_;
          break;
        default:
          *text += pad + key + ": caf\xc3\xa9 \xe2\x9c\x93" + eol_;
          break;
      }
    }
  }

  std::mt19937 random_;
  std::string eol_;
};

TEST(ConfigEditorTest, RandomEditsToRandomFilesAlwaysApply) {
  for (unsigned seed = 0; seed < 400; ++seed) {
    const char* const eols[] = {"\n", "\r\n", "\r"};
    RandomConfig random(seed, eols[seed % 3]);
    std::string text = random.Build();
    for (int step = 0; step < 30; ++step) {
      std::string key = random.Key();
      for (unsigned extra = random.Pick(3); extra > 0; --extra) {
        key += "." + random.Key();
      }
      TextEdit edit;
      const unsigned action = random.Pick(5);
      switch (action) {
        case 0:
          edit = UnsetConfigValue(text, key);
          break;
        case 1:
          edit = SetBool(text, key, random.Chance(2));
          break;
        case 2:
          edit = SetInteger(text, key, step - 7);
          break;
        case 3:
          edit = SetConfigString(text, key, "a: \"b\" #c \xc2\xb5");
          break;
        default:
          edit = SetConfigString(text, key, "word");
          break;
      }
      ASSERT_TRUE(edit) << "seed " << seed << " step " << step << " key "
                        << key << " action " << action << ": " << edit.error
                        << "\n--- file ---\n"
                        << text;
      if (action == 4) {
        EXPECT_EQ(SetConfigString(edit.text, key, "word").text,
                  edit.text)
            << "seed " << seed << " step " << step;
      }
      if (action == 0) {
        EXPECT_EQ(UnsetConfigValue(edit.text, key).text, edit.text)
            << "seed " << seed << " step " << step;
      }
      text = edit.text;
    }
  }
}

TEST(ConfigEditorTest, SettingTheSameValueTwiceChangesNothingMore) {
  const std::string once =
      SetConfigString(std::string(DefaultConfigYaml()),
                             "graphics.vsync", "on")
          .text;
  EXPECT_EQ(SetConfigString(once, "graphics.vsync", "on").text, once);
}

}  // namespace
}  // namespace nightcap::config
