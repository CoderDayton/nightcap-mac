// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads a compiled keyed-archive nib: custom objects, windows, custom views
// and outlet connections. Menus, actions and layout data are skipped.

#include <sys/stat.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>

#include "foundation/fnd_string.h"
#include "ak.h"
#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin::ak {

namespace {

struct Node {
    enum class Kind { kOther, kInt, kReal, kString, kUid, kArray, kDict } kind = Kind::kOther;
    std::int64_t integer = 0;
    double real = 0;
    std::string text;
    std::vector<std::size_t> refs;  // array elements, or keys then values for a dict
};

class Plist {
public:
    bool parse(const std::string& data) {
        data_ = data;
        if (data_.size() < 40 || data_.compare(0, 8, "bplist00") != 0) return false;
        const auto* trailer = reinterpret_cast<const unsigned char*>(data_.data()) + data_.size() - 32;
        offset_size_ = trailer[6];
        ref_size_ = trailer[7];
        const std::uint64_t count = be(trailer + 8, 8), table = be(trailer + 24, 8);
        if (offset_size_ == 0 || ref_size_ == 0 || table + count * offset_size_ > data_.size()) return false;
        nodes_.assign(count, Node{});
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::uint64_t at = be(bytes() + table + i * offset_size_, offset_size_);
            if (at >= data_.size() || !read(at, nodes_[i])) return false;
        }
        root_ = static_cast<std::size_t>(be(trailer + 16, 8));
        return root_ < nodes_.size();
    }

    const Node& node(std::size_t i) const { return nodes_[i]; }
    std::size_t size() const { return nodes_.size(); }
    std::size_t root() const { return root_; }

    std::optional<std::size_t> get(std::size_t dict, const char* key) const {
        const Node& d = nodes_[dict];
        if (d.kind != Node::Kind::kDict) return std::nullopt;
        const std::size_t n = d.refs.size() / 2;
        for (std::size_t i = 0; i < n; ++i) {
            if (nodes_[d.refs[i]].kind == Node::Kind::kString && nodes_[d.refs[i]].text == key) return d.refs[n + i];
        }
        return std::nullopt;
    }

private:
    const unsigned char* bytes() const { return reinterpret_cast<const unsigned char*>(data_.data()); }
    static std::uint64_t be(const unsigned char* p, std::size_t n) {
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i) v = v << 8 | p[i];
        return v;
    }

    bool length(std::uint64_t& at, unsigned nibble, std::uint64_t& out) {
        if (nibble != 0xf) {
            out = nibble;
            return true;
        }
        if (at >= data_.size() || (bytes()[at] >> 4) != 1) return false;
        const std::size_t width = std::size_t{1} << (bytes()[at] & 0xf);
        if (at + 1 + width > data_.size()) return false;
        out = be(bytes() + at + 1, width);
        at += 1 + width;
        return true;
    }

    bool read(std::uint64_t at, Node& node) {
        const unsigned marker = bytes()[at++];
        const unsigned high = marker >> 4, low = marker & 0xf;
        std::uint64_t n = 0;
        switch (high) {
        case 0x1: {
            const std::size_t width = std::size_t{1} << low;
            if (at + width > data_.size()) return false;
            node.kind = Node::Kind::kInt;
            node.integer = static_cast<std::int64_t>(be(bytes() + at, width));
            return true;
        }
        case 0x2: node.kind = Node::Kind::kReal; return true;
        case 0x5:
            if (!length(at, low, n) || at + n > data_.size()) return false;
            node.kind = Node::Kind::kString;
            node.text = data_.substr(at, n);
            return true;
        case 0x6: {
            if (!length(at, low, n) || at + n * 2 > data_.size()) return false;
            std::u16string units;
            for (std::uint64_t i = 0; i < n; ++i) units.push_back(static_cast<char16_t>(be(bytes() + at + i * 2, 2)));
            node.kind = Node::Kind::kString;
            node.text = fnd::to8(units);
            return true;
        }
        case 0x8:
            node.kind = Node::Kind::kUid;
            node.integer = static_cast<std::int64_t>(be(bytes() + at, low + 1));
            return true;
        case 0xa:
        case 0xd: {
            if (!length(at, low, n)) return false;
            const std::uint64_t refs = high == 0xd ? n * 2 : n;
            if (at + refs * ref_size_ > data_.size()) return false;
            node.kind = high == 0xd ? Node::Kind::kDict : Node::Kind::kArray;
            for (std::uint64_t i = 0; i < refs; ++i)
                node.refs.push_back(static_cast<std::size_t>(be(bytes() + at + i * ref_size_, ref_size_)));
            return true;
        }
        default: return true;
        }
    }

    std::string data_;
    std::vector<Node> nodes_;
    std::size_t offset_size_ = 0, ref_size_ = 0, root_ = 0;
};

