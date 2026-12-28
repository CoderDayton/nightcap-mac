// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/fflags.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <set>

#include "nightcap/config/config_file.h"

namespace nightcap::config {
namespace {

class Probe final : public nlohmann::json_sax<nlohmann::json> {
public:
    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, const string_t&) override { return true; }
    bool string(string_t&) override { return true; }
    bool binary(binary_t&) override { return true; }
    bool start_object(std::size_t) override { return ++depth_, true; }
    bool key(string_t& name) override {
        if (depth_ == 1 && !names_.insert(name).second && !repeated) repeated = name;
        return true;
    }
    bool end_object() override { return --depth_, true; }
    bool start_array(std::size_t) override { return ++depth_, true; }
    bool end_array() override { return --depth_, true; }
    bool parse_error(std::size_t position, const std::string&, const nlohmann::detail::exception&) override {
        failed = true;
        fault = position;
        return false;
    }

    bool failed = false;
    std::size_t fault = 0;
    std::optional<std::string> repeated;

private:
    std::size_t depth_ = 0;
    std::set<std::string> names_;
};

void Advance(std::string_view text, std::size_t end, std::size_t& line, std::size_t& column) {
    line = 1;
    column = 1;
    for (std::size_t i = 0; i < end && i < text.size(); ++i) {
        const char c = text[i];
        const bool lone_return = c == '\r' && (i + 1 == text.size() || text[i + 1] != '\n');
        if (c == '\n' || lone_return) {
            ++line;
            column = 1;
        } else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
            ++column;
        }
    }
}

FflagsFault Fault(FflagsFault::Kind kind, std::string reason, std::string name = {}) {
    FflagsFault fault;
    fault.kind = kind;
    fault.reason = std::move(reason);
    fault.name = std::move(name);
    return fault;
}

void LocateName(std::string_view text, FflagsFault& fault, int occurrence) {
    const std::string quoted = nlohmann::json(fault.name).dump();
    std::size_t at = 0;
    for (int seen = 0; (at = text.find(quoted, at)) != std::string_view::npos; at += quoted.size()) {
        std::size_t after = at + quoted.size();
        while (after < text.size() &&
               (text[after] == ' ' || text[after] == '\t' || text[after] == '\r' || text[after] == '\n')) {
            ++after;
        }
        if (after < text.size() && text[after] == ':' && ++seen == occurrence) {
            Advance(text, at, fault.line, fault.column);
            return;
        }
    }
}

}

std::string FflagsFault::message() const {
    switch (kind) {
    case Kind::kTooLarge: return "fflags.json is larger than 1 MiB";
    case Kind::kSyntax: return "Not valid JSON at line " + std::to_string(line) + ", column " + std::to_string(column);
    case Kind::kNotAnObject: return "fflags.json must be one JSON object, like { \"FFlagName\": \"True\" }";
    case Kind::kEmptyName: return "A flag has an empty name";
    case Kind::kRepeated: return "\"" + name + "\" is listed twice";
    case Kind::kBadValue: return "\"" + name + "\": the value must be text, true or false, or a whole number";
    case Kind::kOutOfRange: return "\"" + name + "\": integer flags go from -2147483648 to 2147483647";
    }
    return reason;
}

std::expected<FflagValues, FflagsFault> ValidateFflags(std::string_view text) {
    if (text.size() > kMaximumFflagsBytes) return std::unexpected(Fault(FflagsFault::Kind::kTooLarge, "too large"));
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) return FflagValues{};
    Probe probe;
    nlohmann::json::sax_parse(text, &probe, nlohmann::json::input_format_t::json, true, true);
    if (probe.failed) {
        FflagsFault fault = Fault(FflagsFault::Kind::kSyntax, "not valid JSON");
        Advance(text, probe.fault == 0 ? 0 : probe.fault - 1, fault.line, fault.column);
        return std::unexpected(std::move(fault));
    }
    const nlohmann::json values = nlohmann::json::parse(text, nullptr, false, true);
    if (!values.is_object()) return std::unexpected(Fault(FflagsFault::Kind::kNotAnObject, "not one JSON object"));
    if (probe.repeated) {
        FflagsFault fault = Fault(FflagsFault::Kind::kRepeated, "listed twice", *probe.repeated);
        LocateName(text, fault, 2);
        return std::unexpected(std::move(fault));
    }
    FflagValues flags;
    for (const auto& [name, value] : values.items()) {
        if (name.empty()) {
            FflagsFault fault = Fault(FflagsFault::Kind::kEmptyName, "empty name");
            LocateName(text, fault, 1);
            return std::unexpected(std::move(fault));
        }
        if (value.is_string()) {
            flags[name] = value.get<std::string>();
        } else if (value.is_boolean()) {
            flags[name] = value.get<bool>() ? "True" : "False";
        } else if (value.is_number_unsigned()) {
            flags[name] = std::to_string(value.get<std::uint64_t>());
        } else if (value.is_number_integer()) {
            flags[name] = std::to_string(value.get<std::int64_t>());
        } else {
            FflagsFault fault =
                Fault(FflagsFault::Kind::kBadValue, "value is not text, a boolean or a whole number", name);
            LocateName(text, fault, 1);
            return std::unexpected(std::move(fault));
        }
    }
    return flags;
}

bool PrefersOpenGl(const FflagValues& flags) {
    const auto found = flags.find("FFlagDebugGraphicsPreferOpenGL");
    if (found == flags.end()) return false;
    return std::ranges::equal(found->second, std::string_view("true"), [](char a, char b) { return (a | 0x20) == b; });
}

FflagsMergeResult LoadAndMergeFflagsFile(const std::filesystem::path& file) {
    FflagsMergeResult result{"{}", 0, {}};
    if (file.empty()) return result;
    const ConfigText read = ReadOptionalTextFile(file, kMaximumFflagsBytes);
    if (!read) {
        result.error = read.error;
        return result;
    }
    if (read.missing) return result;
    const std::expected<FflagValues, FflagsFault> flags = ValidateFflags(read.text);
    if (!flags) {
        result.error = file.string() + ": " + flags.error().message();
        return result;
    }
    nlohmann::json merged = nlohmann::json::object();
    for (const auto& [name, value] : *flags) merged[name] = value;
    result.json = merged.dump();
    result.count = flags->size();
    return result;
}

}
