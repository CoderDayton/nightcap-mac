// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/yaml_document.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <utility>
#include <vector>

#include "keys.h"
#include "yaml_tree.h"

namespace nightcap::config {
namespace {

using Kind = YamlNode::Kind;
using Segments = std::vector<std::string>;

bool IsKeyCharacter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

std::optional<Segments> SplitKey(std::string_view key) {
    Segments segments;
    std::size_t start = 0;
    for (;;) {
        const std::size_t dot = std::min(key.find('.', start), key.size());
        const std::string_view segment = key.substr(start, dot - start);
        if (segment.empty() || !std::ranges::all_of(segment, IsKeyCharacter)) return std::nullopt;
        segments.emplace_back(segment);
        if (dot == key.size()) return segments;
        start = dot + 1;
    }
}

std::string Joined(const Segments& segments, std::size_t count) {
    std::string path;
    for (std::size_t i = 0; i < count; ++i) path += (i == 0 ? "" : ".") + segments[i];
    return path;
}

FlatPath Prefix(const Segments& segments, std::size_t count) {
    return FlatPath(segments.begin(), segments.begin() + static_cast<std::ptrdiff_t>(count));
}

bool IsPlainSafe(std::string_view value) {
    if (value.empty() || value.front() == '-' || value.front() == ' ' || value.back() == ' ') return false;
    if (value == "null") return false;
    return std::ranges::all_of(value, [](char c) { return IsKeyCharacter(c) || c == '.' || c == '/' || c == ' '; });
}

std::string Hex(unsigned char byte) {
    char buffer[5];
    std::snprintf(buffer, sizeof buffer, "\\x%02X", byte);
    return buffer;
}

struct Change {
    std::size_t start;
    std::size_t end;
    std::string text;
};

Result<std::string> ApplyChanges(std::string_view text, std::vector<Change> changes) {
    std::ranges::stable_sort(changes, {}, &Change::start);
    std::string out;
    std::size_t at = 0;
    for (const Change& change : changes) {
        if (change.start < at || change.end < change.start || change.end > text.size()) {
            return fail("two parts of the edit overlap");
        }
        out.append(text.substr(at, change.start - at));
        out += change.text;
        at = change.end;
    }
    out.append(text.substr(at));
    return out;
}

struct Step {
    int mapping;
    int key;
    int value;
};

struct Context {
    std::string_view text;
    const YamlTree& tree;
    KnownKey known;

    const YamlNode& node(int index) const { return tree.nodes[static_cast<std::size_t>(index)]; }
    std::size_t line_of(std::size_t byte) const { return tree.line_of(byte); }
    std::size_t start(std::size_t line) const { return tree.line_starts[line]; }
    std::size_t end(std::size_t line) const { return tree.line_ends[line]; }

    std::size_t first_text(std::size_t line) const {
        std::size_t at = start(line);
        while (at < end(line) && (text[at] == ' ' || text[at] == '\t')) ++at;
        return at;
    }
    bool blank(std::size_t line) const { return first_text(line) == end(line); }
    bool comment(std::size_t line) const {
        return !tree.in_scalar[line] && first_text(line) < end(line) && text[first_text(line)] == '#';
    }
    std::size_t indent(std::size_t line) const { return first_text(line) - start(line); }
    std::size_t column(int key) const { return node(key).start - start(line_of(node(key).start)); }

    std::size_t colon_end(int key) const {
        std::size_t at = node(key).end;
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
        return at < text.size() && text[at] == ':' ? at + 1 : node(key).end;
    }

    std::size_t header_end(int key) const {
        std::size_t at = colon_end(key);
        std::size_t last = at;
        const std::size_t stop = end(line_of(node(key).start));
        for (;;) {
            std::size_t probe = last;
            while (probe < stop && text[probe] == ' ') ++probe;
            if (probe >= stop || (text[probe] != '&' && text[probe] != '!')) break;
            while (probe < stop && text[probe] != ' ' && text[probe] != '\t') ++probe;
            last = probe;
        }
        return std::max(at, last);
    }

    std::size_t entry_end(const Step& step) const {
        const YamlNode& value = node(step.value);
        return value.empty ? header_end(step.key) : std::max(value.owned_end, colon_end(step.key));
    }

