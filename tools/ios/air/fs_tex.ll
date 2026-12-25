; fs_tex: texture sampling (AIR; written here as the test of SweetMetal's
; textures and samplers with compiled shaders). It pairs with QuartzCore's
; std_vert0_lpf, whose first user varying is the colour: its xy are the
; texture coordinate here.
;
;     constexpr sampler nearest(address::repeat);
;     constant uchar mode [[function_constant(1)]];
;     fragment float4 fs_tex(Vary in [[stage_in]], texture2d<float> a [[texture(0)]],
;                            texture2d<float> b [[texture(3)]], sampler s [[sampler(1)]]) {
;         return mode == 0 ? a.sample(s, in.color.xy) : mode == 1 ? b.sample(nearest, in.color.xy)
;              : a.sample(s, in.color.xy) + b.sample(nearest, in.color.xy);
;     }
source_filename = "fs_tex"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

@mode = internal addrspace(2) externally_initialized constant i8 undef, section "air.fc_initializer", align 1
@__air_sampler_state = internal addrspace(2) constant i64 -9188470239253757806, align 8

declare { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1), ptr addrspace(2), <2 x float>, i1, <2 x i32>, i1, float, float, i32) local_unnamed_addr

define <4 x float> @fs_tex(<4 x float> %color, ptr addrspace(1) %a, ptr addrspace(1) %b, ptr addrspace(2) %s) local_unnamed_addr {
  %uv = shufflevector <4 x float> %color, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %m = load i8, ptr addrspace(2) @mode, align 1
  %m0 = icmp eq i8 %m, 0
  br i1 %m0, label %one, label %rest

one:
  %r1 = tail call { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) %a, ptr addrspace(2) %s, <2 x float> %uv, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.0, float 0.0, i32 0)
  %c1 = extractvalue { <4 x float>, i8 } %r1, 0
  ret <4 x float> %c1

rest:
  %r2 = tail call { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) %b, ptr addrspace(2) @__air_sampler_state, <2 x float> %uv, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.0, float 0.0, i32 0)
  %c2 = extractvalue { <4 x float>, i8 } %r2, 0
  %m1 = icmp eq i8 %m, 1
  br i1 %m1, label %two, label %both

two:
  ret <4 x float> %c2

both:
  %r3 = tail call { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) %a, ptr addrspace(2) %s, <2 x float> %uv, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.0, float 0.0, i32 0)
  %c3 = extractvalue { <4 x float>, i8 } %r3, 0
  %c4 = fadd <4 x float> %c2, %c3
  ret <4 x float> %c4
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.fragment = !{!2}
!air.function_constants = !{!10}
!air.sampler_states = !{!11}

!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @fs_tex, !3, !5}
!3 = !{!4}
!4 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4"}
!5 = !{!6, !7, !8, !9}
!6 = !{i32 0, !"air.fragment_input", !"generated(5colorDv4_f)", !"air.center", !"air.perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!7 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"a"}
!8 = !{i32 2, !"air.texture", !"air.location_index", i32 3, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"b"}
!9 = !{i32 3, !"air.sampler", !"air.location_index", i32 1, i32 1, !"air.arg_type_name", !"sampler", !"air.arg_name", !"s"}
!10 = !{ptr addrspace(2) @mode, !"uchar", !"mode", i32 1, i1 true}
!11 = !{!"air.sampler_state", ptr addrspace(2) @__air_sampler_state}
