; fs_const: function constants decide the colour (AIR; written here as the
; test of SweetMetal's newFunctionWithName:constantValues:error:).
;
;     constant bool   use_tint [[function_constant(1)]];
;     constant float4 tint     [[function_constant(7)]];      16 bytes
;     constant uchar  extra    [[function_constant(9)]];      optional
;     fragment float4 fs_const() {
;         float4 c = use_tint ? tint : float4(1, 0, 0, 1);
;         if (is_function_constant_defined(extra)) c.z = extra / 255.0;
;         return c;
;     }
source_filename = "fs_const"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

@use_tint = internal addrspace(2) externally_initialized constant i8 undef, section "air.fc_initializer", align 1
@tint = internal addrspace(2) externally_initialized constant <4 x float> undef, section "air.fc_initializer", align 16
@extra = internal addrspace(2) externally_initialized constant i8 undef, section "air.fc_initializer", align 1

declare i1 @air.is_function_constant_defined(ptr addrspace(2)) local_unnamed_addr
declare float @air.convert.f.f32.u.i8(i8) local_unnamed_addr

define <4 x float> @fs_const() local_unnamed_addr {
  %u = load i8, ptr addrspace(2) @use_tint, align 1
  %t = load <4 x float>, ptr addrspace(2) @tint, align 16
  %b = icmp ne i8 %u, 0
  %c = select i1 %b, <4 x float> %t, <4 x float> <float 1.0, float 0.0, float 0.0, float 1.0>
  %d = tail call i1 @air.is_function_constant_defined(ptr addrspace(2) @extra)
  %e = load i8, ptr addrspace(2) @extra, align 1
  %f = tail call float @air.convert.f.f32.u.i8(i8 %e)
  %g = fmul float %f, 0x3F70101020000000
  %h = insertelement <4 x float> %c, float %g, i64 2
  %r = select i1 %d, <4 x float> %h, <4 x float> %c
  ret <4 x float> %r
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.fragment = !{!2}
!air.function_constants = !{!6, !7, !8}

!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @fs_const, !3, !5}
!3 = !{!4}
!4 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4"}
!5 = !{}
!6 = !{ptr addrspace(2) @use_tint, !"bool", !"use_tint", i32 1, i1 true}
!7 = !{ptr addrspace(2) @tint, !"float4", !"tint", i32 7, i1 true}
!8 = !{ptr addrspace(2) @extra, !"uchar", !"extra", i32 9, i1 false}
