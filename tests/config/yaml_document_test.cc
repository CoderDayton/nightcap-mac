// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/yaml_document.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::config {
namespace {

std::string Set(std::string_view text, std::string_view key, std::string_view value) {
    const TextEdit edit = SetConfigString(text, key, value);
    return edit ? edit.text : "ERROR: " + edit.error;
}

std::string Unset(std::string_view text, std::string_view key) {
    const TextEdit edit = UnsetConfigValue(text, key);
    return edit ? edit.text : "ERROR: " + edit.error;
}

std::string Get(std::string_view text, std::string_view key) {
    const KeyValue value = GetConfigValue(text, key);
    if (!value) return "ERROR: " + value.error;
    return value.found ? value.value : "<absent>";
}

TEST(YamlDocumentTest, ReplacesOnlyTheValueBytes) {
    EXPECT_EQ(Set("# top\ngraphics:\n  vsync: off # note\n  present_mode: auto\n", "graphics.vsync", "on"),
              "# top\ngraphics:\n  vsync: on # note\n  present_mode: auto\n");
}

TEST(YamlDocumentTest, TellsSameNamedKeysInDifferentSectionsApart) {
    EXPECT_EQ(Set("overlay:\n  fps: false\nwindow:\n  fps: false\n", "window.fps", "true"),
              "overlay:\n  fps: false\nwindow:\n  fps: true\n");
}

TEST(YamlDocumentTest, UncommentsAKnownKeyInPlace) {
    EXPECT_EQ(Set("graphics:\n  # vsync: off\n  present_mode: auto\n", "graphics.vsync", "on"),
              "graphics:\n  vsync: on\n  present_mode: auto\n");
}

TEST(YamlDocumentTest, UncommentsTheSectionAboveANestedKey) {
    EXPECT_EQ(Set("# graphics:\n#   vsync: off  # why\n#   present_mode: auto\n", "graphics.vsync", "on"),
              "graphics:\n  vsync: on  # why\n#   present_mode: auto\n");
}

TEST(YamlDocumentTest, DoesNotUncommentProseOrUnknownKeys) {
    EXPECT_EQ(Set("graphics:\n  # note: read this\n  vsync: off\n", "graphics.note", "x"),
              "graphics:\n  # note: read this\n  vsync: off\n  note: x\n");
}

TEST(YamlDocumentTest, PrefersAnActiveKeyOverACommentedOne) {
    EXPECT_EQ(Set("graphics:\n  # vsync: off\n  vsync: off\n", "graphics.vsync", "on"),
              "graphics:\n  # vsync: off\n  vsync: on\n");
}

TEST(YamlDocumentTest, DoesNotUncommentASectionTheFileAlreadyHas) {
    EXPECT_EQ(Set("# graphics:\n#   vsync: off\ngraphics:\n  present_mode: auto\n", "graphics.vsync", "on"),
              "# graphics:\n#   vsync: off\ngraphics:\n  present_mode: auto\n  vsync: on\n");
}

TEST(YamlDocumentTest, AddsAMissingKeyAtTheEndOfItsSection) {
    EXPECT_EQ(Set("graphics:\n  vsync: off\n  # trailing\n\nwindow:\n  width: 1\n", "graphics.present_mode", "fifo"),
              "graphics:\n  vsync: off\n  # trailing\n  present_mode: fifo\n\nwindow:\n  width: 1\n");
}

TEST(YamlDocumentTest, AddsAMissingSectionAtTheEndOfAFileWithoutAFinalBreak) {
    EXPECT_EQ(Set("window:\n  width: 1", "graphics.vsync", "on"), "window:\n  width: 1\ngraphics:\n  vsync: on\n");
}

TEST(YamlDocumentTest, AddsMissingNestedSections) {
    EXPECT_EQ(Set("", "integrations.discord_rpc.join.enabled", "false"),
              "integrations:\n  discord_rpc:\n    join:\n      enabled: false\n");
    EXPECT_EQ(Set("---\n", "a", "1"), "---\na: 1\n");
    EXPECT_EQ(Set("# only a comment\n", "a", "1"), "# only a comment\na: 1\n");
}

TEST(YamlDocumentTest, QuotesOnlyValuesThatNeedIt) {
    EXPECT_EQ(QuotedScalar("true"), "true");
    EXPECT_EQ(QuotedScalar("My Game"), "My Game");
    EXPECT_EQ(QuotedScalar("/abs/path"), "/abs/path");
    EXPECT_EQ(QuotedScalar(""), "\"\"");
    EXPECT_EQ(QuotedScalar("null"), "\"null\"");
    EXPECT_EQ(QuotedScalar("a: b #c"), "\"a: b #c\"");
    EXPECT_EQ(QuotedScalar("say \"hi\" \\ bye"), "\"say \\\"hi\\\" \\\\ bye\"");
    EXPECT_EQ(QuotedScalar(" padded "), "\" padded \"");
    EXPECT_EQ(QuotedScalar("one\ntwo\tx\xC2\x85y\xE2\x80\xA8z"), "\"one\\x0Atwo\\x09x\\x85y\\Lz\"");
}

TEST(YamlDocumentTest, ReadsBackWhatItWrote) {
    for (const std::string value : {"", "null", "~", "a: b #c", "one\ntwo\tx\xC2\x85y\xE2\x80\xA8z", " p ", "-1"}) {
        const std::string text = Set("a: 1\n", "a", value);
        EXPECT_EQ(Get(text, "a"), value) << text;
    }
}

TEST(YamlDocumentTest, KeepsCommentsAndHashesInsideQuotes) {
    EXPECT_EQ(Set("window:\n  title: \"a # b\" # c\n", "window.title", "x y"), "window:\n  title: x y # c\n");
}

TEST(YamlDocumentTest, TurnsASectionIntoAValueAndBack) {
    const std::string section = "a:\n  b: 1\n  c: 2\nd: 3\n";
    const std::string value = Set(section, "a", "v");
    EXPECT_EQ(value, "a: v\n  # b: 1\n  # c: 2\nd: 3\n");
    EXPECT_EQ(Set("a: 1 # c\nd: 2\n", "a.b", "x"), "a:  # c\n  b: x\nd: 2\n");
    EXPECT_EQ(Set("a:\n  - 1\n  - 2\nd: 2\n", "a.b", "x"), "a:\n  # - 1\n  # - 2\n  b: x\nd: 2\n");
}

TEST(YamlDocumentTest, FillsASectionThatHoldsOnlyComments) {
    EXPECT_EQ(Set("graphics:\n  # a remark\n\nwindow:\n  width: 1\n", "graphics.present_mode", "fifo"),
              "graphics:\n  # a remark\n  present_mode: fifo\n\nwindow:\n  width: 1\n");
}

TEST(YamlDocumentTest, UnsetCommentsTheKeyOutAndSetRestoresIt) {
    const std::string text = "graphics:\n  vsync: off\n  present_mode: auto\n";
    const std::string unset = Unset(text, "graphics.vsync");
    EXPECT_EQ(unset, "graphics:\n  # vsync: off\n  present_mode: auto\n");
    EXPECT_EQ(Set(unset, "graphics.vsync", "off"), text);
    EXPECT_EQ(Unset(text, "graphics.absent"), text);
    EXPECT_EQ(Unset("graphics:\n  # vsync: off\n", "graphics.vsync"), "graphics:\n  # vsync: off\n");
}

TEST(YamlDocumentTest, UnsetOfTheLastKeyCommentsItsSectionToo) {
    const std::string text = "graphics:\n  vsync: off\nwindow:\n  width: 1\n";
    const std::string unset = Unset(text, "graphics.vsync");
    EXPECT_EQ(unset, "# graphics:\n  # vsync: off\nwindow:\n  width: 1\n");
    EXPECT_EQ(Set(unset, "graphics.vsync", "off"), text);
}

TEST(YamlDocumentTest, UnsetOfASectionCommentsAllOfIt) {
    EXPECT_EQ(Unset("graphics:\n  vsync: off\n  # x\n  text: |\n    # not a comment\nwindow: 1\n", "graphics"),
              "# graphics:\n#   vsync: off\n  # x\n#   text: |\n#     # not a comment\nwindow: 1\n");
    EXPECT_EQ(Set("# graphics:\n#   vsync: off\n  # x\nwindow: 1\n", "graphics.vsync", "off"),
              "graphics:\n  vsync: off\n  # x\nwindow: 1\n");
}

TEST(YamlDocumentTest, KeepsLineEndingsAndAByteOrderMark) {
    EXPECT_EQ(Set("graphics:\r\n  vsync: off\r\n", "graphics.present_mode", "fifo"),
              "graphics:\r\n  vsync: off\r\n  present_mode: fifo\r\n");
    EXPECT_EQ(Set("\xEF\xBB\xBFgraphics:\r  vsync: off\r", "graphics.vsync", "on"),
              "\xEF\xBB\xBFgraphics:\r  vsync: on\r");
    EXPECT_EQ(Set("\xEF\xBB\xBF"
                  "a: 1",
                  "b", "2"),
              "\xEF\xBB\xBF"
              "a: 1\nb: 2\n");
}

TEST(YamlDocumentTest, FindsValuesAfterNonAsciiText) {
    EXPECT_EQ(Set("title: \"h\xC3\xA9llo w\xC3\xB6rld \xE2\x9C\x93\"\nx: 1\n", "x", "2"),
              "title: \"h\xC3\xA9llo w\xC3\xB6rld \xE2\x9C\x93\"\nx: 2\n");
}

TEST(YamlDocumentTest, ReplacesValuesWrittenInAnyStyle) {
    EXPECT_EQ(Set("a: 'one'\nb: 2\n", "a", "x"), "a: x\nb: 2\n");
    EXPECT_EQ(Set("a: \"one\"\nb: 2\n", "a", "x"), "a: x\nb: 2\n");
    EXPECT_EQ(Set("a: one\n  two\nb: 2\n", "a", "x"), "a: x\nb: 2\n");
    EXPECT_EQ(Set("a: |\n  one\n  two\n\n# after\nb: 2\n", "a", "x"), "a: x\n\n# after\nb: 2\n");
    EXPECT_EQ(Set("a: >-\n  one\nb: 2\n", "a", "x"), "a: x\nb: 2\n");
    EXPECT_EQ(Set("a: [1, 2] # c\nb: 2\n", "a", "x"), "a: x # c\nb: 2\n");
    EXPECT_EQ(Set("a: !!str &k 5\n", "a", "6"), "a: !!str &k 6\n");
}

TEST(YamlDocumentTest, IgnoresCommentLookalikesInsideAValue) {
    EXPECT_EQ(Set("graphics:\n  text: |\n    # vsync: off\n", "graphics.vsync", "on"),
              "graphics:\n  text: |\n    # vsync: off\n  vsync: on\n");
}

TEST(YamlDocumentTest, AddsAKeyBelowABlockValueThatKeepsBlankLines) {
    EXPECT_EQ(Set("a:\n  t: |+\n    x\n\n\nb: 1\n", "a.u", "v"), "a:\n  t: |+\n    x\n\n\n  u: v\nb: 1\n");
}

TEST(YamlDocumentTest, StripsABlockValueThatEndsAFileWithoutABreak) {
    EXPECT_EQ(Set("a: |\n  text", "b", "x"), "a: |-\n  text\nb: x\n");
    EXPECT_EQ(Set("a: |+\n  text", "b", "x"), "a: |-\n  text\nb: x\n");
}

TEST(YamlDocumentTest, EditsCompactMappings) {
    EXPECT_EQ(Set("graphics: {vsync: off}\n", "graphics.present_mode", "fifo"),
              "graphics: {vsync: off, present_mode: fifo}\n");
    EXPECT_EQ(Set("graphics: {}\n", "graphics.vsync", "on"), "graphics: {vsync: on}\n");
    EXPECT_EQ(Set("graphics: {vsync: off}\n", "graphics.vsync.deep", "true"), "graphics: {vsync: {deep: true}}\n");
    EXPECT_EQ(Set("{a: 1}\n", "b.c", "2"), "{a: 1, b: {c: 2}}\n");
    EXPECT_EQ(Unset("graphics: {vsync: off, present_mode: fifo}\n", "graphics.vsync"),
              "graphics: {present_mode: fifo}\n");
    EXPECT_EQ(Unset("graphics: {vsync: off, present_mode: fifo}\n", "graphics.present_mode"),
              "graphics: {vsync: off}\n");
    EXPECT_EQ(Unset("graphics: {vsync: off}\n", "graphics.vsync"), "graphics: {}\n");
}

TEST(YamlDocumentTest, ChangesAKeyThatHoldsAnAliasAndKeepsAnchors) {
    EXPECT_EQ(Set("base: &b off\ngraphics:\n  vsync: *b\n", "graphics.vsync", "on"),
              "base: &b off\ngraphics:\n  vsync: on\n");
    EXPECT_EQ(Set("a: &x 1\n", "a", "2"), "a: &x 2\n");
    EXPECT_NE(Set("base: &b off\ngraphics:\n  vsync: *b\n", "base", "on").find("change other settings"),
              std::string::npos);
    EXPECT_NE(Set("g: &g\n  v: 1\nh: *g\n", "h.v", "2").find("alias"), std::string::npos);
    EXPECT_EQ(Get("g: &g\n  v: 1\nh: *g\n", "h.v"), "1");
}

TEST(YamlDocumentTest, RefusesFilesOutsideTheSubsetForEveryOperation) {
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"a:\n\tb: 1\n", ""},
        {"\xFF\xFE"
         "a",
         "not UTF-8"},
        {"a: 1\na: 2\n", "the key a is set twice, again on line 2"},
        {"a: &x\n  b: *x\n", "names the section it is in"},
        {"a: 1\n---\nb: 2\n", "more than one YAML document"},
        {"base: &b {x: 1}\na:\n  <<: *b\n", "merge key"},
        {"? [a, b]\n: 1\n", "not a name"},
        {"- 1\n- 2\n", "top level"},
        {"a: *nowhere\n", "alias"},
        {"a: [\n", "not valid YAML"},
    };
    for (const auto& [text, reason] : cases) {
        const std::string set = Set(text, "c", "1");
        const std::string unset = Unset(text, "c");
        const std::string get = Get(text, "c");
        for (const std::string& result : {set, unset, get}) {
            EXPECT_TRUE(result.starts_with("ERROR: ")) << text << " -> " << result;
            EXPECT_NE(result.find(reason), std::string::npos) << text << " -> " << result;
        }
        EXPECT_NE(set.find("cannot change c: "), std::string::npos) << set;
        EXPECT_NE(get.find("cannot read c: "), std::string::npos) << get;
    }
}

