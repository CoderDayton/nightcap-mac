// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/host_hardware.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;

constexpr std::uint64_t kMebibyte = 1024 * 1024;

struct KnownVendor {
    std::string_view id;
    std::string_view name;
};

constexpr std::array kKnownVendors{
    KnownVendor{"1002", "AMD"},    KnownVendor{"10de", "NVIDIA"},   KnownVendor{"8086", "Intel"},
    KnownVendor{"13b5", "Arm"},    KnownVendor{"5143", "Qualcomm"}, KnownVendor{"14e4", "Broadcom"},
    KnownVendor{"1af4", "Virtio"}, KnownVendor{"15ad", "VMware"},
};

std::string sanitize(std::string_view text) {
    std::string clean(text);
    for (char& c : clean) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || byte < 0x20 || byte == 0x7f) c = ' ';
    }
    const std::size_t first = clean.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    const std::size_t last = clean.find_last_not_of(' ');
    return clean.substr(first, last - first + 1);
}

std::string_view trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const std::size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::optional<std::string> read_text(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) return std::nullopt;
    return text;
}

std::string_view first_line(std::string_view text) { return text.substr(0, text.find('\n')); }

template <typename Visit>
void for_each_line(std::string_view text, Visit&& visit) {
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = text.find('\n', at);
        const std::string_view line =
            text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        if (!visit(line)) return;
        if (end == std::string_view::npos) return;
        at = end + 1;
    }
}

std::optional<std::string> sanitized_nonempty(std::string_view text) {
    std::string clean = sanitize(text);
    if (clean.empty()) return std::nullopt;
    return clean;
}

std::string read_cpu_model(const fs::path& root) {
    if (const auto cpuinfo = read_text(root / "proc/cpuinfo")) {
        std::optional<std::string> model;
        std::optional<std::string> hardware;
        for_each_line(*cpuinfo, [&](std::string_view line) {
            const std::size_t colon = line.find(':');
            if (colon == std::string_view::npos) return true;
            const std::string_view key = trim(line.substr(0, colon));
            const std::string_view value = line.substr(colon + 1);
            if (key == "model name") {
                model = sanitized_nonempty(value);
                if (model) return false;
            } else if (!hardware && (key == "Hardware" || key == "Processor")) {
                hardware = sanitized_nonempty(value);
            }
            return true;
        });
        if (model) return *model;
        if (hardware) return *hardware;
    }
    if (const auto machine = read_text(root / "sys/devices/soc0/machine")) {
        if (auto name = sanitized_nonempty(first_line(*machine))) return *name;
    }
    return "unknown";
}

std::uint64_t read_memory_bytes(const fs::path& root) {
    const auto meminfo = read_text(root / "proc/meminfo");
    if (!meminfo) return 0;
    std::uint64_t bytes = 0;
    for_each_line(*meminfo, [&](std::string_view line) {
        if (!line.starts_with("MemTotal:")) return true;
        std::string_view value = trim(line.substr(9));
        std::uint64_t kilobytes = 0;
        std::size_t digits = 0;
        while (digits < value.size() && value[digits] >= '0' && value[digits] <= '9') {
            const auto digit = static_cast<std::uint64_t>(value[digits] - '0');
            if (kilobytes > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
            kilobytes = kilobytes * 10 + digit;
            ++digits;
        }
        if (digits == 0) return false;
        const std::string_view unit = trim(value.substr(digits));
        if (!unit.empty() && unit != "kB") return false;
        if (kilobytes > std::numeric_limits<std::uint64_t>::max() / 1024) return false;
        bytes = kilobytes * 1024;
        return false;
    });
    return bytes;
}

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::optional<std::string> parse_id(std::string_view text) {
    text = trim(text);
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2);
    if (text.size() != 4 || !std::ranges::all_of(text, is_hex)) return std::nullopt;
    std::string id(text);
    std::ranges::transform(id, id.begin(), lower);
    return id;
}

bool same_id(std::string_view text, std::string_view id) {
    if (text.size() < id.size()) return false;
    for (std::size_t i = 0; i < id.size(); ++i) {
        if (lower(text[i]) != id[i]) return false;
    }
    return text.size() == id.size() || text[id.size()] == ' ' || text[id.size()] == '\t';
}

struct PciNames {
    std::optional<std::string> vendor;
    std::optional<std::string> device;
};

class PciDatabase {
public:
    explicit PciDatabase(fs::path root) : root_(std::move(root)) {}

    PciNames lookup(std::string_view vendor_id, std::optional<std::string_view> device_id) {
        PciNames names;
        const std::string& text = load();
        bool in_vendor = false;
        for_each_line(text, [&](std::string_view line) {
            if (line.empty() || line.front() == '#') return true;
            if (line.starts_with("\t\t")) return true;
            if (line.front() == '\t') {
                if (in_vendor && device_id && same_id(line.substr(1), *device_id)) {
                    names.device = sanitized_nonempty(line.substr(1 + device_id->size()));
                    return false;
                }
                return true;
            }
            if (in_vendor) return false;
            if (same_id(line, vendor_id)) {
                in_vendor = true;
                names.vendor = sanitized_nonempty(line.substr(vendor_id.size()));
                if (!names.vendor) return false;
            }
            return true;
        });
        if (!names.vendor) names.device.reset();
        return names;
    }

private:
    const std::string& load() {
        if (!text_) {
            text_.emplace();
            for (const char* candidate : {"usr/share/hwdata/pci.ids", "usr/share/misc/pci.ids", "usr/share/pci.ids"}) {
                if (auto text = read_text(root_ / candidate)) {
                    text_ = std::move(text);
                    break;
                }
            }
        }
        return *text_;
    }

