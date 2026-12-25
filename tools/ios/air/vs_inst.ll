; vs_inst: where a draw's vertices and instances come from, as AIR (LLVM IR
; in Metal's conventions). Written here, for the indexed and instanced draws:
;
;     struct In { float4 position [[attribute(0)]]; float4 offset [[attribute(1)]]; };  // per vertex, per instance
;     struct Vary { float4 position [[position]]; float4 color; };
;     vertex Vary vs_inst(In in [[stage_in]], uint vid [[vertex_id]], uint iid [[instance_id]],
;                         uint bv [[base_vertex]], uint bi [[base_instance]]) {
;         return { in.position + in.offset, float4(vid >> 2, iid, bv & 15, bi) / 15 };
;     }
;
; Pairs with fs_color.ll.
;   llvm-as vs_inst.ll -o vs_inst.bc
source_filename = "vs_inst"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

%struct.Vary = type { <4 x float>, <4 x float> }

declare <4 x float> @air.convert.f.v4f32.u.v4i32(<4 x i32>) local_unnamed_addr #0

define %struct.Vary @vs_inst(<4 x float> %position, <4 x float> %offset, i32 %vid, i32 %iid, i32 %bv, i32 %bi) local_unnamed_addr {
  %p = fadd fast <4 x float> %position, %offset
  %q = lshr i32 %vid, 2
  %b = and i32 %bv, 15
  %v0 = insertelement <4 x i32> undef, i32 %q, i64 0
  %v1 = insertelement <4 x i32> %v0, i32 %iid, i64 1
  %v2 = insertelement <4 x i32> %v1, i32 %b, i64 2
  %v3 = insertelement <4 x i32> %v2, i32 %bi, i64 3
  %f = call fast <4 x float> @air.convert.f.v4f32.u.v4i32(<4 x i32> %v3)
  %c = fmul fast <4 x float> %f, <float 0x3FB1111120000000, float 0x3FB1111120000000, float 0x3FB1111120000000, float 0x3FB1111120000000>
  %r0 = insertvalue %struct.Vary undef, <4 x float> %p, 0
  %r1 = insertvalue %struct.Vary %r0, <4 x float> %c, 1
  ret %struct.Vary %r1
}

attributes #0 = { nounwind readnone }

!air.version = !{!0}
!air.language_version = !{!1}
!air.vertex = !{!2}

!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @vs_inst, !3, !6}
!3 = !{!4, !5}
!4 = !{!"air.position", !"air.arg_type_name", !"float4", !"air.arg_name", !"position"}
!5 = !{!"air.vertex_output", !"generated(5colorDv4_f)", !"air.arg_type_name", !"float4", !"air.arg_name", !"color"}
!6 = !{!7, !8, !9, !10, !11, !12}
!7 = !{i32 0, !"air.vertex_input", !"air.location_index", i32 0, i32 1, !"air.arg_type_name", !"float4", !"air.arg_name", !"position"}
!8 = !{i32 1, !"air.vertex_input", !"air.location_index", i32 1, i32 1, !"air.arg_type_name", !"float4", !"air.arg_name", !"offset"}
!9 = !{i32 2, !"air.vertex_id", !"air.arg_type_name", !"uint", !"air.arg_name", !"vid"}
!10 = !{i32 3, !"air.instance_id", !"air.arg_type_name", !"uint", !"air.arg_name", !"iid"}
!11 = !{i32 4, !"air.base_vertex", !"air.arg_type_name", !"uint", !"air.arg_name", !"bv"}
!12 = !{i32 5, !"air.base_instance", !"air.arg_type_name", !"uint", !"air.arg_name", !"bi"}