TEST(YamlDocumentTest, RejectsAMalformedKey) {
    for (const std::string_view key : {"", "a..b", "a.b c", ".a", "a."}) {
        EXPECT_FALSE(SetConfigString("a: 1\n", key, "x")) << key;
        EXPECT_FALSE(GetConfigValue("a: 1\n", key)) << key;
    }
}

TEST(YamlDocumentTest, GetsTheValueOfAKey) {
    const std::string text = "a: plain\nb: \"q\\x41\"\nc: ''\nd: ~\ne: null\nf:\ng:\n  h: 1\n# i: 2\nj: \"null\"\n";
    EXPECT_EQ(Get(text, "a"), "plain");
    EXPECT_EQ(Get(text, "b"), "qA");
    EXPECT_EQ(Get(text, "c"), "");
    EXPECT_EQ(Get(text, "d"), "<absent>");
    EXPECT_EQ(Get(text, "e"), "<absent>");
    EXPECT_EQ(Get(text, "f"), "<absent>");
    EXPECT_EQ(Get(text, "g"), "<absent>");
    EXPECT_EQ(Get(text, "g.h"), "1");
    EXPECT_EQ(Get(text, "i"), "<absent>");
    EXPECT_EQ(Get(text, "j"), "null");
    EXPECT_EQ(Get(text, "a.deeper"), "<absent>");
}

