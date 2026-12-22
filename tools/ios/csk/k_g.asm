; k_g: k_a with f32 moves (as cs_one): address c1.xy, value c0.x
mov.f32f32 r4.x, c1.x
mov.f32f32 r4.y, c1.y
mov.f32f32 r3.x, c0.x
(rpt5)nop
stg.u32 g[r4.x], r3.x, 1
(rpt5)nop
end
