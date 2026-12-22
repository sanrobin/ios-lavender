; k_e: k_a plus add.u r3.x, r3.x, c0.x; shl.b r3.x, r3.x, 1; mov.u32u32 r2.y, 0x9e3779b1; mull.u r3.y, r3.x, r2.y; madsh.m16 r3.x, r3.x, r2.y, r3.y
mov.u32u32 r4.x, c1.x
mov.u32u32 r4.y, c1.y
mov.u32u32 r3.x, c0.x
(rpt5)nop
add.u r3.x, r3.x, c0.x
(rpt5)nop
shl.b r3.x, r3.x, 1
mov.u32u32 r2.y, 0x9e3779b1
(rpt5)nop
mull.u r3.y, r3.x, r2.y
(rpt5)nop
madsh.m16 r3.x, r3.x, r2.y, r3.y
(rpt5)nop
stg.u32 g[r4.x], r3.x, 1
(rpt5)nop
end