TEST(YamlDocumentTest, AppliesSeveralEditsAsOneTransaction) {
    const std::string text = "network:\n  use_system_proxy: false\n";
    const std::vector<Edit> edits = {{"network.proxy_host", "127.0.0.1"}, {"network.proxy_port", "8080"}};
    const TextEdit applied = ApplyConfigEdits(text, edits);
    ASSERT_TRUE(applied) << applied.error;
    EXPECT_EQ(applied.text, "network:\n  use_system_proxy: false\n  proxy_host: 127.0.0.1\n  proxy_port: 8080\n");

    Result<YamlDocument> document = YamlDocument::Parse("base: &b 1\nnetwork:\n  x: *b\n");
    ASSERT_TRUE(document);
    const std::vector<Edit> first = {{"network.x", "2"}};
    EXPECT_TRUE(document->apply(first));
    const std::string after_first = document->text();
    const std::vector<Edit> bad = {{"network.z", "5"}, {"a..b", "x"}};
    EXPECT_FALSE(document->apply(bad));
    EXPECT_EQ(document->text(), after_first);
}

TEST(YamlDocumentTest, SettingTheSameValueTwiceChangesNothingMore) {
    const std::string once = Set("graphics:\n  vsync: 'on'\n", "graphics.vsync", "on");
    EXPECT_EQ(once, "graphics:\n  vsync: 'on'\n");
    const std::string added = Set("a: 1\n", "b.c", "x y");
    EXPECT_EQ(Set(added, "b.c", "x y"), added);
}

}
}
