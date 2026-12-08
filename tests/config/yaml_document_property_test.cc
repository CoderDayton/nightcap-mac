// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/config/yaml_document.h"

namespace nightcap::config {
namespace {

constexpr int kSeeds = 400;
constexpr int kOperations = 30;
constexpr std::string_view kNames[] = {"a", "b", "c", "d"};
constexpr std::string_view kEndings[] = {"\n", "\r\n", "\r", "\xC2\x85"};
constexpr std::string_view kAnyValue = "\x01any";
constexpr std::string_view kNoScalar = "\x01none";

bool AnyKey(std::string_view) { return true; }

struct Leaf {
    std::string value;
    bool canonical = false;
    std::size_t line = 0;
};

class Generator {
public:
    explicit Generator(unsigned seed) : random_(seed) {}

    std::string Render() {
        eol_ = std::string(kEndings[Pick(std::size(kEndings))]);
        const bool bom = Chance(5);
        if (Chance(6)) Comment(0);
        if (!Chance(8)) Section(0, {}, 1 + Pick(4));
        std::string text = bom ? "\xEF\xBB\xBF" : "";
        for (const std::string& line : lines_) text += line + eol_;
        if (!lines_.empty() && Chance(4)) text.resize(text.size() - eol_.size());
        return text;
    }

    std::size_t Pick(std::size_t count) { return std::uniform_int_distribution<std::size_t>(0, count - 1)(random_); }
    bool Chance(int one_in) { return Pick(static_cast<std::size_t>(one_in)) == 0; }

    std::map<std::string, Leaf> leaves;
    std::string eol_;

private:
    void Comment(std::size_t indent) { lines_.push_back(std::string(indent, ' ') + (Chance(2) ? "# a remark" : "#")); }

    void Section(std::size_t indent, const std::string& path, std::size_t count) {
        std::vector<std::string_view> names(std::begin(kNames), std::end(kNames));
        std::shuffle(names.begin(), names.end(), random_);
        for (std::size_t i = 0; i < count && i < names.size(); ++i) {
            const std::string name(names[i]);
            const std::string key = path.empty() ? name : path + "." + name;
            const std::string pad(indent, ' ');
            if (Chance(5)) lines_.push_back("");
            if (Chance(5)) Comment(indent);
            if (Chance(5)) lines_.push_back(pad + "# " + std::string(kNames[Pick(std::size(kNames))]) + ": old");
            if (indent < 4 && Chance(3)) {
                lines_.push_back(pad + name + ":");
                Section(indent + 2, key, 1 + Pick(3));
            } else if (indent < 4 && Chance(8)) {
                lines_.push_back(pad + name + ": {x: 1, y: two}");
                leaves[key + ".x"] = {"1"};
                leaves[key + ".y"] = {"two"};
            } else {
                Value(pad + name + ":", key, indent);
            }
        }
    }

    void Value(const std::string& head, const std::string& key, std::size_t indent) {
        const std::string pad(indent + 2, ' ');
        const std::size_t line = lines_.size();
        switch (Pick(9)) {
        case 0:
            lines_.push_back(head + " word");
            leaves[key] = {"word", true, line};
            break;
        case 1:
            lines_.push_back(head + " \"q\\\"x\"");
            leaves[key] = {"q\"x", false, line};
            break;
        case 2:
            lines_.push_back(head + " 'it''s'");
            leaves[key] = {"it's", false, line};
            break;
        case 3:
            lines_.push_back(head + " |");
            lines_.push_back(pad + "l1 # kept");
            lines_.push_back(pad + "l2");
            leaves[key] = {std::string(kAnyValue)};
            break;
        case 4:
            lines_.push_back(head + " >-");
            lines_.push_back(pad + "f1");
            leaves[key] = {"f1"};
            break;
        case 5:
            lines_.push_back(head + " [1, 2]");
            leaves[key] = {std::string(kNoScalar)};
            break;
        case 6:
            lines_.push_back(head + " h\xC3\xA9llo \xE2\x9C\x93");
            leaves[key] = {"h\xC3\xA9llo \xE2\x9C\x93", false, line};
            break;
        case 7:
            lines_.push_back(head + " two words # note");
            leaves[key] = {"two words", false, line};
            break;
        default:
            lines_.push_back(head + " 12");
            leaves[key] = {"12", true, line};
            break;
        }
    }