    std::size_t last_line(const Step& step) const {
        const std::size_t end_byte = entry_end(step);
        return line_of(end_byte == 0 ? 0 : end_byte - 1);
    }

    void comment_out(std::size_t first, std::size_t last, std::size_t column, std::vector<Change>& changes) const {
        for (std::size_t line = first; line <= last && line < tree.line_count(); ++line) {
            if (blank(line) || comment(line)) continue;
            changes.push_back(
                {start(line) + std::min(column, indent(line)), start(line) + std::min(column, indent(line)), "# "});
        }
    }

    std::size_t extend_over_comments(std::size_t last, std::size_t parent_column, bool root) const {
        for (std::size_t line = last + 1; line < tree.line_count(); ++line) {
            if (blank(line)) continue;
            if (!comment(line)) break;
            if (root || indent(line) > parent_column) last = line;
        }
        return last;
    }
};

}

std::string QuotedScalar(std::string_view value) {
    if (IsPlainSafe(value)) return std::string(value);
    std::string out = "\"";
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto byte = static_cast<unsigned char>(value[i]);
        const auto next = [&](std::size_t ahead) {
            return i + ahead < value.size() ? static_cast<unsigned char>(value[i + ahead]) : 0U;
        };
        if (byte == '"' || byte == '\\') {
            out += '\\';
            out += static_cast<char>(byte);
        } else if (byte < 0x20 || byte == 0x7F) {
            out += Hex(byte);
        } else if (byte == 0xC2 && next(1) >= 0x80 && next(1) <= 0x9F) {
            out += Hex(static_cast<unsigned char>(next(1)));
            ++i;
        } else if (byte == 0xE2 && next(1) == 0x80 && (next(2) == 0xA8 || next(2) == 0xA9)) {
            out += next(2) == 0xA8 ? "\\L" : "\\P";
            i += 2;
        } else if (byte == 0xEF && next(1) == 0xBB && next(2) == 0xBF) {
            out += "\\uFEFF";
            i += 2;
        } else {
            out += static_cast<char>(byte);
        }
    }
    return out + "\"";
}

bool IsKnownConfigPath(std::string_view path) {
    static const std::set<std::string, std::less<>> known = [] {
        std::set<std::string, std::less<>> paths = {"version"};
        Settings settings;
        keys::Visit(settings, [&](std::string_view key, std::string_view, auto&, auto) {
            for (std::size_t dot = key.find('.'); dot != std::string_view::npos; dot = key.find('.', dot + 1)) {
                paths.insert(std::string(key.substr(0, dot)));
            }
            paths.insert(std::string(key));
        });
        for (std::string_view key : keys::kOtherOwnersKeys) {
            paths.insert(std::string(key.substr(0, key.find('.'))));
            paths.insert(std::string(key));
        }
        return paths;
    }();
    return known.contains(path);
}

}

