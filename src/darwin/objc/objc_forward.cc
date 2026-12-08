// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>
#include <vector>

#include "objc_call.h"

namespace nightcap::darwin::objc {

// What a message with no method does, in Apple's order: forwardingTargetForSelector:,
// then methodSignatureForSelector: and forwardInvocation:, then
// doesNotRecognizeSelector:. NSInvocation and NSMethodSignature are Foundation's.
extern "C" Imp nc_objc_forward(CallFrame* frame, int stret) {
    static const Sel target_sel = sel_register("forwardingTargetForSelector:");
    static const Sel signature_sel = sel_register("methodSignatureForSelector:");
    static const Sel forward_sel = sel_register("forwardInvocation:");
    static const Sel fail_sel = sel_register("doesNotRecognizeSelector:");
    static const Sel types_sel = sel_register("_typeString");
    static const Sel make_sel = sel_register("invocationWithMethodSignature:");
    static const Sel set_target = sel_register("setTarget:");
    static const Sel set_selector = sel_register("setSelector:");
    static const Sel set_argument = sel_register("setArgument:atIndex:");
    static const Sel get_return = sel_register("getReturnValue:");

    std::memset(frame->ret_gp, 0, sizeof(frame->ret_gp));
    std::memset(frame->ret_xmm, 0, sizeof(frame->ret_xmm));
    const std::size_t receiver_slot = stret ? 1 : 0;
    Id self = reinterpret_cast<Id>(frame->gp[receiver_slot]);
    Sel cmd = reinterpret_cast<Sel>(frame->gp[receiver_slot + 1]);
    const Class cls = class_of(self);
    const auto responds = [&](Sel sel) { return find_imp(cls, sel) != nullptr; };

    if (responds(target_sel)) {
        Id target = send<Id>(self, target_sel, cmd);
        if (target != nullptr && target != self) {
            frame->gp[receiver_slot] = reinterpret_cast<std::uint64_t>(target);
            return lookup_imp(class_of(target), cmd, target, stret != 0);
        }
    }

    const Class invocation_class = class_named("NSInvocation");
    Id signature = responds(signature_sel) ? send<Id>(self, signature_sel, cmd) : nullptr;
    Signature layout;
    if (signature != nullptr && invocation_class != nullptr && responds(forward_sel) &&
        parse_signature(send<const char*>(signature, types_sel), layout) && layout.args.size() >= 2) {
        if (layout.ret.memory != (stret != 0)) fatal("%s was sent with the wrong return convention", cmd);
        Id invocation = send<Id>(reinterpret_cast<Id>(invocation_class), make_sel, signature);
        send<void>(invocation, set_target, self);
        send<void>(invocation, set_selector, cmd);
        std::vector<std::uint8_t> value;
        for (std::size_t i = 2; i < layout.args.size(); ++i) {
            value.assign(layout.args[i].size + 8, 0);
            frame_read_arg(*frame, layout, i, value.data());
            send<void>(invocation, set_argument, static_cast<void*>(value.data()), static_cast<std::intptr_t>(i));
        }
        send<void>(self, forward_sel, invocation);
        if (layout.ret.size != 0) {
            value.assign(layout.ret.size + 8, 0);
            send<void>(invocation, get_return, static_cast<void*>(value.data()));
            frame_write_return(*frame, layout, value.data());
        }
        return nullptr;
    }

    send<void>(self, fail_sel, cmd);
    return nullptr;
}

}  // namespace nightcap::darwin::objc
