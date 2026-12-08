// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// nightcap-macho-inspect: prints what Nightcap's Mach-O parser sees in a file.
// Output is tab-separated so it can be diffed against llvm-objdump.

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/macho/exports.h"
#include "nightcap/macho/fixups.h"
#include "nightcap/macho/image.h"

namespace {

using namespace nightcap::macho;
using nightcap::Result;

constexpr std::string_view kUsage =
    "usage: nightcap-macho-inspect [--summary|--dylibs|--rebases|--binds|--exports] <file>\n";

std::vector<std::byte> read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "nightcap-macho-inspect: cannot open %s\n", path);
        std::exit(1);
    }
    std::vector<char> chars((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(chars.size());
    for (std::size_t i = 0; i < chars.size(); ++i) bytes[i] = static_cast<std::byte>(chars[i]);
    return bytes;
}

template <typename T>
T or_die(Result<T> result, const char* what) {
    if (!result) {
        std::fprintf(stderr, "nightcap-macho-inspect: %s: %s\n", what, result.error().message.c_str());
        std::exit(1);
    }
    return std::move(*result);
}

std::string dylib_name(const Image& image, int ordinal) {
    switch (ordinal) {
    case kOrdinalSelf: return "self";
    case kOrdinalMainExecutable: return "main-executable";
    case kOrdinalFlatLookup: return "flat-namespace";
    case kOrdinalWeakLookup: return "weak";
    default: break;
    }
    const auto index = static_cast<std::size_t>(ordinal - 1);
    if (ordinal < 1 || index >= image.dylibs.size()) return "ordinal-" + std::to_string(ordinal);
    return image.dylibs[index].path;
}

const char* kind_name(BindKind kind) {
    switch (kind) {
    case BindKind::kRegular: return "bind";
    case BindKind::kLazy: return "lazy-bind";
    case BindKind::kWeak: return "weak-bind";
    }
    return "?";
}

void print_summary(const Image& image) {
    std::printf("file_type\t%u\n", static_cast<unsigned>(image.file_type));
    std::printf("flags\t0x%x\n", image.flags);
    std::printf("preferred_base\t0x%llx\n", static_cast<unsigned long long>(image.preferred_base()));
    for (const Segment& s : image.segments) {
        std::printf("segment\t%s\t0x%llx\t0x%llx\t%zu sections\n", s.name.c_str(),
                    static_cast<unsigned long long>(s.vm_address), static_cast<unsigned long long>(s.vm_size),
                    s.sections.size());
    }
    if (image.entry_point) {
        std::printf("entry\t0x%llx\n", static_cast<unsigned long long>(image.entry_point->file_offset));
    }
    if (image.minimum_os) {
        std::printf("minimum_os\t%u.%u.%u\n", image.minimum_os->major(), image.minimum_os->minor(),
                    image.minimum_os->patch());
    }
    std::printf("dylibs\t%zu\n", image.dylibs.size());
    for (const std::string& rpath : image.rpaths) std::printf("rpath\t%s\n", rpath.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fputs(kUsage.data(), stderr);
        return 2;
    }
    const std::string_view mode = argv[1];
    const std::vector<std::byte> bytes = read_file(argv[2]);
    const std::span<const std::byte> slice = or_die(select_slice(bytes, CpuType::kX86_64), "slice");
    const Image image = or_die(parse_image(slice), "parse");

    if (mode == "--summary") {
        print_summary(image);
    } else if (mode == "--dylibs") {
        for (std::size_t i = 0; i < image.dylibs.size(); ++i) {
            std::printf("%zu\t%u\t%s\n", i + 1, static_cast<unsigned>(image.dylibs[i].kind),
                        image.dylibs[i].path.c_str());
        }
    } else if (mode == "--rebases") {
        for (const Rebase& r : or_die(decode_rebases(image), "rebases")) {
            std::printf("0x%llx\t%u\n", static_cast<unsigned long long>(r.address), static_cast<unsigned>(r.type));
        }
    } else if (mode == "--binds") {
        for (BindKind kind : {BindKind::kRegular, BindKind::kLazy, BindKind::kWeak}) {
            const BindTable table = or_die(decode_binds(image, kind), kind_name(kind));
            for (const Bind& b : table.binds) {
                std::printf("%s\t0x%llx\t%s\t%s\t%lld%s\n", kind_name(kind), static_cast<unsigned long long>(b.address),
                            dylib_name(image, b.library_ordinal).c_str(), b.symbol.c_str(),
                            static_cast<long long>(b.addend), b.weak_import ? "\tweak_import" : "");
            }
            for (const std::string& name : table.strong_definitions) {
                std::printf("strong-definition\t%s\n", name.c_str());
            }
        }
    } else if (mode == "--exports") {
        for (const Export& e : or_die(decode_exports(image), "exports")) {
            std::printf("0x%llx\t%s\t%u%s%s\n", static_cast<unsigned long long>(e.address), e.name.c_str(),
                        static_cast<unsigned>(e.kind), e.weak_definition ? "\tweak" : "",
                        e.reexport ? "\treexport" : "");
        }
    } else {
        std::fputs(kUsage.data(), stderr);
        return 2;
    }
    return 0;
}