namespace nightcap::config {
namespace {

struct Location {
    std::vector<Step> steps;
};

Result<Location> Locate(const Context& c, const Segments& segments, bool follow_aliases) {
    Location location;
    int current = c.tree.root;
    for (std::size_t i = 0; i < segments.size() && current >= 0; ++i) {
        while (follow_aliases && c.node(current).kind == Kind::kAlias) current = c.node(current).target;
        const YamlNode& mapping = c.node(current);
        if (mapping.kind != Kind::kMapping) break;
        const auto pair =
            std::ranges::find_if(mapping.pairs, [&](const auto& p) { return c.node(p.first).value == segments[i]; });
        if (pair == mapping.pairs.end()) break;
        location.steps.push_back({current, pair->first, pair->second});
        current = pair->second;
        if (!follow_aliases && i + 1 < segments.size() && c.node(current).kind == Kind::kAlias) {
            return fail(segments[i] + " is a YAML alias, and a key below an alias cannot be changed on its own");
        }
    }
    return location;
}

struct CommentedKey {
    std::size_t line;
    std::size_t name_column;
    std::size_t colon;
    std::string name;
    std::size_t indent() const { return name_column - 2; }
};

std::optional<CommentedKey> ReadCommentedKey(const Context& c, std::size_t line) {
    if (!c.comment(line)) return std::nullopt;
    const std::size_t stop = c.end(line);
    std::size_t at = c.first_text(line) + 1;
    if (at >= stop || c.text[at] != ' ') return std::nullopt;
    while (at < stop && c.text[at] == ' ') ++at;
    const std::size_t name = at;
    while (at < stop && IsKeyCharacter(c.text[at])) ++at;
    if (at == name || at >= stop || c.text[at] != ':') return std::nullopt;
    if (at + 1 < stop && c.text[at + 1] != ' ') return std::nullopt;
    return CommentedKey{line, name - c.start(line), at, std::string(c.text.substr(name, at - name))};
}

void ActiveKeys(const Context& c, int index, FlatPath& path, std::map<std::size_t, FlatPath>& out) {
    const YamlNode& mapping = c.node(index);
    if (mapping.kind != Kind::kMapping || mapping.flow) return;
    for (const auto& [key, value] : mapping.pairs) {
        path.push_back(c.node(key).value);
        const std::size_t line = c.line_of(c.node(key).start);
        if (c.first_text(line) == c.node(key).start) out[line] = path;
        ActiveKeys(c, value, path, out);
        path.pop_back();
    }
}

struct Record {
    std::size_t indent;
    FlatPath path;
    std::optional<CommentedKey> commented;
    std::size_t parent;
};

constexpr std::size_t kNoRecord = static_cast<std::size_t>(-1);

std::vector<CommentedKey> FindChain(const Context& c, const Segments& segments, std::size_t depth,
                                    std::size_t first_line, std::size_t last_line) {
    std::map<std::size_t, FlatPath> active;
    FlatPath scratch;
    if (c.tree.root >= 0) ActiveKeys(c, c.tree.root, scratch, active);
    std::vector<Record> records;
    std::vector<std::size_t> stack;
    if (depth > 0) {
        records.push_back({0, Prefix(segments, depth), std::nullopt, kNoRecord});
        stack.push_back(0);
    }
    const auto pop_to = [&](std::size_t indent) {
        while (stack.size() > (depth > 0 ? 1U : 0U) && records[stack.back()].indent >= indent) stack.pop_back();
    };
    for (std::size_t line = first_line; line <= last_line && line < c.tree.line_count(); ++line) {
        if (c.tree.in_scalar[line] || c.blank(line)) continue;
        if (const std::optional<CommentedKey> key = ReadCommentedKey(c, line)) {
            pop_to(key->indent());
            const std::size_t parent = stack.empty() ? kNoRecord : stack.back();
            FlatPath path = parent == kNoRecord ? FlatPath{} : records[parent].path;
            path.push_back(key->name);
            records.push_back({key->indent(), std::move(path), key, parent});
            stack.push_back(records.size() - 1);
        } else if (!c.comment(line)) {
            pop_to(c.indent(line));
            if (const auto found = active.find(line); found != active.end()) {
                records.push_back({c.indent(line), found->second, std::nullopt, kNoRecord});
                stack.push_back(records.size() - 1);
            }
        }
    }
    for (std::size_t j = depth; j < segments.size(); ++j) {
        if (!c.known(Joined(segments, j + 1))) return {};
    }
    std::vector<CommentedKey> chain;
    const auto search = [&](const auto& self, std::size_t j, std::size_t parent) -> bool {
        if (j == segments.size()) return true;
        const FlatPath wanted = Prefix(segments, j + 1);
        for (std::size_t index = 0; index < records.size(); ++index) {
            const Record& record = records[index];
            if (!record.commented || record.path != wanted || (j > depth && record.parent != parent)) continue;
            chain.push_back(*record.commented);
            if (self(self, j + 1, index)) return true;
            chain.pop_back();
        }
        return false;
    };
    if (!search(search, depth, kNoRecord)) return {};
    return chain;
}

std::size_t CommentedValueEnd(std::string_view text, std::size_t from, std::size_t to) {
    std::size_t at = from;
    while (at < to && text[at] == ' ') ++at;
    if (at < to && (text[at] == '"' || text[at] == '\'')) {
        const char quote = text[at++];
        while (at < to) {
            if (quote == '"' && text[at] == '\\') {
                at += 2;
            } else if (text[at] == quote) {
                if (quote == '\'' && at + 1 < to && text[at + 1] == '\'') {
                    at += 2;
                } else {
                    return at + 1;
                }
            } else {
                ++at;
            }
        }
        return to;
    }
    std::size_t stop = to;
    for (std::size_t i = at; i < to; ++i) {
        if (text[i] == '#' && i > from && (text[i - 1] == ' ' || text[i - 1] == '\t')) {
            stop = i;
            break;
        }
    }
    while (stop > from && (text[stop - 1] == ' ' || text[stop - 1] == '\t')) --stop;
    return stop;
}

std::vector<Change> Uncomment(const Context& c, const std::vector<CommentedKey>& chain, std::size_t first_column,
                              const std::string& scalar) {
    std::vector<Change> changes;
    const std::size_t base = chain.front().indent();
    for (std::size_t i = 0; i < chain.size(); ++i) {
        const CommentedKey& key = chain[i];
        const std::size_t line_start = c.start(key.line);
        const std::size_t column = first_column + (key.indent() - base);
        changes.push_back({line_start, line_start + key.name_column, std::string(column, ' ')});
        if (i + 1 == chain.size()) {
            const std::size_t value_end = CommentedValueEnd(c.text, key.colon + 1, c.end(key.line));
            changes.push_back({key.colon + 1, value_end, " " + scalar});
        }
    }
    return changes;
}

std::string FlowTail(const Segments& segments, std::size_t from, const std::string& scalar) {
    std::string tail = scalar;
    for (std::size_t i = segments.size(); i-- > from;) {
        tail = segments[i] + ": " + tail;
        if (i > from) tail = "{" + tail + "}";
    }
    return tail;
}

std::string BlockLines(const Segments& segments, std::size_t from, std::size_t column, const std::string& scalar,
                       const std::string& eol) {
    std::string lines;
    for (std::size_t i = from; i < segments.size(); ++i) {
        lines += std::string(column + 2 * (i - from), ' ') + segments[i] + ":";
        if (i + 1 == segments.size()) lines += " " + scalar;
        lines += eol;
    }
    return lines;
}

}
}

