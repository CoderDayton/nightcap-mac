// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// UTType over CoreServices' type table. Types are interned, so one identifier
// is one object and the UTTypeImage constants compare equal by pointer.

#include <map>
#include <mutex>
#include <string>

#include "fnd.h"
#include "nightcap/darwin/foundation.h"
#include "registry.h"
#include "uti.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using namespace fnd;

Class g_type;

std::string& identifier_of(Id self) { return *state<std::string>(self); }

Id type_named(const std::string& identifier) {
    static std::mutex mutex;
    static std::map<std::string, Id> interned;
    std::lock_guard lock(mutex);
    if (auto it = interned.find(identifier); it != interned.end()) return it->second;
    Id self = make_instance(g_type);
    state_slot(self) = new std::string(identifier);
    interned.emplace(identifier, self);
    return self;
}

Id type_with_identifier(Class, Sel, Id identifier) {
    return identifier != nullptr ? type_named(utf8_of(identifier)) : nullptr;
}
Id type_with_extension(Class, Sel, Id extension) {
    return extension != nullptr && msg<std::uint64_t>(extension, "length") != 0
               ? type_named(uti_for_extension(utf8_of(extension)))
               : nullptr;
}
Id type_with_mime_type(Class, Sel, Id mime_type) {
    return mime_type != nullptr && msg<std::uint64_t>(mime_type, "length") != 0
               ? type_named(uti_for_mime_type(utf8_of(mime_type)))
               : nullptr;
}
Id type_identifier(Id self, Sel) { return string_utf8(identifier_of(self)); }
Id type_extension(Id self, Sel) {
    const std::string extension = uti_preferred_extension(identifier_of(self));
    return extension.empty() ? nullptr : string_utf8(extension);
}
// Made-up identifiers (unknown extensions and MIME types) are "dyn." ones.
bool type_is_dynamic(Id self, Sel) { return identifier_of(self).starts_with("dyn."); }
bool type_conforms(Id self, Sel, Id other) {
    return other != nullptr && uti_conforms(identifier_of(self), identifier_of(other));
}
Id type_copy(Id self, Sel, void*) { return objc::retain(self); }
std::uint64_t type_hash(Id self, Sel) { return std::hash<std::string>{}(identifier_of(self)); }

}  // namespace

loader::HostLibrary make_uniformtypeidentifiers() {
    static std::once_flag once;
    static Id image = nullptr, movie = nullptr, text = nullptr, audio = nullptr, jpeg = nullptr, png = nullptr,
              webp = nullptr;
    std::call_once(once, [] {
        ensure_foundation_defined();
        g_type = Builder("UTType", &objc::g_nsobject_class)
                     .ivar("_impl")
                     .cmethod("typeWithIdentifier:", type_with_identifier)
                     .cmethod("typeWithFilenameExtension:", type_with_extension)
                     .cmethod("typeWithMIMEType:", type_with_mime_type)
                     .method("identifier", type_identifier)
                     .method("description", type_identifier)
                     .method("preferredFilenameExtension", type_extension)
                     .method("conformsToType:", type_conforms)
                     .method("isDynamic", type_is_dynamic)
                     .method("copyWithZone:", type_copy)
                     .method("hash", type_hash)
                     .finish();
        image = type_named("public.image");
        movie = type_named("public.movie");
        text = type_named("public.text");
        audio = type_named("public.audio");
        jpeg = type_named("public.jpeg");
        png = type_named("public.png");
        webp = type_named("org.webmproject.webp");
    });
    loader::HostLibrary library{
        "/System/Library/Frameworks/UniformTypeIdentifiers.framework/Versions/A/UniformTypeIdentifiers"};
    define(library, "_UTTypeImage", &image);
    define(library, "_UTTypeMovie", &movie);
    define(library, "_UTTypeText", &text);
    define(library, "_UTTypeAudio", &audio);
    define(library, "_UTTypeJPEG", &jpeg);
    define(library, "_UTTypePNG", &png);
    define(library, "_UTTypeWebP", &webp);
    define(library, "_OBJC_CLASS_$_UTType", g_type);
    define(library, "_OBJC_METACLASS_$_UTType", g_type->isa);
    return library;
}

}  // namespace nightcap::darwin
