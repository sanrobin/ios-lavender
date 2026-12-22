#!/usr/bin/env python3
"""The register state of one a5xx triangle draw in bypass mode, as a C table.

  a5xx-tri-state.py a5xx.xml.h a5xx.xml > tri_state.h
  a5xx-tri-state.py a5xx.xml.h a5xx.xml --c > a5xx_draw.h
  a5xx-tri-state.py a5xx.xml.h a5xx.xml --c-vc > a5xx_draw_vc.h
The second form writes a C function a5xx_draw_state() instead, with the
render target (address, size, pitch, colour swap), the shaders (address,
length, registers, FS constants) and the vertex buffer as parameters
(struct a5xx_draw): the state sgpu's sg_draw emits.

a5xx.xml.h: Linux's drivers/gpu/drm/msm/adreno/a5xx.xml.h; a5xx.xml: Mesa's
src/freedreno/registers/adreno/a5xx.xml (fallback for names the header lacks).
The sequence follows Mesa's a5xx driver (fd5_emit_restore,
fd5_emit_sysmem_prep, fd5_program_emit, fd5_emit_state). Entries are
{register, count, values...}; TRI_*_AT are the indices of the address words
the caller fills in (render target, VS, FS, vertex buffer).
"""
import re, struct, sys
H = open(sys.argv[1]).read()
regs = {m[0]: int(m[1], 16) for m in re.findall(r'#define REG_A5XX_(\w+)\s+(0x[0-9a-f]+)', H)}
idx = {m[0]: (int(m[1], 16), int(m[2], 16)) for m in re.findall(r'REG_A5XX_(\w+)\(uint32_t i0\) \{ return (0x[0-9a-f]+) \+ (0x[0-9a-f]+)\*i0', H)}
sh = {m[0]: int(m[1]) for m in re.findall(r'#define A5XX_(\w+)__SHIFT\s+(\d+)', H)}
mk = {m[0]: int(m[1], 16) for m in re.findall(r'#define A5XX_(\w+)__MASK\s+(0x[0-9a-f]+)', H)}
bits = {m[0]: int(m[1], 16) for m in re.findall(r'#define A5XX_(\w+)\s+(0x[0-9a-f]+)\s*$', H, re.M)}
import xml.etree.ElementTree as ET
X = ET.parse(sys.argv[2]).getroot()
def _x():
    for d in X.iter():
        if d.tag.endswith('domain') and d.get('name') == 'A5XX':
            for e in d:
                if e.tag.endswith('reg32') or e.tag.endswith('reg64'):
                    regs.setdefault(e.get('name'), int(e.get('offset'), 0))
                elif e.tag.endswith('array') and e.get('name'):
                    for r in e:
                        if r.tag.endswith('reg32') or r.tag.endswith('reg64'):
                            idx.setdefault(e.get('name') + '_' + r.get('name'), (int(e.get('offset'), 0) + int(r.get('offset'), 0), int(e.get('stride'), 0)))
    for r in X.iter():
        if r.tag.endswith('reg32') and r.get('name'):
            for b in r:
                if b.tag.endswith('bitfield'):
                    lo = int(b.get('pos', b.get('low'))); hi = int(b.get('pos', b.get('high')))
                    n = r.get('name') + '_' + b.get('name')
                    sh.setdefault(n, lo); mk.setdefault(n, ((1 << (hi - lo + 1)) - 1) << lo)
                    if b.get('pos') is not None: bits.setdefault(n, 1 << lo)
def R(name, i=None):
    if i is None: return regs[name]
    b, s = idx[name]; return b + s * i
class E(str):
    """A C expression over struct a5xx_draw *p (the --c form)."""
    def _w(self, o): return o if isinstance(o, E) else '%#xu' % o if isinstance(o, int) else repr(o)
    def __or__(self, o): return E('(%s | %s)' % (self, self._w(o)))
    __ror__ = __or__
    def __sub__(self, o): return E('(%s - %s)' % (self, self._w(o)))
    def __mul__(self, o): return E('(%s * %s)' % (self, self._w(o)))
    __rmul__ = __mul__
    def __rshift__(self, o): return E('(%s >> %s)' % (self, self._w(o)))
    def __truediv__(self, o): return E('((float)%s / %s)' % (self, o))