namespace nightcap::config {
namespace {

void StripFinalBlockScalar(const Context& c, std::vector<Change>& changes) {
    std::size_t content_end = c.text.size();
    while (content_end > 0 && (c.text[content_end - 1] == ' ' || c.text[content_end - 1] == '\t')) --content_end;
    for (const YamlNode& node : c.tree.nodes) {
        if (!node.block_scalar || node.end != content_end) continue;
        if (std::ranges::any_of(changes, [&](const Change& change) {
                return change.start <= node.content_start && node.content_start < change.end;
            })) {
            continue;
        }
        std::size_t at = node.content_start + 1;
        std::size_t plus = std::string_view::npos;
        bool minus = false;
        while (at < c.text.size() &&
               (c.text[at] == '+' || c.text[at] == '-' || (c.text[at] >= '0' && c.text[at] <= '9'))) {
            if (c.text[at] == '+') plus = at;
            if (c.text[at] == '-') minus = true;
            ++at;
        }
        if (plus != std::string_view::npos) {
            changes.push_back({plus, plus + 1, "-"});
        } else if (!minus) {
            changes.push_back({node.content_start + 1, node.content_start + 1, "-"});
        }
    }
}

bool UnderPrefix(const FlatPath& path, const Segments& segments, std::size_t count) {
    return path.size() >= count &&
           std::equal(segments.begin(), segments.begin() + static_cast<std::ptrdiff_t>(count), path.begin());
}

bool Intermediate(const FlatPath& path, const Segments& segments) {
    return path.size() < segments.size() && UnderPrefix(path, segments, path.size());
}

struct Verified {
    std::string text;
    std::shared_ptr<const YamlTree> tree;
};

Result<Verified> Verify(const FlatValues& before, std::string text, const Segments& segments,
                        const std::optional<std::string>& value, std::size_t made_way) {
    Result<YamlTree> parsed = ParseYamlTree(text);
    if (!parsed) return fail("the edit would leave the file unreadable");
    Result<FlatValues> after = FlattenTree(*parsed);
    if (!after) return fail("the edit would leave the file unreadable");
    FlatValues expected = before;
    std::erase_if(expected, [&](const auto& entry) {
        return Intermediate(entry.first, segments) || UnderPrefix(entry.first, segments, segments.size()) ||
               (made_way > 0 && UnderPrefix(entry.first, segments, made_way));
    });
    if (value) expected[FlatPath(segments.begin(), segments.end())] = *value;
    std::erase_if(*after, [&](const auto& entry) { return Intermediate(entry.first, segments); });
    if (*after != expected) return fail("the edit would change other settings");
    return Verified{std::move(text), std::make_shared<const YamlTree>(std::move(*parsed))};
}

struct Plan {
    std::vector<Change> changes;
    std::size_t made_way = 0;
};

std::vector<Plan> PlanAbsent(const Context& c, const Location& location, const Segments& segments,
                             const std::string& scalar) {
    const std::size_t depth = location.steps.size();
    const int container = depth == 0 ? c.tree.root : location.steps.back().value;
    const YamlNode* node = container >= 0 ? &c.node(container) : nullptr;
    const bool mapping = node != nullptr && node->kind == Kind::kMapping;
    const auto replace_value = [&](std::string text) -> Change {
        const Step& step = location.steps.back();
        if (node->empty) return {c.header_end(step.key), c.header_end(step.key), " " + text};
        const std::size_t from = node->kind == Kind::kAlias ? node->start : node->content_start;
        return {from, node->end, std::move(text)};
    };
    if (depth > 0 && !mapping && c.node(location.steps.back().mapping).flow) {
        return {Plan{{replace_value("{" + FlowTail(segments, depth, scalar) + "}")}, depth}};
    }
    if (mapping && node->flow) {
        const std::string tail = FlowTail(segments, depth, scalar);
        if (node->pairs.empty()) return {Plan{{{node->close, node->close, tail}}, 0}};
        const auto& [key, value] = node->pairs.back();
        const std::size_t at = c.entry_end({container, key, value});
        return {Plan{{{at, at, ", " + tail}}, 0}};
    }
    Plan add;
    std::size_t column = 0;
    std::size_t last = c.tree.line_count() - 1;
    std::optional<std::size_t> region_first;
    bool uncommentable = true;
    std::size_t first_column = 0;
    if (depth > 0) {
        const Step& step = location.steps.back();
        const std::size_t key_column = c.column(step.key);
        const std::size_t key_line = c.line_of(c.node(step.key).start);
        if (mapping) {
            column = c.column(node->pairs.front().first);
            first_column = column;
            last = c.extend_over_comments(c.last_line(step), key_column, false);
        } else if (node->empty) {
            column = key_column + 2;
            last = c.extend_over_comments(key_line, key_column, false);
        } else {
            uncommentable = false;
            add.made_way = depth;
            if (node->kind == Kind::kSequence && !node->flow) {
                c.comment_out(key_line + 1, c.last_line(step), static_cast<std::size_t>(-1), add.changes);
            } else {
                add.changes.push_back(replace_value(""));
            }
            column = key_column + 2;
            last = c.extend_over_comments(c.last_line(step), key_column, false);
        }
        region_first = key_line + 1;
        if (!mapping) first_column = column;
    } else {
        region_first = 0;
        if (mapping) column = c.column(node->pairs.front().first);
        if (mapping) last = c.extend_over_comments(c.line_of(node->owned_end == 0 ? 0 : node->owned_end - 1), 0, true);
        first_column = column;
    }
    std::vector<Plan> plans;
    if (uncommentable) {
        const std::vector<CommentedKey> chain = FindChain(c, segments, depth, *region_first, last);
        if (!chain.empty()) {
            std::size_t first = first_column;
            if (!mapping && depth > 0) {
                const std::size_t key_column = c.column(location.steps.back().key);
                first = chain.front().indent() > key_column ? chain.front().indent() : key_column + 2;
            }
            plans.push_back(Plan{Uncomment(c, chain, first, scalar), 0});
        }
    }
    std::string lines = BlockLines(segments, depth, column, scalar, c.tree.line_ending);
    std::size_t at = last + 1 < c.tree.line_count() ? c.start(last + 1) : c.text.size();
    if (at == c.text.size() && c.start(c.tree.line_count() - 1) < c.text.size()) {
        lines = c.tree.line_ending + lines;
        StripFinalBlockScalar(c, add.changes);
    }
    add.changes.push_back({at, at, std::move(lines)});
    plans.push_back(std::move(add));
    return plans;
}

std::vector<Plan> PlanPresent(const Context& c, const Step& step, const std::string& scalar) {
    const YamlNode& value = c.node(step.value);
    Plan plan;
    if (value.kind == Kind::kAlias) {
        plan.changes.push_back({value.start, value.end, scalar});
    } else if (value.empty) {
        plan.changes.push_back({c.header_end(step.key), c.header_end(step.key), " " + scalar});
    } else if (value.kind == Kind::kScalar || value.flow) {
        plan.changes.push_back({value.content_start, value.end, scalar});
    } else {
        const std::size_t key_line = c.line_of(c.node(step.key).start);
        c.comment_out(key_line + 1, c.last_line(step), static_cast<std::size_t>(-1), plan.changes);
        plan.changes.push_back({c.header_end(step.key), c.header_end(step.key), " " + scalar});
    }
    return {std::move(plan)};
}

}
}

