// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/launch_options.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <utility>

namespace nightcap::runtime {
namespace {

bool Blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

bool PlainWordByte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           std::string_view("_@%+=:,./-").find(static_cast<char>(c)) != std::string_view::npos;
}

bool Executable(const std::string& path) {
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

constexpr std::array<std::string_view, 12> kManaged = {
    "DISPLAY",          "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS",
    "SDL_VIDEO_DRIVER", "SDL_VIDEODRIVER", "MANGOHUD",        "HOME",
    "XDG_CONFIG_HOME",  "XDG_STATE_HOME",  "XDG_DATA_HOME",   "XDG_CACHE_HOME"};

}

std::expected<std::vector<std::string>, std::string> SplitCommandLine(std::string_view text) {
    std::vector<std::string> words;
    std::string word;
    bool in_word = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (Blank(c)) {
            if (in_word) words.push_back(std::exchange(word, {}));
            in_word = false;
            continue;
        }
        in_word = true;
        if (c == '\'') {
            const std::size_t end = text.find('\'', i + 1);
            if (end == std::string_view::npos) return std::unexpected("a ' quote is never closed");
            word.append(text.substr(i + 1, end - i - 1));
            i = end;
        } else if (c == '"') {
            for (++i;; ++i) {
                if (i >= text.size()) return std::unexpected("a \" quote is never closed");
                if (text[i] == '"') break;
                if (text[i] == '\\' && i + 1 < text.size() &&
                    std::string_view("\"\\$`").find(text[i + 1]) != std::string_view::npos) {
                    ++i;
                }
                word.push_back(text[i]);
            }
        } else if (c == '\\') {
            if (i + 1 == text.size()) return std::unexpected("it ends in a lone backslash");
            word.push_back(text[++i]);
        } else {
            word.push_back(c);
        }
    }
    if (in_word) words.push_back(std::move(word));
    return words;
}

std::string JoinCommandLine(std::span<const std::string> words) {
    std::string line;
    for (const std::string& word : words) {
        if (!line.empty()) line.push_back(' ');
        if (!word.empty() &&
            std::ranges::all_of(word, [](char c) { return PlainWordByte(static_cast<unsigned char>(c)); })) {
            line += word;
            continue;
        }
        line.push_back('\'');
        for (const char c : word) {
            if (c == '\'') {
                line += "'\\''";
            } else {
                line.push_back(c);
            }
        }
        line.push_back('\'');
    }
    return line;
}

std::vector<std::string> WrapCommand(std::span<const std::string> wrapper, std::span<const std::string> command) {
    std::vector<std::string> wrapped;
    bool placed = false;
    for (const std::string& word : wrapper) {
        if (word == kCommandPlaceholder && !placed) {
            wrapped.insert(wrapped.end(), command.begin(), command.end());
            placed = true;
        } else {
            wrapped.push_back(word);
        }
    }
    if (!placed) wrapped.insert(wrapped.end(), command.begin(), command.end());
    return wrapped;
}