class Nib {
public:
    Nib(const Plist& plist, Id app) : plist_(plist), app_(app) {}

    bool load() {
        const auto objects = plist_.get(plist_.root(), "$objects");
        if (!objects) return false;
        objects_ = plist_.node(*objects).refs;
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            const std::string name = class_name(i);
            if (name == "NSNibOutletConnector") connectors_.push_back(i);
        }
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            const std::string name = class_name(i);
            if (name == "NSCustomObject" || name == "NSWindowTemplate") create(i);
        }
        for (std::size_t connector : connectors_) connect(connector);
        return true;
    }

private:
    const Node& at(std::size_t object) const { return plist_.node(objects_[object]); }
    std::size_t dereference(std::size_t node) const {
        const Node& n = plist_.node(node);
        return n.kind == Node::Kind::kUid ? static_cast<std::size_t>(n.integer) : SIZE_MAX;
    }
    std::optional<std::size_t> field(std::size_t object, const char* key) const {
        const auto value = plist_.get(objects_[object], key);
        if (!value) return std::nullopt;
        const std::size_t target = dereference(*value);
        return target == SIZE_MAX ? value : std::optional<std::size_t>(target);
    }
    std::string string_field(std::size_t object, const char* key) const {
        const auto value = plist_.get(objects_[object], key);
        if (!value) return {};
        const Node& n = plist_.node(*value);
        if (n.kind == Node::Kind::kString) return n.text;
        if (n.kind == Node::Kind::kUid && static_cast<std::size_t>(n.integer) < objects_.size()) {
            const Node& target = at(static_cast<std::size_t>(n.integer));
            if (target.kind == Node::Kind::kString) return target.text;
        }
        return {};
    }
    std::int64_t int_field(std::size_t object, const char* key) const {
        const auto value = plist_.get(objects_[object], key);
        return value ? plist_.node(*value).integer : 0;
    }
    std::string class_name(std::size_t object) const {
        if (at(object).kind != Node::Kind::kDict) return {};
        const auto cls = field(object, "$class");
        return cls ? string_field(*cls, "$classname") : std::string();
    }

    Id create(std::size_t object) {
        if (const auto it = made_.find(object); it != made_.end()) return it->second;
        const std::string kind = class_name(object);
        Id result = nullptr;
        if (kind == "NSCustomObject") {
            const std::string name = string_field(object, "NSClassName");
            if (name == "NSApplication") {
                result = app_;
            } else if (Class cls = objc::class_named(name.c_str());
                       cls != nullptr && name != "NSObject" && name != "NSFontManager") {
                result = msg(cmsg(cls, "alloc"), "init");
            }
        } else if (kind == "NSWindowTemplate") {
            result = make_window(object);
        } else if (kind == "NSCustomView" || kind == "NSView") {
            result = make_view(object);
        }
        made_[object] = result;
        return result;
    }

    static bool parse_size(const std::string& text, double& w, double& h) {
        return std::sscanf(text.c_str(), "{%lf, %lf}", &w, &h) == 2;
    }

    Id make_view(std::size_t object) {
        std::string name = string_field(object, "NSClassName");
        Class cls = name.empty() ? objc::class_named("NSView") : objc::class_named(name.c_str());
        if (cls == nullptr) cls = objc::class_named("NSView");
        double w = 0, h = 0;
        parse_size(string_field(object, "NSFrameSize"), w, h);
        Id view = msg(cmsg(cls, "alloc"), "initWithFrame:", rect_of(0, 0, w, h));
        // NSvFlags: the autoresizing mask in the low six bits, 0x100 for
        // autoresizesSubviews.
        if (field(object, "NSvFlags")) {
            const auto flags = static_cast<std::uint64_t>(int_field(object, "NSvFlags"));
            msg<void>(view, "setAutoresizingMask:", flags & 0x3f);
            msg<void>(view, "setAutoresizesSubviews:", static_cast<signed char>((flags & 0x100) != 0));
        }
        if (const auto subs = field(object, "NSSubviews")) {
            const auto list = plist_.get(objects_[*subs], "NS.objects");
            if (list) {
                for (std::size_t ref : plist_.node(*list).refs) {
                    const std::size_t target = dereference(ref);
                    if (target == SIZE_MAX) continue;
                    if (Id sub = create(target)) msg<void>(view, "addSubview:", sub);
                }
            }
        }
        return view;
    }

    Id make_window(std::size_t object) {
        const std::string name = string_field(object, "NSWindowClass");
        Class cls = name.empty() ? objc::class_named("NSWindow") : objc::class_named(name.c_str());
        if (cls == nullptr) cls = objc::class_named("NSWindow");
        double x = 0, y = 0, w = 800, h = 600;
        std::sscanf(string_field(object, "NSWindowRect").c_str(), "{{%lf, %lf}, {%lf, %lf}}", &x, &y, &w, &h);
        const auto style = static_cast<std::uint64_t>(int_field(object, "NSWindowStyleMask"));
        Id window = msg(cmsg(cls, "alloc"), "initWithContentRect:styleMask:backing:defer:", rect_of(x, y, w, h), style,
                        static_cast<std::uint64_t>(2), static_cast<signed char>(0));
        const std::string title = string_field(object, "NSWindowTitle");
        if (!title.empty()) msg<void>(window, "setTitle:", string_utf8(title));
        if (const auto view = field(object, "NSWindowView")) {
            if (Id content = create(*view)) msg<void>(window, "setContentView:", content);
        }
        return window;
    }

    void connect(std::size_t connector) {
        const auto source = field(connector, "NSSource");
        const auto destination = field(connector, "NSDestination");
        const std::string label = string_field(connector, "NSLabel");
        if (!source || !destination || label.empty()) return;
        Id from = create(*source), to = create(*destination);
        if (from == nullptr || to == nullptr) return;
        std::string setter = "set" + label + ":";
        setter[3] = static_cast<char>(std::toupper(static_cast<unsigned char>(setter[3])));
        if (responds(from, setter.c_str())) {
            msg<void>(from, setter.c_str(), to);
            return;
        }
        for (const std::string& name : {"_" + label, label}) {
            if (objc::Ivar* ivar = objc::class_find_ivar(objc::class_of(from), name.c_str())) {
                *reinterpret_cast<Id*>(reinterpret_cast<char*>(from) + *ivar->offset) = objc::retain(to);
                return;
            }
        }
    }

    const Plist& plist_;
    Id app_;
    std::vector<std::size_t> objects_;
    std::vector<std::size_t> connectors_;
    std::map<std::size_t, Id> made_;
};

}  // namespace

bool load_main_nib(Id app) {
    Id bundle = cmsg(g_classes.bundle, "mainBundle");
    Id nib = msg(bundle, "objectForInfoDictionaryKey:", constant_string("NSMainNibFile"));
    if (nib == nullptr) return false;
    Id path = msg(bundle, "pathForResource:ofType:", nib, constant_string("nib"));
    if (path == nullptr) return false;
    std::ifstream file(utf8_of(path) + "/keyedobjects.nib", std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    static Plist* plist = new Plist;
    if (!plist->parse(data)) return false;
    return Nib(*plist, app).load();
}

}  // namespace nightcap::darwin::ak