def F(name, v):
    assert name in sh, name
    if isinstance(v, E):
        return E('((%s << %d) & %#xu)' % (v, sh[name], mk[name]))
    out = (v << sh[name]) & mk[name]
    assert out >> sh[name] == v, (name, v)
    return out
def B(name): return bits[name]
def fl(x):
    if isinstance(x, E): return E('a5xx_fl(%s)' % x)
    return struct.unpack('<I', struct.pack('<f', x))[0]
_x()
VC = sys.argv[3:] == ['--c-vc']   # a5xx_draw_state_vc: a second attribute (colour, offset 16) to the FS as a varying
SYM = sys.argv[3:] == ['--c'] or VC
if SYM:
    W, H_, PITCH = E('p->width'), E('p->height'), E('p->pitch')
    VSU, FSU, FSC, VSR, FSR = E('p->vs_units'), E('p->fs_units'), E('p->fs_constlen'), E('p->vs_regs'), E('p->fs_regs')
    SWAP = F('RB_MRT_BUF_INFO_COLOR_SWAP', E('p->swap'))
    VBSZ, VBST = E('p->vb_size'), E('p->vb_stride')
else:
    W = H_ = 256
    PITCH, VSU, FSU, FSC, VSR, FSR, SWAP, VBSZ, VBST = W * 4, 1, 1, 1, 1, 1, 0, 48, 16
ADDR = ['p->rt', 'p->vs', 'p->fs', 'p->vb']
def A(i, hi):
    """address word: patched by the caller (table form) or a parameter (--c)"""
    if SYM: return E('(uint32_t)(%s >> %d)' % (ADDR[i], 32 if hi else 0))
    return (0xBBBB0000 if hi else 0xAAAA0000) | i
NONE = 0xfc     # regid(63, 0)
seq = []        # (reg, [values], comment)
def w(reg, vals, c):
    seq.append((reg, vals if isinstance(vals, list) else [vals], c))
