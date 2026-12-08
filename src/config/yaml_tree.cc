// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "yaml_tree.h"

#include <yaml.h>

#include <algorithm>
#include <memory>
#include <set>
#include <unordered_map>

namespace nightcap::config {
namespace {

constexpr std::size_t kMaximumVisits = 100000;

std::size_t BreakWidth(std::string_view text, std::size_t at) {
    const auto byte = [&](std::size_t i) { return i < text.size() ? static_cast<unsigned char>(text[i]) : 0U; };
    if (byte(at) == '\n') return 1;
    if (byte(at) == '\r') return byte(at + 1) == '\n' ? 2 : 1;
    if (byte(at) == 0xC2 && byte(at + 1) == 0x85) return 2;
    if (byte(at) == 0xE2 && byte(at + 1) == 0x80 && (byte(at + 2) == 0xA8 || byte(at + 2) == 0xA9)) return 3;
    return 0;
}

void IndexLines(std::string_view text, YamlTree& tree) {
    std::size_t at = tree.bom;
    tree.line_starts.push_back(at);
    bool first_break = true;
    while (at < text.size()) {
        const std::size_t width = BreakWidth(text, at);
        if (width == 0) {
            ++at;
            continue;
        }
        if (first_break) {
            tree.line_ending = std::string(text.substr(at, width));
            first_break = false;
        }
        tree.line_ends.push_back(at);
        at += width;
        tree.line_starts.push_back(at);
    }
    tree.line_ends.push_back(text.size());
    tree.in_scalar.assign(tree.line_starts.size(), false);
}

std::size_t ByteAt(std::string_view text, const YamlTree& tree, const yaml_mark_t& mark) {
    if (mark.line >= tree.line_starts.size()) return text.size();
    std::size_t at = tree.line_starts[mark.line];
    const std::size_t end = tree.line_ends[mark.line];
    for (std::size_t column = 0; column < mark.column && at < end; ++column) {
        ++at;
        while (at < end && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) ++at;
    }
    return at;
}

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::size_t SkipProperties(std::string_view text, std::size_t at, std::size_t end) {
    while (at < end && (text[at] == '&' || text[at] == '!')) {
        while (at < end && !IsSpace(text[at])) ++at;
        while (at < end && IsSpace(text[at])) ++at;
    }
    return at;
}

std::size_t TrimBack(std::string_view text, std::size_t start, std::size_t end) {
    while (end > start) {
        const unsigned char c = static_cast<unsigned char>(text[end - 1]);
        if (IsSpace(static_cast<char>(c))) {
            --end;
        } else if (c == 0x85 && end - 1 > start && static_cast<unsigned char>(text[end - 2]) == 0xC2) {
            end -= 2;
        } else if ((c == 0xA8 || c == 0xA9) && end - 2 > start && static_cast<unsigned char>(text[end - 2]) == 0x80 &&
                   static_cast<unsigned char>(text[end - 3]) == 0xE2) {
            end -= 3;
        } else {
            break;
        }
    }
    return end;
}

std::string Located(std::string reason, std::size_t line) { return reason + " on line " + std::to_string(line + 1); }

struct Builder {
    std::string_view text;
    YamlTree& tree;
    std::vector<int> open;
    std::vector<int> pending_key;
    std::vector<std::set<std::string>> seen;
    std::unordered_map<std::string, int> anchors;
    int documents = 0;

    int Add(YamlNode node) {
        tree.nodes.push_back(std::move(node));
        return static_cast<int>(tree.nodes.size()) - 1;
    }

    Result<void> Attach(int index, std::size_t line) {
        if (open.empty()) {
            if (tree.root >= 0) return fail("the file holds more than one YAML document");
            tree.root = index;
            return {};
        }
        YamlNode& parent = tree.nodes[static_cast<std::size_t>(open.back())];
        if (parent.kind == YamlNode::Kind::kSequence) {
            parent.items.push_back(index);
            return {};
        }
        int& key = pending_key.back();
        if (key >= 0) {
            parent.pairs.emplace_back(key, index);
            key = -1;
            return {};
        }
        const YamlNode& node = tree.nodes[static_cast<std::size_t>(index)];
        if (node.kind != YamlNode::Kind::kScalar) return fail(Located("the file has a key that is not a name", line));
        if (node.plain && node.value == "<<") return fail(Located("the file uses a YAML merge key (<<)", line));
        if (!seen.back().insert(node.value).second) {
            return fail(Located("the key " + node.value + " is set twice, again", line));
        }
        key = index;
        return {};
    }

    void Open(int index) {
        open.push_back(index);
        pending_key.push_back(-1);
        seen.emplace_back();
    }

    void Close() {
        open.pop_back();
        pending_key.pop_back();
        seen.pop_back();
    }