    fs::path root_;
    std::optional<std::string> text_;
};

std::string fallback_vendor(std::string_view id) {
    for (const auto& known : kKnownVendors) {
        if (known.id == id) return std::string(known.name);
    }
    return "PCI " + std::string(id);
}

std::string read_driver(const fs::path& device) {
    std::error_code error;
    const fs::path target = fs::read_symlink(device / "driver", error);
    if (!error) {
        if (auto name = sanitized_nonempty(target.filename().string())) return *name;
    }
    if (const auto uevent = read_text(device / "uevent")) {
        std::optional<std::string> driver;
        for_each_line(*uevent, [&](std::string_view line) {
            if (!line.starts_with("DRIVER=")) return true;
            driver = sanitized_nonempty(line.substr(7));
            return false;
        });
        if (driver) return *driver;
    }
    return "unknown";
}

std::string read_device_name(const fs::path& device, const std::string& driver, PciDatabase& database) {
    if (const auto product = read_text(device / "product_name")) {
        if (auto name = sanitized_nonempty(first_line(*product))) return *name;
    }
    const auto vendor_text = read_text(device / "vendor");
    const auto vendor_id = vendor_text ? parse_id(*vendor_text) : std::nullopt;
    if (!vendor_id) return driver;
    const auto device_text = read_text(device / "device");
    const auto device_id = device_text ? parse_id(*device_text) : std::nullopt;
    const PciNames names =
        database.lookup(*vendor_id, device_id ? std::optional<std::string_view>(*device_id) : std::nullopt);
    const std::string vendor = names.vendor ? *names.vendor : fallback_vendor(*vendor_id);
    if (names.device) return vendor + " " + *names.device;
    if (device_id) return vendor + " device " + *device_id;
    return vendor;
}

bool numbered(std::string_view name, std::string_view prefix) {
    if (!name.starts_with(prefix) || name.size() == prefix.size()) return false;
    return std::ranges::all_of(name.substr(prefix.size()), [](char c) { return c >= '0' && c <= '9'; });
}

GraphicsHardware read_graphics(const fs::path& root) {
    const fs::path drm = root / "sys/class/drm";
    std::vector<std::string> render_nodes;
    std::vector<std::string> cards;
    std::error_code error;
    for (fs::directory_iterator it(drm, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (numbered(name, "renderD")) {
            render_nodes.push_back(name);
        } else if (numbered(name, "card")) {
            cards.push_back(name);
        }
    }
    std::vector<std::string>& entries = render_nodes.empty() ? cards : render_nodes;
    std::ranges::sort(entries);
    PciDatabase database(root);
    std::vector<fs::path> seen;
    std::string devices;
    std::string drivers;
    for (const std::string& entry : entries) {
        std::error_code resolve_error;
        const fs::path device = fs::canonical(drm / entry / "device", resolve_error);
        if (resolve_error || std::ranges::find(seen, device) != seen.end()) continue;
        seen.push_back(device);
        const std::string driver = read_driver(device);
        const std::string name = read_device_name(device, driver, database);
        if (!devices.empty()) {
            devices += "; ";
            drivers += "; ";
        }
        devices += name;
        drivers += driver;
    }
    GraphicsHardware graphics;
    if (!devices.empty()) {
        graphics.devices = std::move(devices);
        graphics.drivers = std::move(drivers);
    }
    return graphics;
}

}

std::string HostHardware::memory_text() const {
    if (memory_bytes == 0) return "unknown";
    const std::uint64_t mebibytes = memory_bytes / kMebibyte + (memory_bytes % kMebibyte >= kMebibyte / 2 ? 1 : 0);
    return std::to_string(mebibytes) + "MiB";
}

HostHardware read_host_hardware(const fs::path& root) {
    HostHardware hardware;
    hardware.cpu_model = read_cpu_model(root);
    hardware.memory_bytes = read_memory_bytes(root);
    hardware.graphics = read_graphics(root);
    return hardware;
}

const HostHardware& host_hardware() {
    static const HostHardware hardware = read_host_hardware();
    return hardware;
}

std::uint64_t host_memory_bytes() {
    static const std::uint64_t bytes = read_memory_bytes("/");
    return bytes;
}

std::uint64_t texture_budget_bytes(std::uint64_t host_memory_bytes) {
    if (host_memory_bytes < 2048 * kMebibyte) return 0;
    return std::clamp(host_memory_bytes / 8, 256 * kMebibyte, 1536 * kMebibyte);
}

}
