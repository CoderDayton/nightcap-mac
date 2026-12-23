// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dlfcn.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>

#include "file_overlay.h"
#include "nightcap/darwin/foundation.h"
#include "registry.h"

// /usr/lib/libxml2.2.dylib passes through to the host's libxml2. On x86_64 the calling convention and the public
// node, document and attribute structs match macOS's, and every call here takes and returns pointers and ints. The
// library is opened on the first call, so a client that never parses XML never loads it (or ICU behind it).

namespace nightcap::darwin {
namespace {

void* host_libxml2() {
    static void* const handle = [] {
        for (const char* name : {"libxml2.so.16", "libxml2.so.2"}) {
            if (void* found = ::dlopen(name, RTLD_NOW | RTLD_LOCAL)) return found;
        }
        std::fprintf(stderr, "[nightcap] libxml2 is not installed; XML calls return nothing\n");
        return static_cast<void*>(nullptr);
    }();
    return handle;
}

template <std::size_t N>
struct Name {
    char text[N];
    constexpr Name(const char (&from)[N]) { std::copy_n(from, N, text); }
};

template <Name name, typename Signature>
struct Host;

// Missing symbols behave like unbound ones: null, zero or nothing.
template <Name name, typename R, typename... A>
struct Host<name, R(A...)> {
    static R call(A... args) {
        using Function = R (*)(A...);
        static const Function function = [] {
            void* library = host_libxml2();
            return library != nullptr ? reinterpret_cast<Function>(::dlsym(library, name.text)) : nullptr;
        }();
        if (function == nullptr) {
            if constexpr (std::is_void_v<R>)
                return;
            else
                return R{};
        }
        return function(args...);
    }
};

using Node = void*;
using Doc = void*;
using Attr = void*;
using Ns = void*;
using Context = void*;
using Text = const unsigned char*;
using Owned = unsigned char*;
using Path = const char*;

Doc read_file(Path path, Path encoding, int options) {
    std::string overlay;
    return Host<"xmlReadFile", Doc(Path, Path, int)>::call(overlay_read_path(path, overlay), encoding, options);
}
Doc context_read_file(Context context, Path path, Path encoding, int options) {
    std::string overlay;
    return Host<"xmlCtxtReadFile", Doc(Context, Path, Path, int)>::call(context, overlay_read_path(path, overlay),
                                                                        encoding, options);
}
Doc parse_file(Path path) {
    std::string overlay;
    return Host<"xmlParseFile", Doc(Path)>::call(overlay_read_path(path, overlay));
}

// Callers write through the answer without looking.
int* indent_tree_output() {
    static int unused = 1;
    int* const host = Host<"__xmlIndentTreeOutput", int*()>::call();
    return host != nullptr ? host : &unused;
}

}  // namespace

loader::HostLibrary make_libxml2() {
    // Strings libxml2 returns come from the host malloc, which Darwin's free hands back to.
    static void (*xml_free)(void*) = &std::free;
    loader::HostLibrary library{"/usr/lib/libxml2.2.dylib"};
    define(library, "_xmlFree", &xml_free);
    define(library, "___xmlIndentTreeOutput", &indent_tree_output);
    define(library, "_xmlCleanupParser", &Host<"xmlCleanupParser", void()>::call);
    define(library, "_xmlNewParserCtxt", &Host<"xmlNewParserCtxt", Context()>::call);
    define(library, "_xmlFreeParserCtxt", &Host<"xmlFreeParserCtxt", void(Context)>::call);
    define(library, "_xmlReadFile", &read_file);
    define(library, "_xmlCtxtReadFile", &context_read_file);
    define(library, "_xmlParseFile", &parse_file);
    define(library, "_xmlReadDoc", &Host<"xmlReadDoc", Doc(Text, Path, Path, int)>::call);
    define(library, "_xmlCtxtReadDoc", &Host<"xmlCtxtReadDoc", Doc(Context, Text, Path, Path, int)>::call);
    define(library, "_xmlSaveFormatFile", &Host<"xmlSaveFormatFile", int(Path, Doc, int)>::call);
    define(library, "_xmlSaveFormatFileEnc", &Host<"xmlSaveFormatFileEnc", int(Path, Doc, Path, int)>::call);
    define(library, "_xmlNewDoc", &Host<"xmlNewDoc", Doc(Text)>::call);
    define(library, "_xmlFreeDoc", &Host<"xmlFreeDoc", void(Doc)>::call);
    define(library, "_xmlDocGetRootElement", &Host<"xmlDocGetRootElement", Node(Doc)>::call);
    define(library, "_xmlDocSetRootElement", &Host<"xmlDocSetRootElement", Node(Doc, Node)>::call);
    define(library, "_xmlNewNode", &Host<"xmlNewNode", Node(Ns, Text)>::call);
    define(library, "_xmlNewDocNode", &Host<"xmlNewDocNode", Node(Doc, Ns, Text, Text)>::call);
    define(library, "_xmlNewDocText", &Host<"xmlNewDocText", Node(Doc, Text)>::call);
    define(library, "_xmlNewChild", &Host<"xmlNewChild", Node(Node, Ns, Text, Text)>::call);
    define(library, "_xmlNewTextChild", &Host<"xmlNewTextChild", Node(Node, Ns, Text, Text)>::call);
    define(library, "_xmlAddChild", &Host<"xmlAddChild", Node(Node, Node)>::call);
    define(library, "_xmlAddNextSibling", &Host<"xmlAddNextSibling", Node(Node, Node)>::call);
    define(library, "_xmlUnlinkNode", &Host<"xmlUnlinkNode", void(Node)>::call);
    define(library, "_xmlFreeNode", &Host<"xmlFreeNode", void(Node)>::call);
    define(library, "_xmlNodeGetContent", &Host<"xmlNodeGetContent", Owned(Node)>::call);
    define(library, "_xmlNodeListGetString", &Host<"xmlNodeListGetString", Owned(Doc, Node, int)>::call);
    define(library, "_xmlEncodeEntitiesReentrant", &Host<"xmlEncodeEntitiesReentrant", Owned(Doc, Text)>::call);
    define(library, "_xmlGetProp", &Host<"xmlGetProp", Owned(Node, Text)>::call);
    define(library, "_xmlHasProp", &Host<"xmlHasProp", Attr(Node, Text)>::call);
    define(library, "_xmlNewProp", &Host<"xmlNewProp", Attr(Node, Text, Text)>::call);
    define(library, "_xmlSetProp", &Host<"xmlSetProp", Attr(Node, Text, Text)>::call);
    define(library, "_xmlStrcmp", &Host<"xmlStrcmp", int(Text, Text)>::call);
    define(library, "_xmlStrcasecmp", &Host<"xmlStrcasecmp", int(Text, Text)>::call);
    return library;
}

}  // namespace nightcap::darwin