# --- fd5_emit_restore (subset) ---
w(R('HLSQ_UPDATE_CNTL'), 0xfffff, 'HLSQ_UPDATE_CNTL')
w(R('PC_RESTART_INDEX'), 0xffffffff, 'PC_RESTART_INDEX')
w(R('PC_RASTER_CNTL'), 0x12, 'PC_RASTER_CNTL: fill triangles front and back')
w(R('GRAS_SU_CONSERVATIVE_RAS_CNTL'), 0, 'GRAS_SU_CONSERVATIVE_RAS_CNTL')
w(R('GRAS_SC_SCREEN_SCISSOR_CNTL'), 0, 'GRAS_SC_SCREEN_SCISSOR_CNTL')
w(R('SP_VS_CONFIG_MAX_CONST'), 0, 'SP_VS_CONFIG_MAX_CONST')
w(R('SP_FS_CONFIG_MAX_CONST'), 0, 'SP_FS_CONFIG_MAX_CONST')
w(R('RB_MODE_CNTL'), 0x40 | F('RB_MODE_CNTL_HIGHESTBANKBIT', 1), 'RB_MODE_CNTL')
w(R('RB_DBG_ECO_CNTL'), 0x00100000 | (1 << 9), 'RB_DBG_ECO_CNTL (a512: dp2 clock gating off)')
w(R('VFD_MODE_CNTL'), 0, 'VFD_MODE_CNTL')
w(R('PC_MODE_CNTL'), 0x1f, 'PC_MODE_CNTL')
w(R('SP_MODE_CNTL'), 0xc, 'SP_MODE_CNTL (as the blit)')
w(R('SP_DBG_ECO_CNTL'), 0x800, 'SP_DBG_ECO_CNTL')
w(R('TPL1_MODE_CNTL'), 0x444 | F('TPL1_MODE_CNTL_HIGHESTBANKBIT', 1), 'TPL1_MODE_CNTL')
w(R('HLSQ_TIMEOUT_THRESHOLD_0'), [0x80, 0], 'HLSQ_TIMEOUT_THRESHOLD_0/1')
w(R('VPC_DBG_ECO_CNTL'), B('VPC_DBG_ECO_CNTL_ALLFLATOPTDIS') | (1 << 23), 'VPC_DBG_ECO_CNTL: ALLFLATOPTDIS, LMLOADKILLDIS (a512)')
w(R('HLSQ_MODE_CNTL'), 0x2, 'HLSQ_MODE_CNTL (as the blit)')
w(R('VPC_MODE_CNTL'), 0, 'VPC_MODE_CNTL')
w(R('GRAS_SC_BIN_CNTL'), 0, 'GRAS_SC_BIN_CNTL')
w(R('VPC_FS_PRIMITIVEID_CNTL'), 0xff, 'VPC_FS_PRIMITIVEID_CNTL')
w(R('PC_GS_PARAM'), 0, 'PC_GS_PARAM')
w(R('PC_HS_PARAM'), 0, 'PC_HS_PARAM')
w(R('TPL1_TP_FS_ROTATION_CNTL'), 0, 'TPL1_TP_FS_ROTATION_CNTL')
w(R('GRAS_CL_ARRAY_SIZE'), 0, 'GRAS_CL_ARRAY_SIZE')
w(R('GRAS_SU_LAYERED'), 0, 'GRAS_SU_LAYERED')
w(R('VPC_SO_BUF_CNTL'), 0, 'VPC_SO_BUF_CNTL')
w(R('PC_GS_LAYERED'), 0, 'PC_GS_LAYERED')
w(R('SP_HS_CTRL_REG0'), 0, 'SP_HS_CTRL_REG0')
w(R('SP_GS_CTRL_REG0'), 0, 'SP_GS_CTRL_REG0')
w(R('TPL1_VS_TEX_COUNT'), [0, 0, 0, 0], 'TPL1_VS/HS/DS/GS_TEX_COUNT')
w(R('TPL1_FS_TEX_COUNT'), [0, 0], 'TPL1_FS/CS_TEX_COUNT')
w(R('RB_CLEAR_CNTL'), 0, 'RB_CLEAR_CNTL')
w(R('RB_RENDER_CNTL'), 0, 'RB_RENDER_CNTL: 3D (the 2D blit sets 0x8)')
# --- fd5_emit_sysmem_prep (after the CCU/bypass prologue) ---
w(R('GRAS_SC_WINDOW_SCISSOR_TL'), [0, F('GRAS_SC_WINDOW_SCISSOR_BR_X', W - 1) | F('GRAS_SC_WINDOW_SCISSOR_BR_Y', H_ - 1)], 'GRAS_SC_WINDOW_SCISSOR_TL/BR')
w(R('RB_RESOLVE_CNTL_1'), [0, F('RB_RESOLVE_CNTL_2_X', W - 1) | F('RB_RESOLVE_CNTL_2_Y', H_ - 1)], 'RB_RESOLVE_CNTL_1/2')
w(R('RB_WINDOW_OFFSET'), 0, 'RB_WINDOW_OFFSET')
w(R('VPC_SO_OVERRIDE'), 0, 'VPC_SO_OVERRIDE')
# emit_zs: none
w(R('RB_DEPTH_BUFFER_INFO'), [0, 0, 0, 0, 0], 'RB_DEPTH_BUFFER_*: DEPTH5_NONE')
w(R('GRAS_SU_DEPTH_BUFFER_INFO'), 0, 'GRAS_SU_DEPTH_BUFFER_INFO')
w(R('RB_DEPTH_FLAG_BUFFER_BASE_LO'), [0, 0, 0], 'RB_DEPTH_FLAG_BUFFER_*')
w(R('RB_STENCIL_INFO'), 0, 'RB_STENCIL_INFO')
# emit_mrt: RT0 = the target (patched in C), RT1-7 off
MRT0 = len(seq)
w(R('RB_MRT_BUF_INFO', 0), [F('RB_MRT_BUF_INFO_COLOR_FORMAT', 48) | SWAP, F('RB_MRT_PITCH', PITCH >> 6), F('RB_MRT_ARRAY_PITCH', PITCH * H_ >> 6), A(0, 0), A(0, 1)], 'RB_MRT[0] INFO RGBA8 linear, PITCH, ARRAY_PITCH, BASE (patched)')
w(R('SP_FS_MRT_REG', 0), F('SP_FS_MRT_REG_COLOR_FORMAT', 48), 'SP_FS_MRT_REG[0]')
w(R('RB_MRT_FLAG_BUFFER', 0), [0, 0, 0, 0], 'RB_MRT_FLAG_BUFFER[0]')
for i in range(1, 8):
    w(R('RB_MRT_BUF_INFO', i), [0, 0, 0, 0, 0], 'RB_MRT[%d] off' % i)
    w(R('SP_FS_MRT_REG', i), 0, 'SP_FS_MRT_REG[%d]' % i)
    w(R('RB_MRT_FLAG_BUFFER', i), [0, 0, 0, 0], 'RB_MRT_FLAG_BUFFER[%d]' % i)