    void Anchor(const yaml_char_t* anchor, int index) {
        if (anchor != nullptr) anchors[reinterpret_cast<const char*>(anchor)] = index;
    }

    Result<void> Event(const yaml_event_t& event);
};

}

namespace {

void MarkScalarLines(YamlTree& tree, std::size_t from, std::size_t to) {
    if (to <= from) return;
    const std::size_t first = tree.line_of(from);
    const std::size_t last = tree.line_of(to - 1);
    for (std::size_t line = first + 1; line <= last; ++line) tree.in_scalar[line] = true;
}

}

Result<void> Builder::Event(const yaml_event_t& event) {
    const std::size_t start = ByteAt(text, tree, event.start_mark);
    const std::size_t end = std::max(start, ByteAt(text, tree, event.end_mark));
    const std::size_t line = event.start_mark.line;
    YamlNode node;
    node.start = start;
    node.content_start = start;
    node.end = end;
    node.owned_end = end;
    switch (event.type) {
    case YAML_STREAM_START_EVENT:
    case YAML_STREAM_END_EVENT:
    case YAML_DOCUMENT_END_EVENT:
    case YAML_NO_EVENT: return {};
    case YAML_DOCUMENT_START_EVENT:
        if (documents++ > 0) return fail("the file holds more than one YAML document");
        return {};
    case YAML_SCALAR_EVENT: {
        const auto& scalar = event.data.scalar;
        node.kind = YamlNode::Kind::kScalar;
        node.value.assign(reinterpret_cast<const char*>(scalar.value), scalar.length);
        node.plain = scalar.style == YAML_PLAIN_SCALAR_STYLE;
        node.block_scalar = scalar.style == YAML_LITERAL_SCALAR_STYLE || scalar.style == YAML_FOLDED_SCALAR_STYLE;
        node.content_start = SkipProperties(text, start, end);
        node.empty = node.plain && node.value.empty() && node.content_start >= end;
        if (node.block_scalar) {
            std::size_t header = node.content_start + 1;
            while (header < end && text[header] != '\n' && text[header] != '\r' && text[header] != ' ' &&
                   text[header] != '#') {
                if (text[header] == '+') node.keep_chomping = true;
                ++header;
            }
            node.end = TrimBack(text, node.content_start, end);
            node.owned_end = node.keep_chomping ? end : node.end;
        }
        if (!node.empty) MarkScalarLines(tree, node.content_start, node.owned_end);
        const int index = Add(std::move(node));
        Anchor(scalar.anchor, index);
        return Attach(index, line);
    }
    case YAML_ALIAS_EVENT: {
        const std::string name = reinterpret_cast<const char*>(event.data.alias.anchor);
        const auto found = anchors.find(name);
        if (found == anchors.end())
            return fail(Located("the file uses the alias *" + name + " before defining it", line));
        if (std::ranges::find(open, found->second) != open.end()) {
            return fail(Located("an alias in the file names the section it is in", line));
        }
        node.kind = YamlNode::Kind::kAlias;
        node.target = found->second;
        const int index = Add(std::move(node));
        return Attach(index, line);
    }
    case YAML_MAPPING_START_EVENT:
    case YAML_SEQUENCE_START_EVENT: {
        const bool mapping = event.type == YAML_MAPPING_START_EVENT;
        node.kind = mapping ? YamlNode::Kind::kMapping : YamlNode::Kind::kSequence;
        node.flow = mapping ? event.data.mapping_start.style == YAML_FLOW_MAPPING_STYLE
                            : event.data.sequence_start.style == YAML_FLOW_SEQUENCE_STYLE;
        node.content_start = SkipProperties(text, start, text.size());
        const int index = Add(std::move(node));
        Anchor(mapping ? event.data.mapping_start.anchor : event.data.sequence_start.anchor, index);
        NIGHTCAP_TRY_VOID(Attach(index, line));
        Open(index);
        return {};
    }
    case YAML_MAPPING_END_EVENT:
    case YAML_SEQUENCE_END_EVENT: {
        YamlNode& closed = tree.nodes[static_cast<std::size_t>(open.back())];
        if (closed.flow) {
            closed.close = start;
            closed.end = end;
            closed.owned_end = end;
            MarkScalarLines(tree, closed.start, closed.end);
        }
        Close();
        return {};
    }
    }
    return {};
}

std::size_t YamlTree::line_of(std::size_t byte) const {
    const auto after = std::upper_bound(line_starts.begin(), line_starts.end(), byte);
    return after == line_starts.begin() ? 0 : static_cast<std::size_t>(after - line_starts.begin()) - 1;
}

bool IsNullScalar(const YamlNode& node) {
    return node.kind == YamlNode::Kind::kScalar && node.plain &&
           (node.value.empty() || node.value == "~" || node.value == "null");
}

namespace {

void CloseBlockCollections(YamlTree& tree) {
    for (std::size_t index = tree.nodes.size(); index-- > 0;) {
        YamlNode& node = tree.nodes[index];
        if (node.flow || (node.kind != YamlNode::Kind::kMapping && node.kind != YamlNode::Kind::kSequence)) continue;
        const auto widen = [&](int child) {
            const YamlNode& inner = tree.nodes[static_cast<std::size_t>(child)];
            if (inner.empty) return;
            node.end = std::max(node.end, inner.end);
            node.owned_end = std::max(node.owned_end, inner.owned_end);
        };
        node.end = node.owned_end = node.start;
        for (const auto& [key, value] : node.pairs) {
            widen(key);
            widen(value);
        }
        for (int item : node.items) widen(item);
    }
}

Result<void> CheckIndentation(std::string_view text, const YamlTree& tree) {
    for (std::size_t line = 0; line < tree.line_count(); ++line) {
        if (tree.in_scalar[line]) continue;
        std::size_t at = tree.line_starts[line];
        bool tab = false;
        while (at < tree.line_ends[line] && (text[at] == ' ' || text[at] == '\t')) tab |= text[at++] == '\t';
        if (tab && at < tree.line_ends[line] && text[at] != '#') return fail(Located("a tab indents the file", line));
    }
    return {};
}

}

Result<YamlTree> ParseYamlTree(std::string_view text) {
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) return fail("the file is not UTF-8");
    YamlTree tree;
    if (text.starts_with("\xEF\xBB\xBF")) tree.bom = 3;
    IndexLines(text, tree);
    yaml_parser_t parser;
    if (yaml_parser_initialize(&parser) == 0) return fail("out of memory");
    const std::unique_ptr<yaml_parser_t, decltype(&yaml_parser_delete)> guard(&parser, &yaml_parser_delete);
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char*>(text.data()), text.size());
    Builder builder{text, tree, {}, {}, {}, {}, 0};
    for (bool done = false; !done;) {
        yaml_event_t event;
        if (yaml_parser_parse(&parser, &event) == 0) {
            std::string reason = "the file is not valid YAML";
            if (parser.problem != nullptr) reason += ": " + Located(parser.problem, parser.problem_mark.line);
            return fail(reason);
        }
        done = event.type == YAML_STREAM_END_EVENT;
        Result<void> handled = builder.Event(event);
        yaml_event_delete(&event);
        if (!handled) return std::unexpected(handled.error());
    }
    CloseBlockCollections(tree);
    if (tree.root >= 0) {
        const YamlNode& root = tree.nodes[static_cast<std::size_t>(tree.root)];
        if (root.kind != YamlNode::Kind::kMapping && !IsNullScalar(root)) {
            return fail("the top level of the file is not a list of settings");
        }
    }
    NIGHTCAP_TRY_VOID(CheckIndentation(text, tree));
    return tree;
}