bool IsVariableName(std::string_view name) {
    if (name.empty() || (name[0] >= '0' && name[0] <= '9')) return false;
    return std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

bool IsManagedVariable(std::string_view name) {
    return name.starts_with("NIGHTCAP_") || std::ranges::find(kManaged, name) != kManaged.end();
}

namespace {

struct VariableLine {
    std::string_view raw;
    std::optional<LaunchVariable> variable;
    bool invalid = false;
};

std::vector<VariableLine> VariableLines(std::string_view text) {
    std::vector<VariableLine> lines;
    for (std::size_t start = 0; start <= text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        VariableLine& entry = lines.emplace_back();
        entry.raw = text.substr(start, end - start);
        start = end + 1;
        std::string_view line = entry.raw;
        while (!line.empty() && Blank(line.front())) line.remove_prefix(1);
        while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        LaunchVariable variable;
        variable.enabled = line.front() != '#';
        if (!variable.enabled) {
            line.remove_prefix(1);
            while (!line.empty() && Blank(line.front())) line.remove_prefix(1);
        }
        const std::size_t equals = line.find('=');
        const std::string_view name = line.substr(0, equals);
        if (equals == std::string_view::npos || !IsVariableName(name)) {
            // A switched-off line that isn't a variable is a comment.
            entry.invalid = variable.enabled;
            continue;
        }
        variable.name = name;
        variable.value = line.substr(equals + 1);
        entry.variable = std::move(variable);
    }
    return lines;
}

}  // namespace

std::vector<LaunchVariable> ParseLaunchVariables(std::string_view text, std::vector<std::string>* problems) {
    std::vector<LaunchVariable> variables;
    std::size_t number = 0;
    for (VariableLine& line : VariableLines(text)) {
        ++number;
        if (line.invalid && problems != nullptr) {
            problems->push_back("line " + std::to_string(number) + " is not NAME=value");
        }
        if (line.variable) variables.push_back(std::move(*line.variable));
    }
    return variables;
}

std::string EditLaunchVariables(std::string_view text, int index, const std::optional<LaunchVariable>& variable) {
    const std::vector<VariableLine> lines = VariableLines(text);
    if (index < 0 && variable) {
        int seen = 0;
        for (const VariableLine& line : lines) {
            if (!line.variable) continue;
            if (line.variable->name == variable->name) {
                index = seen;
                break;
            }
            ++seen;
        }
    }
    const std::string replacement = variable ? FormatLaunchVariables(std::span(&*variable, 1)) : std::string();
    std::vector<std::string_view> kept;
    bool placed = false;
    int seen = -1;
    for (const VariableLine& line : lines) {
        if (line.variable && ++seen == index) {
            placed = true;
            if (variable) kept.push_back(replacement);
            continue;
        }
        kept.push_back(line.raw);
    }
    if (!placed && variable) {
        if (!kept.empty() && kept.back().empty()) kept.pop_back();
        kept.push_back(replacement);
    }
    std::string out;
    for (std::size_t at = 0; at < kept.size(); ++at) {
        if (at > 0) out.push_back('\n');
        out += kept[at];
    }
    return out;
}

std::string FormatLaunchVariables(std::span<const LaunchVariable> variables) {
    std::string text;
    for (const LaunchVariable& variable : variables) {
        if (!text.empty()) text.push_back('\n');
        if (!variable.enabled) text.push_back('#');
        text += variable.name;
        text.push_back('=');
        text += variable.value;
    }
    return text;
}

std::string FindProgram(std::string_view program, std::string_view search_path) {
    if (program.empty()) return {};
    if (program.find('/') != std::string_view::npos) {
        std::string path(program);
        return Executable(path) ? path : std::string();
    }
    for (std::size_t start = 0; start <= search_path.size();) {
        const std::size_t end = std::min(search_path.find(':', start), search_path.size());
        const std::string_view folder = search_path.substr(start, end - start);
        start = end + 1;
        if (folder.empty()) continue;
        std::string candidate(folder);
        candidate.push_back('/');
        candidate += program;
        if (Executable(candidate)) return candidate;
    }
    return {};
}

namespace {

std::string_view FileName(std::string_view word) {
    const std::size_t slash = word.rfind('/');
    return slash == std::string_view::npos ? word : word.substr(slash + 1);
}

// gamescope's words, its own -- included.
std::optional<std::pair<std::size_t, std::size_t>> GamescopeWords(std::span<const std::string> wrapper) {
    for (std::size_t i = 0; i < wrapper.size(); ++i) {
        if (FileName(wrapper[i]) != "gamescope") continue;
        std::size_t end = i + 1;
        while (end < wrapper.size() && wrapper[end] != "--" && wrapper[end] != kCommandPlaceholder) ++end;
        if (end < wrapper.size() && wrapper[end] == "--") ++end;
        return std::pair{i, end};
    }
    return std::nullopt;
}

std::size_t InsertionPoint(std::span<const std::string> wrapper) {
    const auto placeholder = std::ranges::find(wrapper, kCommandPlaceholder);
    return static_cast<std::size_t>(placeholder - wrapper.begin());
}

enum class GamescopeFlag { kNone, kWidth, kHeight, kOutputWidth, kOutputHeight, kScaler, kFullscreen };

GamescopeFlag Flag(std::string_view word) {
    if (word == "-w" || word == "--nested-width") return GamescopeFlag::kWidth;
    if (word == "-h" || word == "--nested-height") return GamescopeFlag::kHeight;
    if (word == "-W" || word == "--output-width") return GamescopeFlag::kOutputWidth;
    if (word == "-H" || word == "--output-height") return GamescopeFlag::kOutputHeight;
    if (word == "-S" || word == "--scaler") return GamescopeFlag::kScaler;
    if (word == "-f" || word == "--fullscreen") return GamescopeFlag::kFullscreen;
    return GamescopeFlag::kNone;
}

int Whole(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() && value > 0 ? value : 0;
}

// Walks gamescope's options; `other` gets the words of options this doesn't know.
GamescopeOptions ParseGamescope(std::span<const std::string> words, std::vector<std::string>* other) {
    GamescopeOptions options;
    for (std::size_t i = 0; i < words.size(); ++i) {
        std::string_view word = words[i];
        if (word == "--") break;
        std::string_view value;
        bool joined = false;
        if (const std::size_t equals = word.find('='); word.starts_with("--") && equals != std::string_view::npos) {
            value = word.substr(equals + 1);
            word = word.substr(0, equals);
            joined = true;
        }
        const GamescopeFlag flag = Flag(word);
        if (flag == GamescopeFlag::kNone) {
            if (other != nullptr) other->push_back(words[i]);
            continue;
        }
        if (flag == GamescopeFlag::kFullscreen) {
            options.fullscreen = true;
            continue;
        }
        if (!joined && i + 1 < words.size()) value = words[++i];
        switch (flag) {
        case GamescopeFlag::kWidth: options.width = Whole(value); break;
        case GamescopeFlag::kHeight: options.height = Whole(value); break;
        case GamescopeFlag::kOutputWidth: options.output_width = Whole(value); break;
        case GamescopeFlag::kOutputHeight: options.output_height = Whole(value); break;
        case GamescopeFlag::kScaler: options.scaler = value; break;
        default: break;
        }
    }
    return options;
}

}

bool HasProgram(std::span<const std::string> wrapper, std::string_view program) {
    const auto gamescope = GamescopeWords(wrapper);
    for (std::size_t i = 0; i < wrapper.size(); ++i) {
        if (gamescope && i > gamescope->first && i < gamescope->second) continue;
        if (FileName(wrapper[i]) == program) return true;
    }
    return false;
}

std::vector<std::string> WithProgram(std::span<const std::string> wrapper, std::string_view program, bool on) {
    std::vector<std::string> words;
    const auto gamescope = GamescopeWords(wrapper);
    for (std::size_t i = 0; i < wrapper.size(); ++i) {
        const bool option = gamescope && i > gamescope->first && i < gamescope->second;
        if (option || FileName(wrapper[i]) != program) words.push_back(wrapper[i]);
    }
    if (on) words.insert(words.begin() + static_cast<std::ptrdiff_t>(InsertionPoint(words)), std::string(program));
    return words;
}

std::optional<GamescopeOptions> ReadGamescope(std::span<const std::string> wrapper) {
    const auto found = GamescopeWords(wrapper);
    if (!found) return std::nullopt;
    return ParseGamescope(wrapper.subspan(found->first + 1, found->second - found->first - 1), nullptr);
}

std::vector<std::string> WithGamescope(std::span<const std::string> wrapper,
                                       const std::optional<GamescopeOptions>& options) {
    std::vector<std::string> words(wrapper.begin(), wrapper.end());
    std::string program = "gamescope";
    std::vector<std::string> other;
    std::size_t at = InsertionPoint(words);
    if (const auto found = GamescopeWords(wrapper)) {
        program = words[found->first];
        ParseGamescope(wrapper.subspan(found->first + 1, found->second - found->first - 1), &other);
        words.erase(words.begin() + static_cast<std::ptrdiff_t>(found->first),
                    words.begin() + static_cast<std::ptrdiff_t>(found->second));
        at = found->first;
    }
    if (!options) return words;
    std::vector<std::string> part{program};
    const auto add = [&part](const char* flag, int value) {
        if (value <= 0) return;
        part.emplace_back(flag);
        part.push_back(std::to_string(value));
    };
    add("-w", options->width);
    add("-h", options->height);
    add("-W", options->output_width);
    add("-H", options->output_height);
    if (!options->scaler.empty()) {
        part.emplace_back("-S");
        part.push_back(options->scaler);
    }
    if (options->fullscreen) part.emplace_back("-f");
    part.insert(part.end(), other.begin(), other.end());
    part.emplace_back("--");
    words.insert(words.begin() + static_cast<std::ptrdiff_t>(at), part.begin(), part.end());
    return words;
}

std::string GamescopeProgram(std::span<const std::string> wrapper) {
    const auto found = GamescopeWords(wrapper);
    return found ? wrapper[found->first] : std::string();
}

bool GamescopeShowsWaylandCursors(std::string_view version_output) {
    constexpr std::string_view kLabel = "gamescope version ";
    const std::size_t label = version_output.find(kLabel);
    if (label == std::string_view::npos) return false;
    const char* at = version_output.data() + label + kLabel.size();
    const char* const end = version_output.data() + version_output.size();
    int parts[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        const auto [next, error] = std::from_chars(at, end, parts[i]);
        if (error != std::errc()) return false;
        at = next;
        if (i < 2) {
            if (at == end || *at != '.') return false;
            ++at;
        }
    }
    constexpr int kFirst[3] = {3, 17, 3};
    for (int i = 0; i < 3; ++i) {
        if (parts[i] != kFirst[i]) return parts[i] > kFirst[i];
    }
    return true;
}

std::vector<std::string> WithGamescopeWaylandCursor(std::span<const std::string> wrapper) {
    std::vector<std::string> words(wrapper.begin(), wrapper.end());
    const auto found = GamescopeWords(wrapper);
    if (!found) return words;
    const auto options = wrapper.subspan(found->first + 1, found->second - found->first - 1);
    auto at = words.begin() + static_cast<std::ptrdiff_t>(found->first + 1);
    // gamescope hides a cursor that hasn't moved for 10 seconds, and doesn't count motion under a lock.
    const bool has_delay = std::ranges::any_of(options, [](const std::string& word) {
        return word.starts_with("--hide-cursor-delay") || word.starts_with("-C");
    });
    if (!has_delay) {
        at = words.insert(at, "86400000");
        at = words.insert(at, "--hide-cursor-delay");
    }
    for (const char* flag : {"--force-grab-cursor", "--expose-wayland"}) {
        if (std::ranges::find(options, flag) == options.end()) at = words.insert(at, flag);
    }
    return words;
}

}