# emit_msaa(1)
w(R('TPL1_TP_RAS_MSAA_CNTL'), [0, B('TPL1_TP_DEST_MSAA_CNTL_MSAA_DISABLE')], 'TPL1 MSAA: one sample')
w(R('RB_RAS_MSAA_CNTL'), [0, B('RB_DEST_MSAA_CNTL_MSAA_DISABLE')], 'RB MSAA: one sample')
w(R('GRAS_SC_RAS_MSAA_CNTL'), [0, B('GRAS_SC_DEST_MSAA_CNTL_MSAA_DISABLE')], 'GRAS MSAA: one sample')
# --- program: VS (input r0 = position, output r0), FS (c0 -> r0) ---
w(R('HLSQ_VS_CONFIG'), [B('HLSQ_VS_CONFIG_ENABLED'), F('HLSQ_FS_CONFIG_CONSTOBJECTOFFSET', 1) | F('HLSQ_FS_CONFIG_SHADEROBJOFFSET', 63) | B('HLSQ_FS_CONFIG_ENABLED'),
    F('HLSQ_HS_CONFIG_CONSTOBJECTOFFSET', 2) | F('HLSQ_HS_CONFIG_SHADEROBJOFFSET', 63), F('HLSQ_DS_CONFIG_CONSTOBJECTOFFSET', 2) | F('HLSQ_DS_CONFIG_SHADEROBJOFFSET', 63),
    F('HLSQ_GS_CONFIG_CONSTOBJECTOFFSET', 2) | F('HLSQ_GS_CONFIG_SHADEROBJOFFSET', 63)], 'HLSQ_VS/FS/HS/DS/GS_CONFIG')
w(R('HLSQ_CS_CONFIG'), 0, 'HLSQ_CS_CONFIG')
w(R('HLSQ_VS_CNTL'), [F('HLSQ_VS_CNTL_INSTRLEN', VSU), F('HLSQ_FS_CNTL_INSTRLEN', FSU), 0, 0, 0], 'HLSQ_VS/FS/HS/DS/GS_CNTL')
w(R('SP_VS_CONFIG'), [B('SP_VS_CONFIG_ENABLED'), F('SP_FS_CONFIG_CONSTOBJECTOFFSET', 1) | F('SP_FS_CONFIG_SHADEROBJOFFSET', 63) | B('SP_FS_CONFIG_ENABLED'),
    F('SP_HS_CONFIG_CONSTOBJECTOFFSET', 2) | F('SP_HS_CONFIG_SHADEROBJOFFSET', 63), F('SP_DS_CONFIG_CONSTOBJECTOFFSET', 2) | F('SP_DS_CONFIG_SHADEROBJOFFSET', 63),
    F('SP_GS_CONFIG_CONSTOBJECTOFFSET', 2) | F('SP_GS_CONFIG_SHADEROBJOFFSET', 63)], 'SP_VS/FS/HS/DS/GS_CONFIG')
