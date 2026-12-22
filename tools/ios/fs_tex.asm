; the fragment colour = texture 0 at the interpolated coordinate (u, v in
; varying locations 0-1; a5xx_draw_state_vc with SG_TEXTURE): out r2.
bary.f r1.x, 0, r0.x
(ei)bary.f r1.y, 1, r0.x
sam.f32 r2.x, r1.x, 0, 0
(sy)(rpt5)nop
end
