; the fragment colour = texture 0 at the interpolated coordinate (u, v in
; varying locations 0-1; a5xx_draw_state_vc with SG_TEXTURE): out r2.
; Boot 294: without the nops between bary.f and sam the sampler read stale
; coordinates (edges up to 16 pixels off while the same varyings drawn as
; colours were exact): an ALU result needs delay slots before a tex reads it.
bary.f r1.x, 0, r0.x
(ei)bary.f r1.y, 1, r0.x
(rpt5)nop
sam.f32 r2.x, r1.x, 0, 0
(sy)(rpt5)nop
end