w(R('SP_CS_CONFIG'), 0, 'SP_CS_CONFIG')
w(R('HLSQ_VS_CONSTLEN'), [0, VSU], 'HLSQ_VS_CONSTLEN/INSTRLEN')
w(R('HLSQ_FS_CONSTLEN'), [FSC, FSU], 'HLSQ_FS_CONSTLEN/INSTRLEN')
for s in ('HS', 'DS', 'GS', 'CS'):
    w(R('HLSQ_%s_CONSTLEN' % s), [0, 0], 'HLSQ_%s_CONSTLEN/INSTRLEN' % s)
w(R('SP_VS_CTRL_REG0'), F('SP_VS_CTRL_REG0_FULLREGFOOTPRINT', VSR) | B('SP_VS_CTRL_REG0_BUFFER') | 0x2, 'SP_VS_CTRL_REG0')
# varyings (VC): Mesa ir3_link_shaders: the FS input first (loc 0-3), the position after it (loc 4-7)
NV = 4 if VC else 0
if VC:
    w(R('VPC_VAR_DISABLE', 0), [0xfffffff0] + [0xffffffff] * 3, 'VPC_VAR_DISABLE: varying components 0-3')
    w(R('SP_VS_OUT_REG', 0), F('SP_VS_OUT_REG_A_REGID', 4) | F('SP_VS_OUT_REG_A_COMPMASK', 0xf) |
      F('SP_VS_OUT_REG_B_REGID', 0) | F('SP_VS_OUT_REG_B_COMPMASK', 0xf), 'SP_VS_OUT_REG[0]: colour = r1, position = r0')
    w(R('SP_VS_VPC_DST_REG', 0), F('SP_VS_VPC_DST_REG_OUTLOC1', 4), 'SP_VS_VPC_DST_REG[0]: colour at 0, position at 4')
else:
    w(R('VPC_VAR_DISABLE', 0), [0xffffffff] * 4, 'VPC_VAR_DISABLE: no varyings')
    w(R('SP_VS_OUT_REG', 0), F('SP_VS_OUT_REG_A_REGID', 0) | F('SP_VS_OUT_REG_A_COMPMASK', 0xf), 'SP_VS_OUT_REG[0]: position = r0.xyzw')
    w(R('SP_VS_VPC_DST_REG', 0), 0, 'SP_VS_VPC_DST_REG[0]: position at loc 0')
VSOBJ = len(seq)
w(R('SP_VS_OBJ_START_LO'), [A(1, 0), A(1, 1)], 'SP_VS_OBJ_START (patched)')
w(R('PC_PRIM_VTX_CNTL'), 0, 'PC_PRIM_VTX_CNTL')
w(R('SP_PRIMITIVE_CNTL'), F('SP_PRIMITIVE_CNTL_VSOUT', 2 if VC else 1), 'SP_PRIMITIVE_CNTL')
w(R('VPC_CNTL_0'), F('VPC_CNTL_0_STRIDE_IN_VPC', 4 + NV) | (B('VPC_CNTL_0_VARYING') if VC else 0) | 0x10000, 'VPC_CNTL_0')
FSOBJ = len(seq)
w(R('SP_FS_OBJ_START_LO'), [A(2, 0), A(2, 1)], 'SP_FS_OBJ_START (patched)')
w(R('HLSQ_CONTROL_0_REG'), [0x880, F('HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD', 63), 0xfcfcfcfc, 0xfcfcfc00 if VC else 0xfcfcfcfc, 0xfcfcfcfc],
  'HLSQ_CONTROL_0..4: ' + ('IJ_PERSP_PIXEL in r0.xy' if VC else 'no sysvals'))