    std::mt19937 random_;
    std::vector<std::string> lines_;
};

std::string RandomKey(Generator& generator) {
    std::string key;
    const std::size_t depth = 1 + generator.Pick(3);
    for (std::size_t i = 0; i < depth; ++i) {
        key += (i == 0 ? "" : ".") + std::string(kNames[generator.Pick(std::size(kNames))]);
    }
    return key;
}

const std::string kValues[] = {"on", "x y", "", "a: b", "h\xC3\xA9", "line\nbreak", "-1", "null", "1.5", "word"};

bool Under(const std::string& path, const std::string& key) {
    return path == key || (path.size() > key.size() && path.starts_with(key) && path[key.size()] == '.');
}

std::vector<std::string> Lines(const std::string& text, const std::string& eol) {
    std::vector<std::string> lines;
    for (std::size_t start = 0;;) {
        const std::size_t end = text.find(eol, start);
        lines.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) return lines;
        start = end + eol.size();
    }
}

void ExpectLeaves(const YamlDocument& document, const std::map<std::string, Leaf>& model, const std::string& context) {
    for (const auto& [path, leaf] : model) {
        const Result<std::optional<std::string>> got = document.get(path);
        ASSERT_TRUE(got) << context << " get " << path << ": " << got.error().message;
        if (leaf.value == kNoScalar) {
            EXPECT_FALSE(got->has_value()) << context << " " << path;
        } else if (leaf.value == kAnyValue) {
            EXPECT_TRUE(got->has_value()) << context << " " << path;
        } else {
            EXPECT_EQ(got->value_or("<absent>"), leaf.value) << context << " " << path;
        }
    }
}

bool HasCommentedLookalike(const std::string& text, const std::string& key) {
    for (std::size_t start = 0, dot = 0; dot != std::string::npos; start = dot + 1) {
        dot = key.find('.', start);
        if (text.find("# " + key.substr(start, dot == std::string::npos ? dot : dot - start) + ":") !=
            std::string::npos) {
            return true;
        }
    }
    return false;
}

void CheckFirstOperation(const std::string& before, const std::string& after, const std::string& key, bool set,
                         const std::string& value, const Generator& generator) {
    const auto leaf = generator.leaves.find(key);
    const bool canonical = leaf != generator.leaves.end() && leaf->second.canonical;
    const std::vector<std::string> old_lines = Lines(before, generator.eol_);
    const std::vector<std::string> new_lines = Lines(after, generator.eol_);
    if (set && canonical) {
        ASSERT_EQ(old_lines.size(), new_lines.size()) << before << "\n=>\n" << after;
        for (std::size_t i = 0; i < old_lines.size(); ++i) {
            if (i != leaf->second.line) {
                EXPECT_EQ(old_lines[i], new_lines[i]) << "line " << i;
            }
        }
    }
    if (!set && canonical && !HasCommentedLookalike(before, key)) {
        Result<YamlDocument> restored = YamlDocument::Parse(after, AnyKey);
        ASSERT_TRUE(restored);
        ASSERT_TRUE(restored->set(key, leaf->second.value));
        EXPECT_EQ(restored->text(), before) << "unset then set of " << key;
    }
    const bool made_way = std::ranges::any_of(
        generator.leaves, [&](const auto& entry) { return Under(key, entry.first) || Under(entry.first, key); });
    if (set && !made_way && before.find(generator.eol_) != std::string::npos) {
        std::size_t next = 0;
        for (const std::string& line : old_lines) {
            if (line.find_first_of("#{|") != std::string::npos) continue;
            while (next < new_lines.size() && new_lines[next] != line) ++next;
            ASSERT_LT(next, new_lines.size()) << "lost line \"" << line << "\" setting " << key << "=" << value;
            ++next;
        }
    }
}

TEST(YamlDocumentPropertyTest, RandomEditsToRandomFilesKeepEveryOtherSetting) {
    for (int seed = 1; seed <= kSeeds; ++seed) {
        Generator generator(static_cast<unsigned>(seed));
        const std::string text = generator.Render();
        Result<YamlDocument> document = YamlDocument::Parse(text, AnyKey);
        ASSERT_TRUE(document) << "seed " << seed << ": " << document.error().message << "\n" << text;
        std::map<std::string, Leaf> model = generator.leaves;
        ExpectLeaves(*document, model, "seed " + std::to_string(seed));
        for (int operation = 0; operation < kOperations; ++operation) {
            const std::string key = RandomKey(generator);
            const bool set = !generator.Chance(3);
            const std::string& value = kValues[generator.Pick(std::size(kValues))];
            const std::string before = document->text();
            const std::string context = "seed " + std::to_string(seed) + " op " + std::to_string(operation) + " " +
                                        (set ? "set " : "unset ") + key + "\n" + before;
            const Result<void> applied = set ? document->set(key, value) : document->unset(key);
            ASSERT_TRUE(applied) << context << "\n" << applied.error().message;
            ASSERT_TRUE(YamlDocument::Parse(document->text(), AnyKey)) << context;
            std::erase_if(
                model, [&](const auto& entry) { return Under(entry.first, key) || (set && Under(key, entry.first)); });
            const Result<std::optional<std::string>> got = document->get(key);
            ASSERT_TRUE(got) << context;
            YamlDocument again = *document;
            if (set) {
                model[key] = {value};
                EXPECT_EQ(got->value_or("<absent>"), value) << context;
                ASSERT_TRUE(again.set(key, value));
                EXPECT_EQ(again.text(), document->text()) << context;
                ASSERT_TRUE(again.unset(key)) << context;
                const Result<std::optional<std::string>> gone = again.get(key);
                ASSERT_TRUE(gone);
                EXPECT_FALSE(gone->has_value()) << context;
            } else {
                EXPECT_FALSE(got->has_value()) << context;
                ASSERT_TRUE(again.unset(key));
                EXPECT_EQ(again.text(), document->text()) << context;
            }
            if (operation == 0) CheckFirstOperation(before, document->text(), key, set, value, generator);
            ExpectLeaves(*document, model, context);
            if (testing::Test::HasFailure()) return;
        }
    }
}

}
}