namespace {

Result<void> Walk(const YamlTree& tree, int index, FlatPath& path, FlatValues& out, std::size_t& visits) {
    if (++visits > kMaximumVisits) return fail("the file's aliases repeat too much of it");
    const YamlNode& node = tree.nodes[static_cast<std::size_t>(index)];
    switch (node.kind) {
    case YamlNode::Kind::kAlias: return Walk(tree, node.target, path, out, visits);
    case YamlNode::Kind::kScalar: out[path] = node.value; return {};
    case YamlNode::Kind::kMapping:
        if (node.pairs.empty()) out[path] = "\x1e{}";
        for (const auto& [key, value] : node.pairs) {
            path.push_back(tree.nodes[static_cast<std::size_t>(key)].value);
            NIGHTCAP_TRY_VOID(Walk(tree, value, path, out, visits));
            path.pop_back();
        }
        return {};
    case YamlNode::Kind::kSequence:
        if (node.items.empty()) out[path] = "\x1e[]";
        for (std::size_t i = 0; i < node.items.size(); ++i) {
            path.push_back("\x1e" + std::to_string(i));
            NIGHTCAP_TRY_VOID(Walk(tree, node.items[i], path, out, visits));
            path.pop_back();
        }
        return {};
    }
    return {};
}

}

Result<FlatValues> FlattenTree(const YamlTree& tree) {
    FlatValues out;
    if (tree.root < 0 || IsNullScalar(tree.nodes[static_cast<std::size_t>(tree.root)])) return out;
    FlatPath path;
    std::size_t visits = 0;
    NIGHTCAP_TRY_VOID(Walk(tree, tree.root, path, out, visits));
    return out;
}

}
