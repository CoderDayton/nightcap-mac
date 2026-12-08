// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "darwin/objc/objc_call.h"
#include "darwin/objc/objc_runtime.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinObjcForward : public ::testing::Test {
protected:
    void SetUp() override {
        linker_ = load_probe("objc_forward_probe", {}, true);
        objc::tagged_register(1, objc::class_named("Boxed"));
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinObjcForward, ForwardingTargetReceivesIntegerCalls) { EXPECT_EQ(call("_probe_forward_integer"), 103); }

TEST_F(DarwinObjcForward, ForwardingTargetKeepsFloatingPointArguments) { EXPECT_EQ(call("_probe_forward_double"), 10); }

TEST_F(DarwinObjcForward, ForwardingTargetReturnsLargeStructs) { EXPECT_EQ(call("_probe_forward_struct"), 30); }

TEST_F(DarwinObjcForward, ForwardingKeepsStackArguments) { EXPECT_EQ(call("_probe_forward_stack_arguments"), 28); }

TEST_F(DarwinObjcForward, TaggedPointersDispatchThroughTheirClass) {
    const auto payload = probe<unsigned long (*)(objc::Id)>(linker_, "_probe_tagged_payload");
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload(objc::tagged_make(1, 42)), 42u);
    EXPECT_EQ(payload(objc::tagged_make(1, 0x0fffffffffffffffULL)), 0x0fffffffffffffffULL);
}

TEST_F(DarwinObjcForward, TaggedPointersIgnoreReferenceCounting) {
    const auto counting = probe<int (*)(objc::Id)>(linker_, "_probe_tagged_refcounting");
    ASSERT_NE(counting, nullptr);
    EXPECT_EQ(counting(objc::tagged_make(1, 7)), 1);
}

TEST(ObjcTagged, PayloadsRoundTripThroughBothTagForms) {
    EXPECT_TRUE(objc::is_tagged(objc::tagged_make(3, 1)));
    EXPECT_EQ(objc::tagged_payload(objc::tagged_make(3, 99)), 99u);
    EXPECT_EQ(objc::tagged_index(objc::tagged_make(3, 99)), 3u);
    EXPECT_EQ(objc::tagged_index(objc::tagged_make(8 + 5, 1)), 13u);
    EXPECT_EQ(objc::tagged_payload(objc::tagged_make(8 + 5, 99)), 99u);
    EXPECT_FALSE(objc::is_tagged(nullptr));
}

struct Vec2 {
    double x, y;
};
struct Mixed {
    double d;
    long l;
};
struct Floats {
    float a, b;
};
struct Triple {
    long a, b, c;
};

long mix(long a, double b, int c, double d) { return a + static_cast<long>(b * 10) + c + static_cast<long>(d * 100); }
Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Mixed make_mixed(double d, long l) { return {d * 2, l * 3}; }
Floats swap_floats(Floats f) { return {f.b, f.a}; }
Triple make_triple(long n) { return {n, n + 1, n + 2}; }
long sum8(long a, long b, long c, long d, long e, long f, long g, long h) {
    return a + 2 * b + c + d + e + f + 10 * g + 100 * h;
}
Triple pass_triple(Triple t, long k) { return {t.a * k, t.b * k, t.c * k}; }

objc::Imp imp_of(auto* function) { return reinterpret_cast<objc::Imp>(function); }