namespace nightcap::config {
namespace {

Result<Verified> TryPlans(const Context& c, const FlatValues& before, std::vector<Plan> plans, const Segments& segments,
                          const std::optional<std::string>& value) {
    Error last{"the edit would change other settings"};
    for (Plan& plan : plans) {
        Result<std::string> edited = ApplyChanges(c.text, std::move(plan.changes));
        if (!edited) return std::unexpected(edited.error());
        Result<Verified> verified = Verify(before, std::move(*edited), segments, value, plan.made_way);
        if (verified) return verified;
        last = verified.error();
    }
    return std::unexpected(last);
}

std::vector<Plan> PlanUnset(const Context& c, const Location& location) {
    const Step& step = location.steps.back();
    const YamlNode& mapping = c.node(step.mapping);
    Plan plan;
    if (mapping.flow) {
        const auto& pairs = mapping.pairs;
        const auto index = static_cast<std::size_t>(
            std::ranges::find_if(pairs, [&](const auto& p) { return p.first == step.key; }) - pairs.begin());
        std::size_t from = c.node(step.key).start;
        std::size_t to = c.entry_end(step);
        if (index + 1 < pairs.size()) {
            to = c.node(pairs[index + 1].first).start;
        } else if (index > 0) {
            from = c.entry_end({step.mapping, pairs[index - 1].first, pairs[index - 1].second});
        } else {
            while (to < mapping.close && (c.text[to] == ' ' || c.text[to] == ',' || c.text[to] == '\t' ||
                                          c.text[to] == '\n' || c.text[to] == '\r')) {
                ++to;
            }
        }
        plan.changes.push_back({from, to, ""});
        return {std::move(plan)};
    }
    const std::size_t key_line = c.line_of(c.node(step.key).start);
    c.comment_out(key_line, c.last_line(step), c.column(step.key), plan.changes);
    for (std::size_t i = location.steps.size() - 1; i >= 1; --i) {
        const YamlNode& inner = c.node(location.steps[i].mapping);
        const Step& up = location.steps[i - 1];
        if (inner.flow || inner.pairs.size() != 1 || c.node(up.mapping).flow) break;
        const std::size_t at = c.node(up.key).start;
        plan.changes.push_back({at, at, "# "});
    }
    return {std::move(plan)};
}

std::string Prefixed(std::string_view verb, std::string_view key, const std::string& reason) {
    return "cannot " + std::string(verb) + " " + std::string(key) + ": " + reason;
}

}

YamlDocument::YamlDocument(std::string text, KnownKey known, std::shared_ptr<const YamlTree> tree)
    : text_(std::move(text)), known_(known), tree_(std::move(tree)) {}

Result<YamlDocument> YamlDocument::Parse(std::string text, KnownKey known) {
    NIGHTCAP_TRY(tree, ParseYamlTree(text));
    NIGHTCAP_TRY_VOID(FlattenTree(tree));
    return YamlDocument(std::move(text), known, std::make_shared<const YamlTree>(std::move(tree)));
}

Result<std::optional<std::string>> YamlDocument::get(std::string_view key) const {
    const std::optional<Segments> segments = SplitKey(key);
    if (!segments) return fail(Prefixed("read", key, "the key is not a dotted list of names"));
    const Context c{text_, *tree_, known_};
    NIGHTCAP_TRY(location, Locate(c, *segments, true));
    if (location.steps.size() < segments->size()) return std::optional<std::string>();
    int value = location.steps.back().value;
    while (c.node(value).kind == Kind::kAlias) value = c.node(value).target;
    const YamlNode& node = c.node(value);
    if (node.kind != Kind::kScalar || IsNullScalar(node)) return std::optional<std::string>();
    return std::optional<std::string>(node.value);
}

Result<void> YamlDocument::apply_one(const Edit& edit) {
    const std::optional<Segments> segments = SplitKey(edit.key);
    if (!segments) return fail(Prefixed("change", edit.key, "the key is not a dotted list of names"));
    const Context c{text_, *tree_, known_};
    const auto failed = [&](const Error& error) { return fail(Prefixed("change", edit.key, error.message)); };
    Result<Location> location = Locate(c, *segments, false);
    if (!location) return failed(location.error());
    Result<FlatValues> before = FlattenTree(*tree_);
    if (!before) return failed(before.error());
    std::vector<Plan> plans;
    if (edit.value) {
        const std::string scalar = QuotedScalar(*edit.value);
        if (location->steps.size() == segments->size()) {
            const YamlNode& value = c.node(location->steps.back().value);
            if (value.kind == Kind::kScalar && !IsNullScalar(value) && value.value == *edit.value) return {};
            plans = PlanPresent(c, location->steps.back(), scalar);
        } else {
            plans = PlanAbsent(c, *location, *segments, scalar);
        }
    } else {
        if (location->steps.size() < segments->size()) return {};
        plans = PlanUnset(c, *location);
    }
    Result<Verified> verified = TryPlans(c, *before, std::move(plans), *segments, edit.value);
    if (!verified) return failed(verified.error());
    text_ = std::move(verified->text);
    tree_ = std::move(verified->tree);
    return {};
}

Result<void> YamlDocument::set(std::string_view key, std::string_view value) {
    return apply_one(Edit{std::string(key), std::string(value)});
}

Result<void> YamlDocument::unset(std::string_view key) { return apply_one(Edit{std::string(key), std::nullopt}); }

Result<void> YamlDocument::apply(std::span<const Edit> edits) {
    YamlDocument working = *this;
    for (const Edit& edit : edits) NIGHTCAP_TRY_VOID(working.apply_one(edit));
    *this = std::move(working);
    return {};
}

KeyValue GetConfigValue(std::string_view text, std::string_view key) {
    Result<YamlDocument> document = YamlDocument::Parse(std::string(text));
    if (!document) return {false, {}, Prefixed("read", key, document.error().message)};
    Result<std::optional<std::string>> value = document->get(key);
    if (!value) return {false, {}, value.error().message};
    if (!*value) return {};
    return {true, std::move(**value), {}};
}

TextEdit ApplyConfigEdits(std::string_view text, std::span<const Edit> edits) {
    Result<YamlDocument> document = YamlDocument::Parse(std::string(text));
    if (!document) {
        return {
            {},
            Prefixed("change", edits.empty() ? std::string_view() : std::string_view(edits.front().key),
                     document.error().message)};
    }
    if (Result<void> applied = document->apply(edits); !applied) return {{}, applied.error().message};
    return {document->text(), {}};
}

TextEdit SetConfigString(std::string_view text, std::string_view key, std::string_view value) {
    const Edit edit{std::string(key), std::string(value)};
    return ApplyConfigEdits(text, std::span(&edit, 1));
}

TextEdit UnsetConfigValue(std::string_view text, std::string_view key) {
    const Edit edit{std::string(key), std::nullopt};
    return ApplyConfigEdits(text, std::span(&edit, 1));
}

}
