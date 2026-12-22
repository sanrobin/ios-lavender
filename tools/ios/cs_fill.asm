; cs_fill: out[gid] = gid * K + c0.x, gid = wgid.x * 64 + lid.x, at c1.xy (a5xx).
; K = 0x9e3779b1 is odd, so every slot gets a value only its own invocation
; computes. Inputs: local id in r0.xyz (HLSQ_CS_CNTL_0 LOCALIDREGID 0),
; workgroup id in the shared register r48.xyz (WGIDCONSTID 0xc0: on a5xx it is
; a shared register, Mesa ir3 has_shared_regfile; in r1.x only lane 0 of each
; wave got it, boots 242). The 32-bit multiply is ir3's own
; lowering (mull.u, then two madsh.m16). Generous nops: nothing schedules.
shl.b r2.x, r48.x, 6
mov.u32u32 r2.y, 0x9e3779b1
(rpt5)nop
add.u r2.x, r2.x, r0.x
(rpt5)nop
mull.u r3.x, r2.x, r2.y
shl.b r2.z, r2.x, 2
(rpt5)nop
madsh.m16 r3.x, r2.x, r2.y, r3.x
add.u r4.x, r2.z, c1.x
(rpt5)nop
madsh.m16 r3.x, r2.y, r2.x, r3.x
mov.u32u32 r4.y, c1.y
(rpt5)nop
add.u r3.x, r3.x, c0.x
(rpt5)nop
stg.u32 g[r4.x], r3.x, 1
(rpt5)nop
end