w(R('SP_FS_CTRL_REG0'), (E('p->fs_ctrl') if VC else 0) | 0x40002 | (B('SP_FS_CTRL_REG0_VARYING') if VC else 0) | B('SP_FS_CTRL_REG0_BUFFER') |
  F('SP_FS_CTRL_REG0_FULLREGFOOTPRINT', FSR), 'SP_FS_CTRL_REG0 (VC: | fs_ctrl, PIXLODENABLE when sampling)')
w(R('HLSQ_UPDATE_CNTL'), 0x020fffff, 'HLSQ_UPDATE_CNTL')
w(R('VPC_GS_SIV_CNTL'), 0xffff, 'VPC_GS_SIV_CNTL')
w(R('SP_SP_CNTL'), 0x10, 'SP_SP_CNTL')
w(R('GRAS_CNTL'), B('GRAS_CNTL_IJ_PERSP_PIXEL') if VC else 0, 'GRAS_CNTL')
w(R('RB_RENDER_CONTROL0'), [B('RB_RENDER_CONTROL0_IJ_PERSP_PIXEL') if VC else 0, 0], 'RB_RENDER_CONTROL0/1')
w(R('SP_FS_OUTPUT_REG', 0), [E('p->fs_outreg') if VC else 0] + [NONE] * 7, 'SP_FS_OUTPUT_REG[0..7]: colour = ' + ('p->fs_outreg' if VC else 'r0'))
w(R('VPC_PACK'), F('VPC_PACK_NUMNONPOSVAR', NV) | F('VPC_PACK_PSIZELOC', 0xff), 'VPC_PACK')
w(R('VPC_VARYING_INTERP_MODE', 0), [0] * 8, 'VPC_VARYING_INTERP_MODE')
w(R('VPC_VARYING_PS_REPL_MODE', 0), [0] * 8, 'VPC_VARYING_PS_REPL_MODE')
w(R('VFD_CONTROL_1'), [F('VFD_CONTROL_1_REGID4VTX', NONE) | F('VFD_CONTROL_1_REGID4INST', NONE) | 0xfc0000, 0xfcfc, 0xfcfc, 0xfc, 0], 'VFD_CONTROL_1..5')
# --- fd5_emit_state ---
w(R('RB_RENDER_COMPONENTS'), F('RB_RENDER_COMPONENTS_RT0', 0xf), 'RB_RENDER_COMPONENTS')
w(R('RB_ALPHA_CONTROL'), 0, 'RB_ALPHA_CONTROL')
w(R('RB_STENCIL_CONTROL'), 0, 'RB_STENCIL_CONTROL')
w(R('GRAS_LRZ_CNTL'), 0, 'GRAS_LRZ_CNTL')
w(R('RB_STENCILREFMASK'), [0, 0], 'RB_STENCILREFMASK/BF')
w(R('RB_DEPTH_CNTL'), 0, 'RB_DEPTH_CNTL')
w(R('RB_DEPTH_PLANE_CNTL'), 0, 'RB_DEPTH_PLANE_CNTL')
w(R('GRAS_SU_DEPTH_PLANE_CNTL'), 0, 'GRAS_SU_DEPTH_PLANE_CNTL')
sc = F('GRAS_SC_SCREEN_SCISSOR_TL_0_X', W - 1) | F('GRAS_SC_SCREEN_SCISSOR_TL_0_Y', H_ - 1)
w(R('GRAS_SC_SCREEN_SCISSOR_TL_0'), [0, sc], 'GRAS_SC_SCREEN_SCISSOR')
YS = E('a5xx_fl(p->yup ? -(float)p->height / 2 : (float)p->height / 2)') if SYM else fl(H_ / 2)
w(R('GRAS_CL_VPORT_XOFFSET_0'), [fl(W / 2), fl(W / 2), fl(H_ / 2), YS, fl(0.0), fl(1.0)], 'GRAS_CL_VPORT_X/Y/Z OFFSET/SCALE (yup: Metal, y up)')
w(R('GRAS_SC_VIEWPORT_SCISSOR_TL_0'), [0, sc], 'GRAS_SC_VIEWPORT_SCISSOR')
w(R('GRAS_CL_VIEWPORT_ZCLAMP_NEAR_0'), [fl(0.0), fl(1.0)], 'GRAS_CL_VIEWPORT_ZCLAMP')
w(R('RB_VIEWPORT_ZCLAMP_NEAR'), [fl(0.0), fl(1.0)], 'RB_VIEWPORT_ZCLAMP')
w(R('GRAS_SU_CNTL'), F('GRAS_SU_CNTL_LINEHALFWIDTH', 2), 'GRAS_SU_CNTL: no culling')
w(R('PC_PRIMITIVE_CNTL'), F('PC_PRIMITIVE_CNTL_STRIDE_IN_VPC', 4 + NV), 'PC_PRIMITIVE_CNTL')
w(R('GRAS_CL_CNTL'), 0, 'GRAS_CL_CNTL')
w(R('GRAS_CL_GUARDBAND_CLIP_ADJ'), 0, 'GRAS_CL_GUARDBAND_CLIP_ADJ')
w(R('RB_FS_OUTPUT_CNTL'), F('RB_FS_OUTPUT_CNTL_MRT', 1), 'RB_FS_OUTPUT_CNTL')
w(R('SP_FS_OUTPUT_CNTL'), F('SP_FS_OUTPUT_CNTL_MRT', 1) | F('SP_FS_OUTPUT_CNTL_DEPTH_REGID', NONE) | F('SP_FS_OUTPUT_CNTL_SAMPLEMASK_REGID', NONE), 'SP_FS_OUTPUT_CNTL')
w(R('RB_MRT_CONTROL', 0), F('RB_MRT_CONTROL_ROP_CODE', 12) | F('RB_MRT_CONTROL_COMPONENT_ENABLE', 0xf), 'RB_MRT_CONTROL[0]: copy, RGBA')
w(R('RB_MRT_BLEND_CONTROL', 0), 0, 'RB_MRT_BLEND_CONTROL[0]')
w(R('SP_BLEND_CNTL'), 0, 'SP_BLEND_CNTL')
w(R('RB_BLEND_CNTL'), F('RB_BLEND_CNTL_SAMPLE_MASK', 0xffff), 'RB_BLEND_CNTL')
w(R('TPL1_VS_TEX_COUNT'), 0, 'TPL1_VS_TEX_COUNT')
w(R('TPL1_FS_TEX_COUNT'), 0, 'TPL1_FS_TEX_COUNT')
# vertex fetch: one RGBA32F attribute -> r0.xyzw
VFD = len(seq)
w(R('VFD_FETCH_BASE_LO', 0), [A(3, 0), A(3, 1), VBSZ, VBST], 'VFD_FETCH[0] BASE (patched), SIZE, STRIDE')
DEC = F('VFD_DECODE_INSTR_IDX', 0) | F('VFD_DECODE_INSTR_FORMAT', 130) | B('VFD_DECODE_INSTR_UNK30') | B('VFD_DECODE_INSTR_FLOAT')
DST = F('VFD_DEST_CNTL_INSTR_WRITEMASK', 0xf)
if VC:
    w(R('VFD_DECODE_INSTR', 0), [DEC, 1, DEC | (16 << 5), 1], 'VFD_DECODE[0..1] RGBA32F position, RGBA32F colour at 16')
    w(R('VFD_DEST_CNTL', 0), [DST | F('VFD_DEST_CNTL_INSTR_REGID', 0), DST | F('VFD_DEST_CNTL_INSTR_REGID', 4)], 'VFD_DEST_CNTL[0..1] -> r0, r1')
    w(R('VFD_CONTROL_0'), F('VFD_CONTROL_0_VTXCNT', 2), 'VFD_CONTROL_0')
