// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_METAL_TEST_SHADERS_H_
#define NIGHTCAP_TESTS_METAL_TEST_SHADERS_H_

namespace nightcap::metal {

// position = attribute 0 + the float4 in buffer 1; varying 0 = attribute 1.
inline constexpr const char* kVertexShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float>, <4 x float> }> @main0(<4 x float> %pos, <4 x float> %color, ptr addrspace(1) %u) {
  %offset = load <4 x float>, ptr addrspace(1) %u, align 16
  %moved = fadd <4 x float> %pos, %offset
  %a = insertvalue <{ <4 x float>, <4 x float> }> undef, <4 x float> %color, 0
  %b = insertvalue <{ <4 x float>, <4 x float> }> %a, <4 x float> %moved, 1
  ret <{ <4 x float>, <4 x float> }> %b
}
!air.vertex = !{!0}
!0 = !{ptr @main0, !1, !4}
!1 = !{!2, !3}
!2 = !{!"air.vertex_output", !"user(locn0)", !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!3 = !{!"air.position", !"air.arg_type_name", !"float4", !"air.arg_name", !"gl_Position"}
!4 = !{!5, !6, !7}
!5 = !{i32 0, !"air.vertex_input", !"air.location_index", i32 0, i32 1, !"air.arg_type_name", !"float4", !"air.arg_name", !"pos"}
!6 = !{i32 1, !"air.vertex_input", !"air.location_index", i32 1, i32 1, !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!7 = !{i32 2, !"air.buffer", !"air.buffer_size", i32 16, !"air.location_index", i32 1, i32 1, !"air.read", !"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"U", !"air.arg_name", !"u"}
)air";

// colour = varying 0 * the float4 in buffer 0.
inline constexpr const char* kTintFragmentShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float> }> @main0(<4 x float> %color, ptr addrspace(1) %u) {
  %tint = load <4 x float>, ptr addrspace(1) %u, align 16
  %c = fmul <4 x float> %color, %tint
  %r = insertvalue <{ <4 x float> }> undef, <4 x float> %c, 0
  ret <{ <4 x float> }> %r
}
!air.fragment = !{!0}
!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!3 = !{!4, !5}
!4 = !{i32 0, !"air.fragment_input", !"user(locn0)", !"air.center", !"air.perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!5 = !{i32 1, !"air.buffer", !"air.buffer_size", i32 16, !"air.location_index", i32 0, i32 1, !"air.read", !"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"U", !"air.arg_name", !"u"}
)air";

// colour = (position.xy * the float4 in buffer 0, 0, 1).
inline constexpr const char* kPositionFragmentShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float> }> @main0(<4 x float> %pos, ptr addrspace(1) %u) {
  %k = load <4 x float>, ptr addrspace(1) %u, align 16
  %m = fmul <4 x float> %pos, %k
  %c = insertelement <4 x float> %m, float 1.000000e+00, i32 3
  %r = insertvalue <{ <4 x float> }> undef, <4 x float> %c, 0
  ret <{ <4 x float> }> %r
}
!air.fragment = !{!0}
!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!3 = !{!4, !5}
!4 = !{i32 0, !"air.position", !"air.center", !"air.no_perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"pos"}
!5 = !{i32 1, !"air.buffer", !"air.buffer_size", i32 16, !"air.location_index", i32 0, i32 1, !"air.read", !"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"U", !"air.arg_name", !"u"}
)air";

// colour = the texel of texture 0 under the fragment, with green = its width / 32.
inline constexpr const char* kTexelFragmentShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float> }> @main0(<4 x float> %pos, ptr addrspace(1) %t) {
  %xy = shufflevector <4 x float> %pos, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %at = fptoui <2 x float> %xy to <2 x i32>
  %texel = call <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1) %t, <2 x i32> %at, i32 0)
  %w = call i32 @air.get_width_texture_2d(ptr addrspace(1) %t, i32 0)
  %wf = uitofp i32 %w to float
  %g = fmul float %wf, 3.125000e-02
  %c = insertelement <4 x float> %texel, float %g, i32 1
  %r = insertvalue <{ <4 x float> }> undef, <4 x float> %c, 0
  ret <{ <4 x float> }> %r
}
declare <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1), <2 x i32>, i32)
declare i32 @air.get_width_texture_2d(ptr addrspace(1), i32)
!air.fragment = !{!0}
!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!3 = !{!4, !5}
!4 = !{i32 0, !"air.position", !"air.center", !"air.no_perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"pos"}
!5 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"t"}
)air";

// colour = the texel of texture 0 under the fragment, with blue = its height / 32.
inline constexpr const char* kTexelHeightFragmentShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float> }> @main0(<4 x float> %pos, ptr addrspace(1) %t) {
  %xy = shufflevector <4 x float> %pos, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %at = fptoui <2 x float> %xy to <2 x i32>
  %texel = call <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1) %t, <2 x i32> %at, i32 0)
  %h = call i32 @air.get_height_texture_2d(ptr addrspace(1) %t, i32 0)
  %hf = uitofp i32 %h to float
  %b = fmul float %hf, 3.125000e-02
  %c = insertelement <4 x float> %texel, float %b, i32 2
  %r = insertvalue <{ <4 x float> }> undef, <4 x float> %c, 0
  ret <{ <4 x float> }> %r
}
declare <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1), <2 x i32>, i32)
declare i32 @air.get_height_texture_2d(ptr addrspace(1), i32)
!air.fragment = !{!0}
!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!3 = !{!4, !5}
!4 = !{i32 0, !"air.position", !"air.center", !"air.no_perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"pos"}
!5 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"t"}
)air";