TEST(ObjcCall, ParsesRegisterAndStackLayout) {
    objc::Signature sig;
    ASSERT_TRUE(objc::parse_signature("d32@0:8d16i24", sig));
    EXPECT_EQ(sig.ret.eightbyte[0], objc::ArgClass::Sse);
    ASSERT_EQ(sig.args.size(), 4u);
    EXPECT_EQ(sig.args[2].sse_first, 0);
    EXPECT_EQ(sig.args[3].gp_first, 2);

    ASSERT_TRUE(objc::parse_signature("{Triple=qqq}24@0:8q16", sig));
    EXPECT_TRUE(sig.ret.memory);
    EXPECT_EQ(sig.args[0].gp_first, 1);

    ASSERT_TRUE(objc::parse_signature("q80@0:8q16q24q32q40q48q56q64q72", sig));
    EXPECT_FALSE(sig.args[5].on_stack);
    EXPECT_TRUE(sig.args[6].on_stack);
    EXPECT_EQ(sig.args[6].stack_offset, 0u);
    EXPECT_EQ(sig.args[7].stack_offset, 8u);
    EXPECT_EQ(sig.stack_bytes, 32u);

    EXPECT_FALSE(objc::parse_signature("q16@0:8b3", sig));
}

TEST(ObjcCall, PassesIntegersAndDoublesInTheirRegisters) {
    objc::Signature sig;
    ASSERT_TRUE(objc::parse_signature("q0q0d0i0d0", sig));
    long a = 7;
    double b = 1.5;
    int c = 3;
    double d = 0.25;
    void* args[] = {&a, &b, &c, &d};
    long result = 0;
    objc::call_with(imp_of(&mix), sig, args, &result);
    EXPECT_EQ(result, 7 + 15 + 3 + 25);
}

TEST(ObjcCall, PassesAndReturnsSmallStructsInRegisters) {
    objc::Signature sig;
    ASSERT_TRUE(objc::parse_signature("{Vec2=dd}0{Vec2=dd}0{Vec2=dd}0", sig));
    Vec2 a{1, 2};
    Vec2 b{10, 20};
    void* args[] = {&a, &b};
    Vec2 result{};
    objc::call_with(imp_of(&add), sig, args, &result);
    EXPECT_EQ(result.x, 11);
    EXPECT_EQ(result.y, 22);

    ASSERT_TRUE(objc::parse_signature("{Mixed=dq}0d0q0", sig));
    double d = 1.5;
    long l = 4;
    void* mixed_args[] = {&d, &l};
    Mixed mixed{};
    objc::call_with(imp_of(&make_mixed), sig, mixed_args, &mixed);
    EXPECT_EQ(mixed.d, 3);
    EXPECT_EQ(mixed.l, 12);

    ASSERT_TRUE(objc::parse_signature("{Floats=ff}0{Floats=ff}0", sig));
    Floats f{1, 2};
    void* float_args[] = {&f};
    Floats swapped{};
    objc::call_with(imp_of(&swap_floats), sig, float_args, &swapped);
    EXPECT_EQ(swapped.a, 2);
    EXPECT_EQ(swapped.b, 1);
}

TEST(ObjcCall, LargeStructsGoThroughMemory) {
    objc::Signature sig;
    ASSERT_TRUE(objc::parse_signature("{Triple=qqq}0q0", sig));
    long n = 5;
    void* args[] = {&n};
    Triple result{};
    objc::call_with(imp_of(&make_triple), sig, args, &result);
    EXPECT_EQ(result.c, 7);

    ASSERT_TRUE(objc::parse_signature("{Triple=qqq}0{Triple=qqq}0q0", sig));
    Triple in{1, 2, 3};
    long k = 10;
    void* by_value[] = {&in, &k};
    objc::call_with(imp_of(&pass_triple), sig, by_value, &result);
    EXPECT_EQ(result.a, 10);
    EXPECT_EQ(result.c, 30);
}

TEST(ObjcCall, ExtraIntegerArgumentsSpillToTheStack) {
    objc::Signature sig;
    ASSERT_TRUE(objc::parse_signature("q0q0q0q0q0q0q0q0q0", sig));
    long values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    void* args[8];
    for (int i = 0; i < 8; ++i) args[i] = &values[i];
    long result = 0;
    objc::call_with(imp_of(&sum8), sig, args, &result);
    EXPECT_EQ(result, 1 + 4 + 3 + 4 + 5 + 6 + 70 + 800);
}

}  // namespace
}  // namespace nightcap::darwin