else:
    w(R('VFD_DECODE_INSTR', 0), [DEC, 1], 'VFD_DECODE[0] RGBA32F, STEP_RATE')
    w(R('VFD_DEST_CNTL', 0), DST | F('VFD_DEST_CNTL_INSTR_REGID', 0), 'VFD_DEST_CNTL[0] -> r0')
    w(R('VFD_CONTROL_0'), F('VFD_CONTROL_0_VTXCNT', 1), 'VFD_CONTROL_0')
w(R('VFD_INDEX_OFFSET'), [0, 0], 'VFD_INDEX_OFFSET, VFD_INSTANCE_START_OFFSET')
def par(v):
    return (0x9669 >> (0xf & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^ (v >> 24) ^ (v >> 28)))) & 1
if SYM:
    print('/* generated by tools/ios/a5xx-tri-state.py %s: one draw\'s state, Mesa fd5 order (MIT) */' % sys.argv[3])
    print('#ifndef A5XX_DRAW_STRUCT')
    print('#define A5XX_DRAW_STRUCT')
    print('struct a5xx_draw {')
    print('\tuint64_t rt, vs, fs, vb;')
    print('\tuint32_t width, height, pitch, swap;         /* pitch in bytes, a multiple of 64; swap 0 RGBA, 3 BGRA (WZYX) */')
    print('\tuint32_t vs_units, fs_units, vs_regs, fs_regs, fs_constlen;')
    print('\tuint32_t vb_size, vb_stride;')
    print('\tuint32_t yup;                               /* 1: y up (Metal), viewport y scale negative */')
    print('\tuint32_t fs_outreg, fs_ctrl;                /* _vc: the FS colour register (regid), SP_FS_CTRL_REG0 bits */')
    print('};')
    print('static inline uint32_t a5xx_fl(float f) { union { float f; uint32_t u; } x = { f }; return x.u; }')
    print('#endif')
    print('static uint32_t')
    print('a5xx_draw_state%s(volatile uint32_t *o, const struct a5xx_draw *p)' % ('_vc' if VC else ''))
    print('{')
    print('\tuint32_t n = 0;')
    for reg, vals, c in seq:
        cnt = len(vals)
        hdr = 0x40000000 | cnt | (par(cnt) << 7) | ((reg & 0x3ffff) << 8) | (par(reg) << 27)
        print('\to[n++] = 0x%08xu;     /* %s */' % (hdr, c))
        for v in vals:
            print('\to[n++] = %s;' % (v if isinstance(v, E) else '%#xu' % v))
    print('\treturn n;')
    print('}')
    sys.exit(0)
ndw = 0
print('static const uint32_t tri_state[] = {')
patch = {}
for k, (reg, vals, c) in enumerate(seq):
    hdr_at = ndw
    print('\t0x%05x, %d, %s, /* %s */' % (reg, len(vals), ', '.join('0x%x' % v if not (v >> 16) in (0xAAAA, 0xBBBB) else '0' for v in vals), c))
    for j, v in enumerate(vals):
        if (v >> 16) in (0xAAAA, 0xBBBB):
            patch.setdefault(v & 0xffff, [None, None])[0 if (v >> 16) == 0xAAAA else 1] = ndw + 2 + j
    ndw += 2 + len(vals)
print('};')
names = ['TRI_RT', 'TRI_VS', 'TRI_FS', 'TRI_VB']
for i, n in enumerate(names):
    print('#define %s_AT %d     /* index of the address low word in tri_state */' % (n, patch[i][0]))
    assert patch[i][1] == patch[i][0] + 1
print('/* %d entries, %d dwords */' % (len(seq), ndw))
