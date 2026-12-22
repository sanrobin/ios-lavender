; the fragment colour = the vertex colour, interpolated (a5xx_draw_state_vc):
; the i/j pair in r0.xy (HLSQ_CONTROL_3 IJ_PERSP_PIXEL), the varying at
; locations 0-3, out r1 (SP_FS_OUTPUT_REG[0]); (ei) on the last bary.f.
bary.f r1.x, 0, r0.x
bary.f r1.y, 1, r0.x
bary.f r1.z, 2, r0.x
(ei)bary.f r1.w, 3, r0.x
(rpt5)nop
end
