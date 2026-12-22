; out[gid] = in[gid] + c0.x, gid = r48.x * 64 + r0.x (64 a workgroup)
; c1.xy = out, c1.zw = in. The first ldg of these tests (sgtest step 4).
shl.b r2.x, r48.x, 6
(rpt5)nop
add.u r2.x, r2.x, r0.x
(rpt5)nop
shl.b r2.z, r2.x, 2
(rpt5)nop
add.u r4.x, r2.z, c1.z
mov.u32u32 r4.y, c1.w
add.u r5.x, r2.z, c1.x
mov.u32u32 r5.y, c1.y
(rpt5)nop
ldg.u32 r3.x, g[r4.x], 1
(sy)add.u r3.x, r3.x, c0.x
(rpt5)nop
stg.u32 g[r5.x], r3.x, 1
(rpt5)nop
end