inline constexpr const char* kTextureFragmentShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define <{ <4 x float> }> @main0(<4 x float> %uv4, ptr addrspace(1) %t, ptr addrspace(2) %s) {
  %uv = shufflevector <4 x float> %uv4, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %c = call <4 x float> @air.sample_texture_2d.v4f32(ptr addrspace(1) %t, ptr addrspace(2) %s, <2 x float> %uv, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.000000e+00)
  %r = insertvalue <{ <4 x float> }> undef, <4 x float> %c, 0
  ret <{ <4 x float> }> %r
}
declare <4 x float> @air.sample_texture_2d.v4f32(ptr addrspace(1), ptr addrspace(2), <2 x float>, i1, <2 x i32>, i1, float)
!air.fragment = !{!0}
!0 = !{ptr @main0, !1, !3}
!1 = !{!2}
!2 = !{!"air.render_target", i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!3 = !{!4, !5, !6}
!4 = !{i32 0, !"air.fragment_input", !"user(locn0)", !"air.center", !"air.perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"uv"}
!5 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"t"}
!6 = !{i32 2, !"air.sampler", !"air.location_index", i32 0, i32 1, !"air.arg_type_name", !"sampler", !"air.arg_name", !"s"}
)air";

// buffer 0[x] = buffer 1[0] + x, for each thread's x in the grid.
inline constexpr const char* kKernelShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define void @main0(ptr addrspace(1) %out, ptr addrspace(1) %in, <3 x i32> %gid) {
  %x = extractelement <3 x i32> %gid, i32 0
  %i = zext i32 %x to i64
  %base = load i32, ptr addrspace(1) %in, align 4
  %sum = add i32 %base, %x
  %p = getelementptr inbounds i32, ptr addrspace(1) %out, i64 %i
  store i32 %sum, ptr addrspace(1) %p, align 4
  ret void
}
!air.kernel = !{!0}
!0 = !{ptr @main0, !1, !2}
!1 = !{}
!2 = !{!3, !4, !5}
!3 = !{i32 0, !"air.buffer", !"air.buffer_size", i32 4, !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"Out", !"air.arg_name", !"out"}
!4 = !{i32 1, !"air.buffer", !"air.buffer_size", i32 4, !"air.location_index", i32 1, i32 1, !"air.read", !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"In", !"air.arg_name", !"in"}
!5 = !{i32 2, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint3", !"air.arg_name", !"gid"}
)air";

// buffer 0[0] = mix(buffer 1[0], buffer 1[1], buffer 1[2]).
inline constexpr const char* kMixKernelShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define void @main0(ptr addrspace(1) %out, ptr addrspace(1) %in) {
  %yp = getelementptr inbounds float, ptr addrspace(1) %in, i64 1
  %ap = getelementptr inbounds float, ptr addrspace(1) %in, i64 2
  %x = load float, ptr addrspace(1) %in, align 4
  %y = load float, ptr addrspace(1) %yp, align 4
  %a = load float, ptr addrspace(1) %ap, align 4
  %mixed = call float @air.mix.f32(float %x, float %y, float %a)
  store float %mixed, ptr addrspace(1) %out, align 4
  ret void
}
declare float @air.mix.f32(float, float, float)
!air.kernel = !{!0}
!0 = !{ptr @main0, !1, !2}
!1 = !{}
!2 = !{!3, !4}
!3 = !{i32 0, !"air.buffer", !"air.buffer_size", i32 4, !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"Out", !"air.arg_name", !"out"}
!4 = !{i32 1, !"air.buffer", !"air.buffer_size", i32 12, !"air.location_index", i32 1, i32 1, !"air.read", !"air.arg_type_size", i32 12, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"In", !"air.arg_name", !"in"}
)air";

// texture 0 at each thread's (x, y) = 10 * y + x.
inline constexpr const char* kTextureKernelShader = R"air(
target triple = "air64-apple-macosx10.11.0"
define void @main0(ptr addrspace(1) %t, <3 x i32> %gid) {
  %xy = shufflevector <3 x i32> %gid, <3 x i32> undef, <2 x i32> <i32 0, i32 1>
  %x = extractelement <3 x i32> %gid, i32 0
  %y = extractelement <3 x i32> %gid, i32 1
  %row = mul i32 %y, 10
  %value = add i32 %row, %x
  %texel = insertelement <4 x i32> zeroinitializer, i32 %value, i32 0
  call void @air.write_texture_2d.u.v4i32(ptr addrspace(1) %t, <2 x i32> %xy, <4 x i32> %texel, i32 0)
  ret void
}
declare void @air.write_texture_2d.u.v4i32(ptr addrspace(1), <2 x i32>, <4 x i32>, i32)
!air.kernel = !{!0}
!0 = !{ptr @main0, !1, !2}
!1 = !{}
!2 = !{!3, !4}
!3 = !{i32 0, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.write", !"air.arg_type_name", !"texture2d<uint, write>", !"air.arg_name", !"t"}
!4 = !{i32 1, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint3", !"air.arg_name", !"gid"}
)air";

}

#endif
