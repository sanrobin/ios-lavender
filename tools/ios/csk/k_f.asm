; k_f: k_a with the address in c0.xy and the value in c0.z (cs_one's constants)
mov.u32u32 r4.x, c0.x
mov.u32u32 r4.y, c0.y
mov.u32u32 r3.x, c0.z
(rpt5)nop
stg.u32 g[r4.x], r3.x, 1
(rpt5)nop
end
