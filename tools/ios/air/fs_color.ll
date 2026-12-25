; fs_color: the interpolated colour out, as AIR (LLVM IR in Metal's
; conventions). Written here, for SweetMetal's first compiled draw:
;
;     fragment float4 fs_color(Vary in [[stage_in]]) { return in.color; }
;
; Pairs with QuartzCore's std_vert0_lpf, whose color output is the first
; user varying (VARYING_SLOT_VAR0), as this input is.
;   llvm-as fs_color.ll -o fs_color.bc
source_filename = "fs_color"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

define <4 x float> @fs_color(<4 x float> %color) local_unnamed_addr {
  ret <4 x float> %color
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.fragment = !{!2}

!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @fs_color, !3, !5}
!3 = !{!4}
!4 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4"}
!5 = !{!6}
!6 = !{i32 0, !"air.fragment_input", !"generated(5colorDv4_f)", !"air.center", !"air.perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
