// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Stand-in classes for Objective-C classes that a framework we do not
// implement would define: every message logs once and answers nil or zero.

#include <cstdio>
#include <mutex>
#include <set>

#include "fnd.h"
#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using namespace fnd;

std::mutex g_lock;

void log_once(Id receiver, Sel selector) {
    static std::set<std::string> seen;
    const bool meta = objc::class_is_meta(objc::class_of(receiver));
    const Class cls = meta ? as_class(receiver) : objc::class_of(receiver);
    const std::string line = std::string(meta ? "+[" : "-[") + objc::class_name_of(cls) + " " + selector + "]";
    const std::lock_guard guard(g_lock);
    if (seen.insert(line).second) std::fprintf(stderr, "[nightcap] missing class: %s returns nil\n", line.c_str());
}

Id missing_signature(Id, Sel, Sel) { return cmsg(g_classes.signature, "signatureWithObjCTypes:", "Q16@0:8"); }

void missing_forward(Id self, Sel, Id invocation) {
    log_once(self, msg<Sel>(invocation, "selector"));
    const std::uint64_t zero = 0;
    msg<void>(invocation, "setReturnValue:", &zero);
}

}  // namespace

void fnd::add_missing_fallback(fnd::Builder& builder) {
    builder.method("methodSignatureForSelector:", missing_signature)
        .method("forwardInvocation:", missing_forward)
        .cmethod("methodSignatureForSelector:", missing_signature)
        .cmethod("forwardInvocation:", missing_forward);
}

std::optional<std::uintptr_t> missing_class_address(std::string_view symbol) {
    static constexpr std::string_view kClass = "_OBJC_CLASS_$_", kMeta = "_OBJC_METACLASS_$_";
    const bool meta = symbol.substr(0, kMeta.size()) == kMeta;
    if (!meta && symbol.substr(0, kClass.size()) != kClass) return std::nullopt;
    const std::string name(symbol.substr(meta ? kMeta.size() : kClass.size()));
    ensure_foundation_defined();
    fnd::Class cls = objc::class_named(name.c_str());
    if (cls == nullptr) {
        fnd::Builder builder(name.c_str(), &objc::g_nsobject_class);
        add_missing_fallback(builder);
        cls = builder.finish();
    }
    return reinterpret_cast<std::uintptr_t>(meta ? cls->isa : cls);
}

}  // namespace nightcap::darwin
