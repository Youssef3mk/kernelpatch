/*
 * Copyright 2013 Red Hat Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 *
 * Authors: Ben Skeggs
 */
#define gf100_ram(p) container_of((p), struct gf100_ram, base)
#include "ram.h"
#include "ramfuc.h"

#include <core/option.h>
#include <subdev/bios.h>
#include <subdev/bios/perf.h>
#include <subdev/bios/pll.h>
#include <subdev/bios/rammap.h>
#include <subdev/bios/timing.h>
#include <subdev/clk.h>
#include <subdev/clk/pll.h>

struct gf100_ramfuc {
	struct ramfuc base;

	struct ramfuc_reg r_0x10fe20;
	struct ramfuc_reg r_0x10fe24;
	struct ramfuc_reg r_0x137320;
	struct ramfuc_reg r_0x137330;

	struct ramfuc_reg r_0x132000;
	struct ramfuc_reg r_0x132004;
	struct ramfuc_reg r_0x132100;

	struct ramfuc_reg r_0x137390;

	struct ramfuc_reg r_0x10f290;
	struct ramfuc_reg r_0x10f294;
	struct ramfuc_reg r_0x10f298;
	struct ramfuc_reg r_0x10f29c;
	struct ramfuc_reg r_0x10f2a0;

	struct ramfuc_reg r_0x10f300;
	struct ramfuc_reg r_0x10f338;
	struct ramfuc_reg r_0x10f340;
	struct ramfuc_reg r_0x10f344;
	struct ramfuc_reg r_0x10f348;

	struct ramfuc_reg r_0x10f910;
	struct ramfuc_reg r_0x10f914;

	struct ramfuc_reg r_0x100b0c;
	struct ramfuc_reg r_0x10f050;
	struct ramfuc_reg r_0x10f090;
	struct ramfuc_reg r_0x10f200;
	struct ramfuc_reg r_0x10f210;
	struct ramfuc_reg r_0x10f310;
	struct ramfuc_reg r_0x10f314;
	struct ramfuc_reg r_0x10f610;
	struct ramfuc_reg r_0x10f614;
	struct ramfuc_reg r_0x10f800;
	struct ramfuc_reg r_0x10f808;
	struct ramfuc_reg r_0x10f824;
	struct ramfuc_reg r_0x10f830;
	struct ramfuc_reg r_0x10f988;
	struct ramfuc_reg r_0x10f98c;
	struct ramfuc_reg r_0x10f990;
	struct ramfuc_reg r_0x10f998;
	struct ramfuc_reg r_0x10f9b0;
	struct ramfuc_reg r_0x10f9b4;
	struct ramfuc_reg r_0x10fb04;
	struct ramfuc_reg r_0x10fb08;
	struct ramfuc_reg r_0x137300;
	struct ramfuc_reg r_0x137310;
	struct ramfuc_reg r_0x137360;
	struct ramfuc_reg r_0x1373ec;
	struct ramfuc_reg r_0x1373f0;
	struct ramfuc_reg r_0x1373f8;

	struct ramfuc_reg r_0x61c140;
	struct ramfuc_reg r_0x611200;

	struct ramfuc_reg r_0x13d8f4;
};

struct gf100_ram {
	struct nvkm_ram base;
	struct gf100_ramfuc fuc;
	struct nvbios_pll refpll;
	struct nvbios_pll mempll;
	/* Board's own DDR3 pair discovered from VBIOS pstates.
	 * Zero = undiscovered, callers fall back to 324/900 MHz. */
	u32 ddr3_lo;
	u32 ddr3_hi;
	bool ddr3_skip_logged;
};

static void
gf100_ram_train(struct gf100_ramfuc *fuc, u32 magic)
{
	struct gf100_ram *ram = container_of(fuc, typeof(*ram), fuc);
	struct nvkm_fb *fb = ram->base.fb;
	struct nvkm_device *device = fb->subdev.device;
	u32 part = nvkm_rd32(device, 0x022438), i;
	u32 mask = nvkm_rd32(device, 0x022554);
	u32 addr = 0x110974;

	ram_wr32(fuc, 0x10f910, magic);
	ram_wr32(fuc, 0x10f914, magic);

	for (i = 0; (magic & 0x80000000) && i < part; addr += 0x1000, i++) {
		if (mask & (1 << i))
			continue;
		ram_wait(fuc, addr, 0x0000000f, 0x00000000, 500000);
	}
}


/******************************************************************************
 * Fermi DDR3 (GF100..GF116 + GF108) generic VBIOS-driven memory reclocking
 *
 * gf100_ram_calc() below is Ben Skeggs' GDDR5 sequence for the GF100
 * reference board.  Its mode-register encodings (0x10f300 = 0x11d/0x84d)
 * are GDDR5-only and corrupt DDR3 VRAM instantly.
 *
 * For DDR3 boards (chipset < 0xd0), gf100_ram_calc_ddr3() dynamically builds
 * a DMEM bytecode script from the board's own VBIOS rammap/ramcfg/timing
 * tables, nvkm_sddr3_calc() MRS values, and gt215_pll_calc() MPLL dividers,
 * then executes it on the resident Falcon v3 (fuc3) interpreter running on
 * PDAEMON (0x10a000) synchronized to VBlank onset.
 *****************************************************************************/

/* Universal resident Falcon v3 (fuc3) DMEM bytecode interpreter
 * (tools/build-fexec-interp.py).  Signals completion via SCRATCH0 (0x10a080). */
#include "fexec_interp.inc"

/* FEXEC_CORE_BEGIN */
enum {
	FEXEC_OP_END = 0,
	FEXEC_OP_WR32 = 1,
	FEXEC_OP_MASK = 2,
	FEXEC_OP_WAIT = 3,
	FEXEC_OP_NSEC = 4,
	FEXEC_OP_BLOCK = 5,
	FEXEC_OP_UNBLOCK = 6,
	FEXEC_OP_WAIT_VBLANK = 7,
};

struct fexec_script {
	u32 buf[512];
	int nwords;
};

struct gf100_ddr3_phy {
	u32 r468;
	u32 r420;
	u32 r430;
	u32 r400;
	u32 r410;
	u32 r440;
	u32 r444;
};

struct fexec_ddr3_input {
	u8 chipset;
	u32 freq;
	u32 cur;
	bool from_cold_bypass;
	bool has_disp;
	bool is_muxless;
	bool has_refpll;
	u32 fbpa_mask;
	u32 f3f8_bits;
	struct gf100_ddr3_phy phy_lo;
	struct gf100_ddr3_phy phy_tgt;
	bool emit_f440;
	bool en_668;
	u32 boot_f658;
	u8 ramcfg_timing;
	u8 ramcfg_DLLoff;
	u8 ramcfg_10_02_01;
	u8 ramcfg_10_02_02;
	u8 ramcfg_10_02_04;
	u8 ramcfg_10_02_08;
	u8 ramcfg_10_02_10;
	u8 ramcfg_10_02_20;
	u8 ramcfg_10_03_0f;
	u8 ramcfg_10_05;
	u8 ramcfg_10_06;
	u8 ramcfg_10_07;
	u8 ramcfg_10_08;
	u8 ramcfg_10_09_0f;
	u8 ramcfg_10_09_f0;
	u8 lo_b3;
	u8 hi_b3;
	u8 lo_r0d;
	u8 hi_r0d;
	u8 tgt_r0d;
	u8 timing_10_CL;
	u8 timing_10_18;
	u8 timing_10_RP;
	u8 timing_10_RAS;
	u8 timing_10_RFC;
	u8 timing_10_RC;
	u8 timing_10_RCDWR;
	u8 timing_10_RCDRD;
	u8 timing_10_CWL;
	u8 timing_10_WR;
	u8 timing_10_WTR;
	u8 timing_10_20;
	u8 timing_10_21;
	u8 timing_10_13;
	u8 timing_10_RRD;
	u8 timing_10_24;
	int N1;
	int M1;
	int P;
	int rN;
	int rM;
	int rP;
	u32 mr[3];
	u32 cur_mr0;
	u32 cur_mr1;
	u32 cur_200;
	u32 cur_224;
	u32 cur_290;
	u32 cur_294;
	u32 cur_298;
	u32 cur_29c;
	u32 cur_2a0;
	u32 cur_604;
	u32 cur_60c;
	u32 cur_610;
	u32 cur_614;
	u32 cur_668;
	u32 cur_808;
	u32 cur_824;
	u32 cur_3ec;
	u32 cur_3f8;
	u32 cur_c00;
	u32 cur_2000;
	u32 cur_310;
	u32 cur_fe20;
	u32 cur_2020;
	u32 cur_750;
	u32 cur_62c000;
	u32 cur_61c140;
	u32 p620[16];
	u32 p628[16];
	u32 p630[16];
};

static inline void fexec_emit(struct fexec_script *s, u32 w)
{
	if (s->nwords < (int)(sizeof(s->buf) / sizeof(s->buf[0])))
		s->buf[s->nwords++] = w;
}

static inline void fexec_wr32(struct fexec_script *s, u32 addr, u32 val)
{
	fexec_emit(s, FEXEC_OP_WR32);
	fexec_emit(s, addr);
	fexec_emit(s, val);
}

static inline void fexec_wait(struct fexec_script *s, u32 addr, u32 mask, u32 val)
{
	fexec_emit(s, FEXEC_OP_WAIT);
	fexec_emit(s, addr);
	fexec_emit(s, mask);
	fexec_emit(s, val);
}

static inline void fexec_nsec(struct fexec_script *s, u32 ns)
{
	u32 ticks = (ns + 9U) / 10U;

	fexec_emit(s, FEXEC_OP_NSEC);
	fexec_emit(s, ticks ? ticks : 1U);
}

static inline void fexec_block(struct fexec_script *s)
{
	fexec_emit(s, FEXEC_OP_BLOCK);
}

static inline void fexec_unblock(struct fexec_script *s)
{
	fexec_emit(s, FEXEC_OP_UNBLOCK);
}

static inline void fexec_wait_vblank(struct fexec_script *s, u32 reg, u32 lo, u32 hi)
{
	fexec_emit(s, FEXEC_OP_WAIT_VBLANK);
	fexec_emit(s, reg);
	fexec_emit(s, lo);
	fexec_emit(s, hi);
}

static inline void fexec_end(struct fexec_script *s)
{
	fexec_emit(s, FEXEC_OP_END);
}

static void
gf100_ddr3_phy_unpack_raw(u32 rm_05, u8 rm_09, u8 rm_0a, u8 rm_0b,
			  const struct gf100_ddr3_phy *boot,
			  struct gf100_ddr3_phy *phy)
{
	/* Exact NVIDIA 390.157 _nv015894rm / _nv015895rm rammap v0x10 bitfields,
	 * preserving all board/devinit bits outside the VBIOS masks. */
	phy->r468 = (boot->r468 & ~0x001ff1ffU) |
		    (rm_05 & 0x000001ffU) |
		    (((rm_05 & 0x0003fe00U) >> 9) << 12);
	phy->r420 = (boot->r420 & ~0x00000001U) |
		    ((rm_05 & 0x00040000U) >> 18);
	phy->r430 = (boot->r430 & ~0x00000001U) |
		    ((rm_05 & 0x00080000U) >> 19);
	phy->r400 = (boot->r400 & ~0x0000001fU) |
		    ((rm_05 & 0x01f00000U) >> 20);
	phy->r410 = (boot->r410 & ~0x00000200U) |
		    (((rm_05 & 0x02000000U) >> 25) << 9);
	phy->r440 = (boot->r440 & ~0x00ffff00U) |
		    ((u32)rm_09 << 16) | ((u32)rm_0b << 8);
	phy->r444 = (boot->r444 & ~0x0000ffa0U) |
		    ((u32)rm_0a << 8) |
		    (((rm_05 & 0x08000000U) >> 27) << 7) |
		    (((rm_05 & 0x04000000U) >> 26) << 5);
}

static void
fexec_emit_phy(struct fexec_script *s, const struct gf100_ddr3_phy *phy,
	       bool emit_f440, bool pre)
{
	if (!pre)
		fexec_wr32(s, 0x001548, 0x00000102);
	fexec_wr32(s, 0x10f468, phy->r468);
	fexec_wr32(s, 0x10f420, phy->r420);
	fexec_wr32(s, 0x10f430, phy->r430);
	fexec_wr32(s, 0x10f400, phy->r400);
	fexec_wr32(s, 0x10f410, phy->r410);
	if (emit_f440)
		fexec_wr32(s, 0x10f440, phy->r440);
	fexec_wr32(s, 0x10f444, phy->r444);
	if (pre) {
		fexec_wr32(s, 0x001548, 0x80000102);
	} else {
		fexec_wr32(s, 0x001548, 0x00000101);
		fexec_wr32(s, 0x001548, 0x80000101);
	}
}

static void
fexec_emit_refpll_core(const struct fexec_ddr3_input *in, struct fexec_script *s)
{
	if (in->has_refpll) {
		u32 cur_fe20 = in->cur_fe20;

		if (cur_fe20 & 0x00000002U) {
			fexec_wr32(s, 0x10fe20, cur_fe20);
			fexec_wr32(s, 0x10fe20, cur_fe20 & ~0x00000003U);
		}
		fexec_wr32(s, 0x10fe20, 0x20030000);
		fexec_wr32(s, 0x137320, 0x00000103);
		fexec_wr32(s, 0x137330, 0x81200600);
		fexec_wr32(s, 0x10fe20, 0x20030001);
		fexec_wait(s, 0x137390, 0x00020000, 0x00020000);
		fexec_wr32(s, 0x10fe20, 0x20030005);
	} else if (in->chipset >= 0xd0) {
		u32 cur_2020 = in->cur_2020;
		u32 r2020_base = (cur_2020 & ~0x00000007U) | 0x20010000U;

		fexec_wr32(s, 0x137320, 0x00000103);
		fexec_wr32(s, 0x137330, 0x81200606);
		if (cur_2020 & 0x00000002U) {
			fexec_wr32(s, 0x132020, cur_2020);
			fexec_wr32(s, 0x132020, cur_2020 & ~0x00000003U);
		}
		fexec_wr32(s, 0x132020, r2020_base);
		fexec_wr32(s, 0x132024, ((u32)in->rP << 16) | ((u32)in->rN << 8) | (u32)in->rM);
		fexec_wr32(s, 0x132020, r2020_base | 0x00000001U);
		fexec_wait(s, 0x137390, 0x00020000, 0x00020000);
		fexec_wr32(s, 0x132020, r2020_base | 0x00000005U);
	} else {
		fexec_wr32(s, 0x137320, 0x00000103);
		fexec_wr32(s, 0x137330, 0x81200606);
	}
}

static void
gf100_ddr3_build_script(const struct fexec_ddr3_input *in,
			struct fexec_script *s, u32 *out_200, u32 *out_808)
{
	bool is_high = !in->ramcfg_10_02_01 && !(in->ramcfg_10_05 || in->ramcfg_10_06);
	bool from_high = (in->cur > 450000);
	bool f60c_28 = (in->chipset >= 0xd0) ? is_high : ((in->cur_60c & 0x10000000U) != 0);
	bool en_r9 = !in->ramcfg_10_02_04;
	bool en_cl = !in->ramcfg_10_02_08;
	bool en_c4 = !in->ramcfg_10_02_10;
	bool uses_refpll = (in->chipset != 0xc1);
	u32 r360_hi = uses_refpll ? 0x00000001U : 0x00000003U;
	u32 r360_lo = uses_refpll ? 0x00000000U : 0x00000002U;
	u32 r660 = (in->ramcfg_10_07 || in->ramcfg_10_08) ?
		   (((u32)in->ramcfg_10_08 << 8) | in->ramcfg_10_07) : 0x00001010U;
	bool gf119_disp = (in->chipset >= 0xd0 && in->has_disp && !in->is_muxless);
	u32 disp_reg = (in->chipset >= 0xd0) ? 0x0062c000U : 0x00611200U;
	u32 disp_pause = (in->chipset >= 0xd0) ?
			 ((in->cur_62c000 & ~0x0000ff00U) | 0x0f0f0000U) :
			 0x00003300U;
	u32 disp_unpause = (in->chipset >= 0xd0) ?
			   (in->cur_62c000 | 0x0f0f0f00U) :
			   0x00003330U;
	u32 r830_tgt = (in->chipset >= 0xd0 || in->freq > 500000) ?
		       0x00000011U : 0x00000017U;
	u32 new_200, new_604, new_60c, new_610, new_614, new_808, old_c00, new_c00, new_3f8;
	int i;

	/* Exact NVIDIA 390.157 _nv015935rm / _nv015937rm / _nv015896rm register
	 * formulas driven by VBIOS ramcfg[+0x02] and timing[+0x18]. */
	new_200 = (in->cur_200 & ~0x00001800U) | (en_cl ? 0x00001000U : 0x00000000U);
	new_604 = (in->cur_604 & ~0xf1000000U) |
		  (in->ramcfg_10_02_20 ? 0xf0000000U : 0x00000000U) |
		  (en_r9 ? 0x01000000U : 0x00000000U);
	new_60c = (in->cur_60c & ~0x10000000U) | (f60c_28 ? 0x10000000U : 0x00000000U);
	new_614 = in->ramcfg_10_02_01 ? (in->cur_614 | 0x00000100U) : (in->cur_614 & ~0x00000100U);
	new_610 = in->ramcfg_10_02_02 ? (in->cur_610 | 0x00000100U) : (in->cur_610 & ~0x00000100U);
	old_c00 = gf119_disp ? in->cur_61c140 : in->cur_c00;
	/* RMW only: NVIDIA 390.157 on GF106M writes 0x100c00 = 0x04000124 on
	 * 324 -> 900 (0x90000 is NOT forced; GF108 boards already carry it). */
	new_c00 = (old_c00 & ~0x08000000U) |
		  (in->ramcfg_10_02_01 ? 0x08000000U : 0x00000000U);
	if (in->ramcfg_timing != 0xff && in->timing_10_24 != 0xff) {
		u32 t24 = in->timing_10_24 & 0x07U;

		new_614 = (new_614 & ~0x70000000U) | (t24 << 28);
		new_610 = (new_610 & ~0x70000000U) | (t24 << 28);
		if (gf119_disp)
			new_c00 = (new_c00 & ~0x01c00000U) | (t24 << 22);
		else
			new_c00 = (new_c00 & ~0x000001c0U) | (t24 << 6);
	}

	if (in->chipset >= 0xd0) {
		/* GF119 (NVD9) NVIDIA 390.157: follow the 45/45 VBIOS ramcfg[+0x02]
		 * bitfield mapping unconditionally (independent of cur_60c[28]),
		 * and set bit 5 only on low ranges (!is_high). */
		new_808 = (in->cur_808 & ~0x5ef20024U) | 0x00020000U |
			  ((is_high && !from_high) ? 0x40000000U : (in->cur_808 & 0x40000000U)) |
			  (en_r9 ? 0x12800000U : 0x00000004U) |
			  (en_c4 ? 0x04000000U : 0x08000000U) |
			  (en_cl ? 0x00100000U : 0x00000000U) |
			  (!is_high ? 0x00000020U : 0x00000000U);
	} else {
		new_808 = (is_high && !from_high) ? (in->cur_808 | 0x44000000U) : in->cur_808;
		if (f60c_28) {
			if (en_r9)
				new_808 |= 0x10000000U;
			else
				new_808 &= ~0x10000000U;
		}
		if (en_r9) {
			new_808 = (new_808 & ~0x00300000U) | (en_cl ? 0x00100000U : 0x00000000U);
			new_808 = (new_808 & ~0x03c00000U) | (f60c_28 ? 0x02800000U : 0x01400000U);
		} else {
			new_808 &= ~0x03f00000U;
		}
		if (en_c4) {
			new_808 |= 0x04000000U;
			if (f60c_28) {
				if (en_r9)
					new_808 &= ~0x08000024U;
				else
					new_808 = (new_808 & ~0x08000004U) | 0x00000020U;
			}
		} else {
			new_808 &= ~0x04000000U;
			if (f60c_28)
				new_808 = (new_808 & ~0x00000020U) | 0x08000004U;
		}
	}

	if (out_200)
		*out_200 = new_200;
	if (out_808)
		*out_808 = new_808;

	/* Safe low-frequency PHY settings before every reclock (NVIDIA PRE_PHY
	 * / _nv015895rm low-range rammap v0x10). */
	fexec_emit_phy(s, &in->phy_lo, in->emit_f440, true);

	/* Cold-boot bypass -> low MPLL warm-up (NVIDIA 390.157 block 20):
	 * lock REFPLL & MPLL while DRAM stays live on mdiv bypass, then
	 * pause FB, switch mux onto MPLL, pulse MR0 DLL, and unblock. */
	if (in->from_cold_bypass && !is_high) {
		u32 r2000_base = (in->cur_2000 & ~0x00000007U) | 0x18010000U;
		u32 r808_lo = in->cur_808 & ~0x40000000U;
		u32 r830_lo = (in->chipset >= 0xd0) ? 0x00000011U : 0x00000017U;

		if (in->cur_2000 & 0x00000002U) {
			fexec_wr32(s, 0x132000, in->cur_2000);
			fexec_wr32(s, 0x132000, in->cur_2000 & ~0x00000003U);
		}
		fexec_emit_refpll_core(in, s);
		fexec_wr32(s, 0x132004, ((u32)in->P << 16) | ((u32)in->N1 << 8) | (u32)in->M1);
		fexec_wr32(s, 0x132000, r2000_base | 0x00000001U);
		fexec_wait(s, 0x137390, 0x00000002, 0x00000002);
		fexec_wr32(s, 0x132018, 0x10001000);
		fexec_wr32(s, 0x137370, in->fbpa_mask);
		fexec_wr32(s, 0x137380, 0x00000001);
		if (in->chipset < 0xd0)
			fexec_wr32(s, 0x100b0c, 0x00080012);
		if (in->has_disp && !in->is_muxless)
			fexec_wr32(s, disp_reg, disp_pause);

		fexec_block(s);
		fexec_wr32(s, 0x10f200, in->cur_200 & ~0x00000800U);
		fexec_wr32(s, 0x10f314, 0x00000001);
		fexec_wr32(s, 0x10f210, 0x00000000);
		fexec_wr32(s, 0x10f310, 0x00000001);
		fexec_wr32(s, 0x10f310, 0x00000001);
		fexec_nsec(s, 1000);
		fexec_wr32(s, 0x10f090, 0x00000060);
		fexec_wr32(s, 0x10f090, 0xc000007e);
		fexec_wr32(s, 0x10f660, r660);
		if (in->ramcfg_10_05 || in->ramcfg_10_06) {
			u32 r658 = ((u32)in->ramcfg_10_06 << 16) |
				   ((u32)in->ramcfg_10_05 << 8) |
				   in->ramcfg_10_05;
			if (r658 != in->boot_f658)
				fexec_wr32(s, 0x10f658, r658);
		}
		if (in->en_668) {
			u32 r668 = 0x80000000U |
				   ((u32)in->ramcfg_10_09_f0 << 20) |
				   ((u32)in->ramcfg_10_03_0f << 16) |
				   (u32)in->ramcfg_10_09_0f;
			if (r668 != in->cur_668)
				fexec_wr32(s, 0x10f668, r668);
		}
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x79e7U);
		fexec_nsec(s, 13520);

		fexec_wr32(s, 0x137370, in->fbpa_mask);
		fexec_wr32(s, 0x137380, 0x00000001);
		fexec_wr32(s, 0x137360, r360_lo);
		fexec_wr32(s, 0x10f090, 0x4000007f);
		fexec_wr32(s, 0x10f210, 0x80000000);
		fexec_nsec(s, 2000);

		fexec_wr32(s, 0x10f300, in->cur_mr0 | 0x00000100U);
		fexec_nsec(s, 1000);
		fexec_wr32(s, 0x10f300, in->cur_mr0 & ~0x00000100U);
		fexec_nsec(s, 1000);
		fexec_wr32(s, 0x10f300, in->cur_mr0 | 0x00000100U);
		fexec_nsec(s, 1000);
		fexec_wr32(s, 0x10f808, r808_lo);
		fexec_wr32(s, 0x10f300, in->cur_mr0 | 0x00000100U);
		fexec_nsec(s, 1000);
		fexec_wr32(s, 0x10f300, in->cur_mr0 & ~0x00000100U);
		fexec_nsec(s, 1000);
		fexec_nsec(s, 2000);
		fexec_wr32(s, 0x10f830, r830_lo | 0x01000000U);
		fexec_wr32(s, 0x10f830, r830_lo);

		fexec_unblock(s);
		fexec_nsec(s, 13520);

		if (in->chipset < 0xd0)
			fexec_wr32(s, 0x100b0c, 0x00080028);
		if (in->has_disp && !in->is_muxless)
			fexec_wr32(s, disp_reg, disp_unpause);
		fexec_wr32(s, 0x10f200, in->cur_200 | 0x00000800U);
		fexec_wr32(s, 0x132018, 0x10001000);
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x79e7U);
		fexec_wr32(s, 0x10f808, r808_lo);
		fexec_emit_phy(s, &in->phy_lo, in->emit_f440, false);
		fexec_wr32(s, 0x10f050, 0xff000450);
		fexec_end(s);
		return;
	}

	/* Pre-block PHY bias, bypass divider (GF108), & display/host prep */
	if (in->chipset == 0xc1 && is_high && !from_high)
		fexec_wr32(s, 0x137310, (in->cur_310 & 0xffff0000U) | 0x0608U);
	fexec_wr32(s, 0x137300, 0x00000103);
	fexec_wr32(s, 0x137370, in->fbpa_mask);
	fexec_wr32(s, 0x137380, 0x00000001);
	if (is_high && !from_high)
		fexec_wr32(s, 0x10f808, in->cur_808 | 0x40000000U);
	fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | (from_high ? 0x1867U : 0x7867U));
	fexec_nsec(s, from_high ? 6760 : 13520);
	if (in->chipset < 0xd0)
		fexec_wr32(s, 0x100b0c, 0x00080012);
	if (in->has_disp && !in->is_muxless)
		fexec_wr32(s, disp_reg, disp_pause);

	/* Pause FB & enter DRAM Self-Refresh (host already synced to VBlank) */
	fexec_block(s);
	fexec_wr32(s, 0x10f200, in->cur_200 & ~0x00000800U);
	if (is_high && !from_high) {
		fexec_wr32(s, 0x10f808, in->cur_808 | 0x44000000U);
		fexec_nsec(s, 6760);
		if (en_c4)
			fexec_wr32(s, 0x1373ec, (in->cur_3ec & ~0x00030000U) | 0x00020000U);
	}
	if (in->ramcfg_timing != 0xff &&
	    in->timing_10_RFC > ((in->cur_290 >> 8) & 0x1ffU))
		fexec_wr32(s, 0x10f290, (in->cur_290 & 0xfffe00ffU) |
					((u32)in->timing_10_RFC << 8));

	fexec_wr32(s, 0x10f314, 0x00000001);
	if (in->ramcfg_DLLoff && !(in->cur_mr1 & 0x00000001U)) {
		fexec_wr32(s, 0x10f304, in->cur_mr1 | 0x00000001U);
		fexec_nsec(s, 1000);
	}
	fexec_wr32(s, 0x10f210, 0x00000000);
	fexec_wr32(s, 0x10f310, 0x00000001);
	fexec_wr32(s, 0x10f310, 0x00000001);
	fexec_nsec(s, 1000);
	fexec_wr32(s, 0x10f090, 0x00000060);
	fexec_wr32(s, 0x10f090, 0xc000007e);

	/* Switch to bypass while programming MPLL */
	fexec_wr32(s, 0x137360, r360_hi);
	if (in->chipset < 0xd0 && (!is_high || in->cur > 500000)) {
		fexec_wr32(s, 0x10f830, 0x00000017);
		fexec_nsec(s, 6760);
	}
	fexec_wr32(s, 0x137370, 0x00000000);
	fexec_wr32(s, 0x137380, 0x00000000);
	if (!is_high || from_high)
		fexec_wr32(s, 0x132018, 0x00001000);
	if (in->cur_2000 & 0x00000002U) {
		fexec_wr32(s, 0x132000, in->cur_2000);
		fexec_wr32(s, 0x132000, in->cur_2000 & ~0x00000003U);
	}
	fexec_wr32(s, 0x132000, 0x18030000);

	fexec_emit_refpll_core(in, s);

	fexec_wr32(s, 0x132004, ((u32)in->P << 16) | ((u32)in->N1 << 8) | (u32)in->M1);
	fexec_wr32(s, 0x132000, 0x18030001);
	fexec_wait(s, 0x137390, 0x00000002, 0x00000002);

	/* Switch FBIO PHY between DLL-OFF (<=450 MHz) and DLL-ON (>450 MHz) */
	if (is_high) {
		fexec_wr32(s, 0x10f874, (in->freq <= 750000) ? 0x04000000U : 0x00000000U);
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x1867U);
		fexec_nsec(s, 13520);
		fexec_wr32(s, 0x132018, (in->freq <= 750000) ? 0x10005000U : 0x00005000U);
		fexec_nsec(s, 20000);
		fexec_wr32(s, 0x10f910, 0x00002000);
		fexec_wr32(s, 0x10f914, 0x00002000);
		fexec_wr32(s, 0x10f658, 0x00000000);
		/* NVIDIA 390.157 never clears 0x10f668[31] on GF106 (L702X trace);
		 * keep the GF119 mid-band behaviour only. */
		if (in->en_668 && in->chipset >= 0xd0)
			fexec_wr32(s, 0x10f668, in->cur_668 & ~0x80000000U);
		/* Clear bit 1 of every nibble (0x22222222) in per-partition FBPA
		 * line registers 0x11x620/628/630 above 750 MHz, and set it for
		 * mid-band DLL-ON (451..750 MHz), matching GT21x/NVIDIA rules. */
		for (i = 0; i < 16; i++) {
			u32 pbase;

			if (!(in->fbpa_mask & (1U << i)))
				continue;
			pbase = 0x110000U + ((u32)i * 0x1000U);
			if (in->freq > 750000) {
				if (in->p620[i] & 0x22222222U)
					fexec_wr32(s, pbase + 0x620, in->p620[i] & ~0x22222222U);
				if (in->p628[i] & 0x22222222U)
					fexec_wr32(s, pbase + 0x628, in->p628[i] & ~0x22222222U);
				if (in->p630[i] & 0x22222222U)
					fexec_wr32(s, pbase + 0x630, in->p630[i] & ~0x22222222U);
			} else {
				if ((in->p620[i] & 0x22222222U) != 0x22222222U)
					fexec_wr32(s, pbase + 0x620, in->p620[i] | 0x22222222U);
				if ((in->p628[i] & 0x22222222U) != 0x22222222U)
					fexec_wr32(s, pbase + 0x628, in->p628[i] | 0x22222222U);
				if ((in->p630[i] & 0x22222222U) != 0x22222222U)
					fexec_wr32(s, pbase + 0x630, in->p630[i] | 0x22222222U);
			}
		}
		fexec_wr32(s, 0x10f830, r830_tgt);
		fexec_nsec(s, 13520);
	} else {
		u32 r658 = (in->ramcfg_10_05 || in->ramcfg_10_06) ?
			   (((u32)in->ramcfg_10_06 << 16) |
			    ((u32)in->ramcfg_10_05 << 8) |
			    in->ramcfg_10_05) : in->boot_f658;

		fexec_wr32(s, 0x10f874, 0x04000000);
		fexec_wr32(s, 0x10f658, r658);
		fexec_nsec(s, 13520);
		fexec_wr32(s, 0x132018, 0x10001000);
		fexec_wr32(s, 0x10f660, r660);
		if (in->en_668) {
			u32 r668 = 0x80000000U |
				   ((u32)in->ramcfg_10_09_f0 << 20) |
				   ((u32)in->ramcfg_10_03_0f << 16) |
				   (u32)in->ramcfg_10_09_0f;
			if (r668 != in->cur_668)
				fexec_wr32(s, 0x10f668, r668);
		}
		fexec_wr32(s, 0x10f910, 0x00000000);
		fexec_wr32(s, 0x10f914, 0x00000000);
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x7867U);
		fexec_nsec(s, 13520);
	}

	/* Switch back to MPLL and release Self-Refresh */
	fexec_wr32(s, 0x137370, in->fbpa_mask);
	fexec_wr32(s, 0x137380, 0x00000001);
	fexec_wr32(s, 0x137360, r360_lo);
	fexec_wr32(s, 0x10f090, 0x4000007f);
	fexec_wr32(s, 0x10f210, 0x80000000);
	fexec_nsec(s, is_high ? 1000 : 2000);

	/* Pre-timing MRS transition: re-enable DRAM DLL in MR1 if needed,
	 * pulse old MR0 DLL, write new MR2, MR1 (ODT/DLL), & MR0. */
	if (!in->ramcfg_DLLoff && (in->cur_mr1 & 0x00000001U)) {
		fexec_wr32(s, 0x10f304, in->cur_mr1 & ~0x00000001U);
		fexec_nsec(s, 1000);
	}
	fexec_wr32(s, 0x10f300, in->cur_mr0 | 0x00000100U);
	fexec_nsec(s, 1000);
	fexec_wr32(s, 0x10f300, in->cur_mr0 & ~0x00000100U);
	fexec_nsec(s, 1000);
	fexec_wr32(s, 0x10f320, (in->mr[2] & 0x38U) | 0x00200080U);
	fexec_nsec(s, 1000);
	if (in->mr[1] != in->cur_mr1) {
		fexec_wr32(s, 0x10f304, in->mr[1]);
		fexec_nsec(s, 1000);
	}
	fexec_wr32(s, 0x10f300, in->mr[0] & ~0x00000100U);
	fexec_nsec(s, 1000);

	/* Program VBIOS timing registers (exact _nv005840rm + _nv014883rm bitfields) */
	if (in->ramcfg_timing != 0xff) {
		u32 cl = in->ramcfg_DLLoff ? (in->timing_10_CL - 1U) : in->timing_10_CL;
		u32 r224 = (in->cur_224 & 0xffe0ffffU) |
			   (((u32)in->timing_10_18 & 0x1fU) << 16);
		u32 r290 = (in->cur_290 & 0x80000000U) |
			   (((u32)in->timing_10_RP & 0x7fU) << 24) |
			   (((u32)in->timing_10_RAS & 0x7fU) << 17) |
			   (((u32)in->timing_10_RFC & 0xffU) << 8) |
			   ((u32)in->timing_10_RC & 0xffU);
		u32 r294 = (in->cur_294 & 0xfc000000U) |
			   (((u32)in->timing_10_RCDWR & 0x3fU) << 20) |
			   (((u32)in->timing_10_RCDRD & 0x3fU) << 14) |
			   (((u32)in->timing_10_CWL & 0x7fU) << 7) |
			   (cl & 0x7fU);
		u32 r298 = (in->cur_298 & 0xff808011U) | 0x00000011U |
			   (((u32)in->timing_10_WR & 0x7fU) << 16) |
			   (((u32)in->timing_10_WTR & 0x7fU) << 8);
		u32 r29c = (in->cur_29c & 0xfffe0000U) |
			   (((u32)in->timing_10_20 & 0xffU) << 9) |
			   (((u32)in->timing_10_21 & 0x0fU) << 5) |
			   ((u32)in->timing_10_13 & 0x1fU);
		u32 r2a0 = (in->cur_2a0 & 0xffe07fffU) |
			   (((u32)in->timing_10_RRD & 0x3fU) << 15);

		fexec_wr32(s, 0x10f224, r224);
		fexec_wr32(s, 0x10f290, r290);
		fexec_wr32(s, 0x10f294, r294);
		fexec_wr32(s, 0x10f298, r298);
		fexec_wr32(s, 0x10f29c, r29c);
		fexec_wr32(s, 0x10f2a0, r2a0);
	}

	/* Update FBPA config/PHY drive & per-FBPA clock divider bits */
	fexec_wr32(s, 0x10f200, new_200);
	if (in->chipset < 0xd0)
		fexec_wr32(s, 0x10f604, new_604);
	else if (new_60c != in->cur_60c)
		fexec_wr32(s, 0x10f60c, new_60c);
	fexec_wr32(s, 0x10f614, new_614);
	fexec_wr32(s, 0x10f610, new_610);
	fexec_wr32(s, 0x10f808, new_808);
	fexec_nsec(s, 27040);
	if (!en_c4)
		fexec_wr32(s, 0x1373ec, in->cur_3ec & ~0x00030000U);
	new_3f8 = in->ramcfg_10_02_01 ? (in->cur_3f8 | in->f3f8_bits) :
					(in->cur_3f8 & ~in->f3f8_bits);
	if (in->chipset >= 0xd0)
		new_3f8 |= 0x00000004U;
	fexec_wr32(s, 0x1373f8, new_3f8);
	if (in->lo_r0d != in->hi_r0d || in->tgt_r0d != 0) {
		fexec_wr32(s, 0x10f870, 0x11111111U * in->tgt_r0d);
		fexec_nsec(s, 6760);
	}
	if (in->lo_b3 != in->hi_b3)
		fexec_wr32(s, 0x10f618, 0x11111111U * in->ramcfg_10_03_0f);
	if (!gf119_disp)
		fexec_wr32(s, 0x100c00, new_c00);

	/* Final MR0 DLL reset & FBIO strobe before unblocking FB */
	fexec_wr32(s, 0x10f300, in->mr[0] | 0x00000100U);
	fexec_nsec(s, 1000);
	fexec_wr32(s, 0x10f300, in->mr[0] & ~0x00000100U);
	fexec_nsec(s, 2000);
	fexec_wr32(s, 0x10f830, r830_tgt | 0x01000000U);
	fexec_wr32(s, 0x10f830, r830_tgt);

	if (in->chipset >= 0xd0)
		fexec_emit_phy(s, &in->phy_tgt, in->emit_f440, false);

	if (in->chipset >= 0xd0 && is_high != from_high) {
		fexec_wr32(s, 0x100750, in->cur_750 | 0x00000008U);
		fexec_wr32(s, 0x100710, 0x00000000);
		fexec_wait(s, 0x100710, 0x80000000, 0x80000000);
	}

	if (gf119_disp && new_c00 != old_c00)
		fexec_wr32(s, 0x61c140, new_c00);

	fexec_unblock(s);
	fexec_nsec(s, 13520);

	/* Post-unblock host/display restore & DDR3 PHY timing commit latch */
	if (in->chipset < 0xd0)
		fexec_wr32(s, 0x100b0c, 0x00080028);
	if (in->has_disp && !in->is_muxless)
		fexec_wr32(s, disp_reg, disp_unpause);
	fexec_wr32(s, 0x10f200, new_200 | 0x00000800U);

	if (is_high) {
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x1e67U);
		if (in->chipset < 0xd0)
			fexec_emit_phy(s, &in->phy_tgt, in->emit_f440, false);
		fexec_wr32(s, 0x10f050, 0xff001050);
	} else {
		fexec_wr32(s, 0x132018, 0x10001000);
		fexec_wr32(s, 0x10f824, (in->cur_824 & 0xffff0000U) | 0x79e7U);
		fexec_wr32(s, 0x10f808, new_808 & ~0x40000000U);
		if (in->chipset < 0xd0)
			fexec_emit_phy(s, &in->phy_tgt, in->emit_f440, false);
		fexec_wr32(s, 0x10f050, 0xff000450);
	}
	fexec_end(s);
}
/* FEXEC_CORE_END */

static void fexec_dmem_upload(struct nvkm_device *device, u32 offset,
			      const u32 *data, int nwords)
{
	int i;

	nvkm_wr32(device, 0x10a1c0, 0x01000000 | (offset & 0xffff));
	for (i = 0; i < nwords; i++)
		nvkm_wr32(device, 0x10a1c4, data[i]);
	nvkm_wr32(device, 0x10a1c0, 0x00000000);
	(void)nvkm_rd32(device, 0x10a080);
}


static void fexec_upload(struct nvkm_device *device, const u32 *code, int nwords)
{
	int i, npages = (nwords + 0x3f) >> 6;
	int total_words = npages * 0x40;

	/* Falcon v3+ IMEM pages are 256 bytes (64 words). The hardware
	 * VTLB marks each page BUSY on first word write, and only marks it
	 * USABLE when the last word (offset 0xfc) of the 64-word page is
	 * written. If an unpadded code image is uploaded, the trailing
	 * page stays BUSY, and the Falcon CPU instruction fetch freezes.
	 * Pad every upload to complete 64-word pages. */
	nvkm_wr32(device, 0x10a180, 0x01000000);
	for (i = 0; i < total_words; i++) {
		if ((i & 0x3f) == 0)
			nvkm_wr32(device, 0x10a188, i >> 6);
		nvkm_wr32(device, 0x10a184, (i < nwords) ? code[i] : 0);
	}
	nvkm_wr32(device, 0x10a180, 0x00000000);
	(void)nvkm_rd32(device, 0x10a080);
}

static bool fexec_resident_running = false;

/* VBlank-aligned memory reclock (Zero-Tear VBlank Onset Sync).
 * On NV50/GF100 display hardware (dispnv50/head.c, nouveau_display.c),
 * rgpos vline (0x616340) starts at 0 at VSync onset:
 *   - 0 .. vblanke (0x610ae8 >> 16)         : VSync + VBlank back porch
 *   - vblanke + 1 .. vblanks - 1            : Active display scanout
 *   - vblanks (0x610af0 >> 16) .. vtotal - 1: VBlank front porch
 * Signed vpos (matching nouveau_display.c calc()) is negative throughout
 * Vertical Blanking (-vblank_lines .. -1) and 0 .. vdisplay-1 during active
 * scanout. Waiting only for [vblanks .. vtotal) missed 90% of VBlank and
 * timed out after 50ms when sleeping 200-500us.
 * Here we sleep in short 80-150us steps until the pre-VBlank approach zone
 * (last 40 active lines), then tight-poll with udelay(1) for the exact leading edge
 * of VBlank so both the ~160us Falcon transition and the host 0x001548 PHY commit latch finish
 * 100% inside a single VBlank interval. */
static inline int
gf100_ram_calc_vpos(u32 vblanks, u32 vblanke, u32 vtotal, u32 vline,
		    int *vblank_lines, int *vdisplay)
{
	int vpos = (int)vline;
	int blines;

	if (vblanke >= vblanks) {
		if (vpos >= (int)vblanks)
			vpos -= (int)vtotal;
		blines = (int)(vblanke - vblanks + 1);
	} else {
		if (vpos >= (int)vblanks)
			vpos -= (int)vtotal;
		vpos -= (int)vblanke + 1;
		blines = (int)(vtotal - vblanks + vblanke + 1);
	}
	if (vblank_lines)
		*vblank_lines = blines;
	if (vdisplay)
		*vdisplay = (int)vtotal - blines;
	return vpos;
}

static bool
gf100_ram_read_head_timing(struct nvkm_device *device, int head,
			   u32 *vblanke, u32 *vblanks, u32 *vtotal)
{
	if (device->chipset >= 0xd0) {
		u32 pmask = nvkm_rd32(device, 0x612004) & 0x0000000f;
		u32 hoff = head * 0x300;
		u32 hz;

		if (!(pmask & BIT(head)))
			return false;
		hz = nvkm_rd32(device, 0x640450 + hoff);
		*vtotal  = (nvkm_rd32(device, 0x640414 + hoff) >> 16) & 0xffff;
		*vblanke = (nvkm_rd32(device, 0x64041c + hoff) >> 16) & 0xffff;
		*vblanks = (nvkm_rd32(device, 0x640420 + hoff) >> 16) & 0xffff;
		return hz && *vtotal && *vblanks && *vblanks < *vtotal;
	} else {
		u32 heads = nvkm_rd32(device, 0x610050);
		u32 state_off = head * 0x540;

		if (heads && !(heads & (2 << (head << 3))))
			return false;
		*vblanke = (nvkm_rd32(device, 0x610ae8 + state_off) >> 16) & 0xffff;
		*vblanks = (nvkm_rd32(device, 0x610af0 + state_off) >> 16) & 0xffff;
		*vtotal  = (nvkm_rd32(device, 0x610af8 + state_off) >> 16) & 0xffff;
		return *vtotal && *vblanks && *vblanks < *vtotal;
	}
}

static bool
gf100_ram_has_active_head(struct nvkm_device *device)
{
	int head, max_heads = (device->chipset >= 0xd0) ? 4 : 2;
	u32 vblanke, vblanks, vtotal;

	if (!device->disp || nvkm_has_quirk(device, NOUVEAU_QUIRK_OPTIMUS_MUXLESS))
		return false;
	for (head = 0; head < max_heads; head++) {
		if (gf100_ram_read_head_timing(device, head, &vblanke, &vblanks, &vtotal))
			return true;
	}
	return false;
}

static int
gf100_ram_read_vpos(struct nvkm_device *device, int head)
{
	u32 rgpos_off = head * 0x800;
	u32 vblanke, vblanks, vtotal, vline;

	if (!gf100_ram_read_head_timing(device, head, &vblanke, &vblanks, &vtotal))
		return 0;
	vline = nvkm_rd32(device, 0x616340 + rgpos_off) & 0xffff;
	return gf100_ram_calc_vpos(vblanks, vblanke, vtotal, vline, NULL, NULL);
}

static int
gf100_ram_wait_vblank(struct nvkm_device *device, int *out_head)
{
	struct nvkm_subdev *subdev;
	unsigned long deadline;
	int head, max_heads, i;

	if (out_head)
		*out_head = -1;
	if (!nvkm_boolopt(device->cfgopt, "NvFermiVblankSync", true))
		return 0;
	if (!device->disp || !device->fb)
		return 0;
	if (nvkm_has_quirk(device, NOUVEAU_QUIRK_OPTIMUS_MUXLESS))
		return 0;
	subdev = &device->fb->subdev;
	max_heads = (device->chipset >= 0xd0) ? 4 : 2;

	for (head = 0; head < max_heads; head++) {
		u32 vtotal, vblanks, vblanke, vline;
		u32 rgpos_off = head * 0x800;
		int vblank_lines = 0, vdisplay = 0, vpos = 0;

		if (!gf100_ram_read_head_timing(device, head, &vblanke, &vblanks, &vtotal))
			continue;

		if (out_head)
			*out_head = head;

		deadline = jiffies + msecs_to_jiffies(40);
		while (time_before(jiffies, deadline)) {
			vline = nvkm_rd32(device, 0x616340 + rgpos_off) & 0xffff;
			vpos = gf100_ram_calc_vpos(vblanks, vblanke, vtotal, vline,
						   &vblank_lines, &vdisplay);

			/* Pre-VBlank approach zone: last 160 active lines (~1.17ms at 120Hz,
			 * ~2.37ms at 60Hz) so usleep_range(80, 150) cannot jump past VBlank.
			 * Trigger at vdisplay - 10 (~80us before VBlank at 120Hz) rather than
			 * earlier (-14 drains the GPU display ISO FIFO during bottom active
			 * lines 1070..1079 and stutters) or mid-VBlank (vpos < 0, which spills). */
			if (vdisplay > 165 && vpos >= vdisplay - 160 && vpos < vdisplay) {
				for (i = 0; i < 2500; i++) {
					vline = nvkm_rd32(device, 0x616340 + rgpos_off) & 0xffff;
					vpos = gf100_ram_calc_vpos(vblanks, vblanke, vtotal, vline,
								   &vblank_lines, &vdisplay);
					if (vpos >= vdisplay - 10 || vpos < 0)
						return vpos;
					udelay(1);
				}
				return vpos;
			}

			usleep_range(80, 150);
		}
		nvkm_debug(subdev, "DDR3: vblank wait timeout on head %d (vpos %d, blank %u..%u/%u)\n",
			   head, vpos, vblanks, vblanke, vtotal);
		return vpos;
	}
	return 0;
}

/* Run command @cmd on the resident Falcon DMEM interpreter (0 = probe/pre-warm,
 * 1 = execute DMEM script at 0x1000).  @freq is the expected memory clock
 * afterwards (0 = skip clock check).  @host_latch: strobe the 0x001548 PHY
 * commit latch from the host after DONE (non-GF108). */
static int
gf100_ram_fexec_run(struct gf100_ram *ram, const u32 *dmem_script,
		    int dmem_nwords, u32 cmd, u32 freq, bool host_latch)
{
	struct nvkm_subdev *subdev = &ram->base.fb->subdev;
	struct nvkm_device *device = subdev->device;
	unsigned long deadline;
	u32 done = 0, cur = 0, pmc;
	int i, sync_head = -1, vpos_start = 0, vpos_end = 0;
	ktime_t t_start;
	s64 exec_us;

	/* Check if resident executor is already running and ready in Falcon IMEM */
	if (fexec_resident_running) {
		u32 s0 = nvkm_rd32(device, 0x10a080);

		/* Across S3 suspend/resume or Falcon reset, IMEM is cleared and S0 drops to 0x0.
		 * If our resident handshake signature (0xE1EC0001) is missing, Falcon is uninitialized.
		 * Fall back immediately to the cold path to reload the resident executor. */
		if (s0 != 0xE1EC0001) {
			nvkm_info(subdev, "DDR3: Falcon lost resident executor across suspend/reset (S0=%08x, PC=%08x), reloading via cold path\n",
				  s0, nvkm_rd32(device, 0x10aff0));
			fexec_resident_running = false;
		}
	}

	if (fexec_resident_running) {
		u32 uc_ctrl = nvkm_rd32(device, 0x10a100);
		u32 pc = nvkm_rd32(device, 0x10aff0);

		if (unlikely(uc_ctrl & 0x10)) {
			nvkm_warn(subdev, "DDR3: Falcon stopped (UC=%08x, PC=%08x), restarting directly without PMC reset\n",
				  uc_ctrl, pc);
		}

		if (dmem_script && dmem_nwords > 0)
			fexec_dmem_upload(device, 0x1000, dmem_script, dmem_nwords);

		/* Wait for exact VBlank onset immediately before triggering Falcon.
		 * Do NOT call printk/nvkm_info between vblank sync and 0x10a084 trigger! */
		vpos_start = gf100_ram_wait_vblank(device, &sync_head);
		t_start = ktime_get();

		if (unlikely(uc_ctrl & 0x10)) {
			nvkm_wr32(device, 0x10a080, 0x00000000);
			nvkm_wr32(device, 0x10a084, cmd);
			nvkm_wr32(device, 0x10a10c, 0x00000000);
			nvkm_wr32(device, 0x10a104, 0x00000000);
			nvkm_wr32(device, 0x10a100, 0x00000002);
		} else {
			/* Falcon is running resident: write command to SCRATCH3 */
			nvkm_wr32(device, 0x10a080, 0x00000000);  /* clear DONE */
			nvkm_wr32(device, 0x10a084, cmd);         /* send cmd: 1=900, 2=324 */
		}
		(void)nvkm_rd32(device, 0x10a084);

		/* Fast tight-poll for the first 600us so we catch completion (~160us)
		 * and strobe the 0x001548 PHY commit latch while STILL inside VBlank! */
		for (i = 0; i < 300; i++) {
			done = nvkm_rd32(device, 0x10a080);
			if (done)
				break;
			udelay(2);
		}
		if (!done) {
			deadline = jiffies + msecs_to_jiffies(2000);
			do {
				done = nvkm_rd32(device, 0x10a080);
				if (done)
					break;
				usleep_range(100, 200);
			} while (time_before(jiffies, deadline));
		}

		if (done == 0xE1EC0001) {
			/* Assert hardware PHY timing commit latch from host inside VBlank */
			if (host_latch) {
				nvkm_wr32(device, 0x001548, 0x00000101);
				nvkm_wr32(device, 0x001548, 0x80000101);
				(void)nvkm_rd32(device, 0x001548);
			}

			exec_us = ktime_us_delta(ktime_get(), t_start);
			if (sync_head >= 0)
				vpos_end = gf100_ram_read_vpos(device, sync_head);
			if (!freq) {
				nvkm_info(subdev, "DDR3: resident executor cmd=%u DONE in %lld us (no clock check)\n",
					  cmd, exec_us);
				return 0;
			}

			for (i = 0; i < 20; i++) {
				cur = nvkm_clk_read(device->clk, nv_clk_src_mem);
				if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
					break;
				udelay(5);
			}
			if (!cur || abs((int)cur - (int)freq) >= (int)(freq / 20)) {
				deadline = jiffies + msecs_to_jiffies(100);
				do {
					cur = nvkm_clk_read(device->clk, nv_clk_src_mem);
					if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
						break;
					usleep_range(500, 1000);
				} while (time_before(jiffies, deadline));
			}

			u32 f0 = nvkm_rd32(device, 0x1373f0);
			u32 f_mpll = nvkm_clk_read(device->clk, nv_clk_src_mpll);
			u32 f_mdiv = nvkm_clk_read(device->clk, nv_clk_src_mdiv);
			nvkm_info(subdev, "DDR3: resident fast-path DONE in %lld us (vpos %d -> %d): cmd=%u, 0x1373f0=%08x, mpll=%u kHz, mdiv=%u kHz, mem=%u kHz (target %u)\n",
				  exec_us, vpos_start, vpos_end, cmd, f0, f_mpll, f_mdiv, cur, freq);
			if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
				return 0;
			nvkm_error(subdev, "DDR3: resident fast-path completed, but readback %u kHz != target %u kHz!\n",
				  cur, freq);
			nvkm_error(subdev, "DDR3: diag 132000=%08x 132004=%08x 132020=%08x 132024=%08x 137360=%08x 137390=%08x 10a7a0=%08x 10a7ac=%08x\n",
				   nvkm_rd32(device, 0x132000), nvkm_rd32(device, 0x132004),
				   nvkm_rd32(device, 0x132020), nvkm_rd32(device, 0x132024),
				   nvkm_rd32(device, 0x137360), nvkm_rd32(device, 0x137390),
				   nvkm_rd32(device, 0x10a7a0), nvkm_rd32(device, 0x10a7ac));
			return -EIO;
		}

		nvkm_error(subdev, "DDR3: resident executor fast-path %s (cmd=%u SCRATCH2=%08x SCRATCH3=%08x UC=%08x PC=%08x ST=%08x)\n",
			   done ? "error" : "timeout", cmd, done,
			   nvkm_rd32(device, 0x10a084),
			   nvkm_rd32(device, 0x10a100),
			   nvkm_rd32(device, 0x10aff0),
			   nvkm_rd32(device, 0x10a128));
		fexec_resident_running = false;
		return -ETIMEDOUT;
	}

	/* Cold path: First transition after boot - reset PDAEMON and start resident executor */
	/* Safety check: Never reset PDAEMON via 0x000200 if memory clock > 450 MHz (DLL-ON) */
	cur = nvkm_clk_read(device->clk, nv_clk_src_mem);
	if (cur > 450000) {
		nvkm_error(subdev, "DDR3: refusing cold-path PDAEMON reset while memory clock is %u kHz!\n", cur);
		return -EBUSY;
	}

	/* Reset PDAEMON */
	pmc = nvkm_rd32(device, 0x000200);
	nvkm_wr32(device, 0x000200, pmc & ~0x00002000);
	nvkm_rd32(device, 0x000200);
	nvkm_wr32(device, 0x000200, pmc | 0x00002000);
	nvkm_rd32(device, 0x000200);

	/* Wait for crypto + IMEM/DMEM reset scrubbers */
	nvkm_msec(device, 2000,
		if (!(nvkm_rd32(device, 0x10a180) & 0x80000000) && !(nvkm_rd32(device, 0x10a10c) & 0x00000006))
			break;
	);
	usleep_range(2000, 3000);

	/* Re-unlock PDAEMON */
	nvkm_mask(device, 0x10a048, 0x00000001, 0x00000001);
	nvkm_mask(device, 0x10a090, 0x00010000, 0x00010000);
	nvkm_wr32(device, 0x10a004, 0x00000008);
	nvkm_wr32(device, 0x10a600, 0x00000000);
	nvkm_wr32(device, 0x10a604, 0x00000000);
	nvkm_wr32(device, 0x10a608, 0x00000004);
	nvkm_wr32(device, 0x10a60c, 0x00000005);
	nvkm_wr32(device, 0x10a610, 0x00000006);

	/* Wait for PDAEMON I/O to open */
	deadline = jiffies + msecs_to_jiffies(1000);
	while (time_before(jiffies, deadline)) {
		nvkm_wr32(device, 0x10a080, 0x0000000a);
		if (nvkm_rd32(device, 0x10a080) == 0x0000000a)
			break;
		usleep_range(1000, 2000);
	}
	nvkm_wr32(device, 0x10a080, 0x00000000);

	nvkm_info(subdev, "DDR3: PDAEMON reset+re-unlock for native executor\n");

	/* Clear and disable Falcon interrupts */
	nvkm_wr32(device, 0x10a014, 0xffffffff);
	nvkm_wr32(device, 0x10a004, 0xffffffff);

	/* Upload program to IMEM and optional script to DMEM */
	if (device->chipset >= 0xd0)
		fexec_upload(device, fexec_interp_fuc4, ARRAY_SIZE(fexec_interp_fuc4));
	else
		fexec_upload(device, fexec_interp_fuc3, ARRAY_SIZE(fexec_interp_fuc3));
	if (dmem_script && dmem_nwords > 0)
		fexec_dmem_upload(device, 0x1000, dmem_script, dmem_nwords);
	nvkm_wr32(device, 0x10a080, 0x00000000);  /* clear DONE */
	nvkm_wr32(device, 0x10a084, cmd);         /* send cmd: 0=probe, 1=run DMEM */
	(void)nvkm_rd32(device, 0x10a080);
	(void)nvkm_rd32(device, 0x10a084);

	nvkm_info(subdev, "DDR3: native executor: cmd=%u (target %u kHz), starting (UC=%08x)\n",
		  cmd, freq, nvkm_rd32(device, 0x10a100));

	/* Align cold-path START to VBlank onset as well */
	vpos_start = gf100_ram_wait_vblank(device, &sync_head);
	t_start = ktime_get();

	/* ENTRY=0, START */
	nvkm_wr32(device, 0x10a10c, 0x00000000);
	nvkm_wr32(device, 0x10a104, 0x00000000);
	nvkm_wr32(device, 0x10a100, 0x00000002);
	(void)nvkm_rd32(device, 0x10a100);

	/* Fast tight-poll for the first 600us so cold-path also latches inside VBlank */
	for (i = 0; i < 300; i++) {
		done = nvkm_rd32(device, 0x10a080);
		if (done)
			break;
		udelay(2);
	}
	if (!done) {
		deadline = jiffies + msecs_to_jiffies(2000);
		do {
			done = nvkm_rd32(device, 0x10a080);
			if (done)
				break;
			usleep_range(100, 200);
		} while (time_before(jiffies, deadline));
	}

	if (done == 0xE1EC0001) {
		fexec_resident_running = true;

		/* Assert hardware PHY timing commit latch from host inside VBlank */
		if (host_latch) {
			nvkm_wr32(device, 0x001548, 0x00000101);
			nvkm_wr32(device, 0x001548, 0x80000101);
			(void)nvkm_rd32(device, 0x001548);
		}

		exec_us = ktime_us_delta(ktime_get(), t_start);
		if (sync_head >= 0)
			vpos_end = gf100_ram_read_vpos(device, sync_head);
		if (!freq) {
			nvkm_info(subdev, "DDR3: native resident executor started, cmd=%u DONE in %lld us (no clock check)\n",
				  cmd, exec_us);
			return 0;
		}

		for (i = 0; i < 20; i++) {
			cur = nvkm_clk_read(device->clk, nv_clk_src_mem);
			if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
				break;
			udelay(5);
		}
		if (!cur || abs((int)cur - (int)freq) >= (int)(freq / 20)) {
			deadline = jiffies + msecs_to_jiffies(100);
			do {
				cur = nvkm_clk_read(device->clk, nv_clk_src_mem);
				if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
					break;
				usleep_range(500, 1000);
			} while (time_before(jiffies, deadline));
		}

		u32 f0 = nvkm_rd32(device, 0x1373f0);
		u32 f_mpll = nvkm_clk_read(device->clk, nv_clk_src_mpll);
		u32 f_mdiv = nvkm_clk_read(device->clk, nv_clk_src_mdiv);
		nvkm_info(subdev, "DDR3: native resident executor started DONE in %lld us (vpos %d -> %d): cmd=%u, 0x1373f0=%08x, mpll=%u kHz, mdiv=%u kHz, mem=%u kHz (target %u)\n",
			  exec_us, vpos_start, vpos_end, cmd, f0, f_mpll, f_mdiv, cur, freq);
		if (cur && abs((int)cur - (int)freq) < (int)(freq / 20))
			return 0;
		nvkm_error(subdev, "DDR3: executor completed, but readback %u kHz does NOT match target %u kHz!\n",
			  cur, freq);
		return -EIO;
	}

	nvkm_error(subdev, "DDR3: native executor %s (cmd=%u SCRATCH2=%08x SCRATCH3=%08x UC=%08x PC=%08x STATUS=%08x)\n",
		   done ? "error" : "timeout", cmd, done,
		   nvkm_rd32(device, 0x10a084),
		   nvkm_rd32(device, 0x10a100),
		   nvkm_rd32(device, 0x10aff0),
		   nvkm_rd32(device, 0x10a128));
	return -ETIMEDOUT;
}

static bool fexec_boot_phy_valid;
static struct gf100_ddr3_phy fexec_boot_phy;
static u32 fexec_boot_f658;
static u32 fexec_boot_668;

static void
gf100_ddr3_phy_unpack(struct nvkm_bios *bios, u32 rammap_data, u8 hdr,
		      struct gf100_ddr3_phy *phy)
{
	u32 rm_05 = nvbios_rd32(bios, rammap_data + 0x05);
	u8 rm_09 = (hdr > 0x09) ? nvbios_rd08(bios, rammap_data + 0x09) : 0;
	u8 rm_0a = (hdr > 0x0a) ? nvbios_rd08(bios, rammap_data + 0x0a) : 0;
	u8 rm_0b = (hdr > 0x0b) ? nvbios_rd08(bios, rammap_data + 0x0b) : 0;

	gf100_ddr3_phy_unpack_raw(rm_05, rm_09, rm_0a, rm_0b,
				  &fexec_boot_phy, phy);
}

static int
gf100_ram_calc_ddr3_step(struct gf100_ram *ram, u32 freq, bool from_cold_bypass)
{
	struct nvkm_subdev *subdev = &ram->base.fb->subdev;
	struct nvkm_device *device = subdev->device;
	struct nvkm_bios *bios = device->bios;
	struct nvbios_ramcfg cfg, cfg_lo, cfg_hi, cfg_boot;
	struct gf100_ddr3_phy phy_lo, phy_hi, phy_tgt;
	struct fexec_ddr3_input *in;
	struct fexec_script *s;
	u8 ver, cnt, hdr, rver, rhdr, tver = 0, thdr = 0, tcnt = 0, tlen = 0, strap;
	u8 lo_ver, lo_hdr, lo_cnt, lo_rver, lo_rhdr;
	u8 hi_ver, hi_hdr, hi_cnt, hi_rver, hi_rhdr;
	u8 b_ver, b_hdr, b_cnt, b_rver, b_rhdr;
	u8 tgt_r0d = 0, lo_r0d = 0, hi_r0d = 0, lo_b3 = 0, hi_b3 = 0;
	u8 lo_09 = 0, lo135_09 = 0, lo135_b3 = 0;
	u32 rammap_data, ramcfg_data, lo_rm, hi_rm, lo_rc, hi_rc, b_rm, b_rc;
	u32 lo_freq, hi_freq, cur, fbpas, fbpam, fbpa_mask, fbpa_base, f3f8_bits = 0;
	u32 new_200 = 0, new_808 = 0;
	int N1 = 0, M1 = 0, P = 0, ret, i;
	bool is_high, has_refpll, emit_f440;

	cur = nvkm_clk_read(device->clk, nv_clk_src_mem);

	rammap_data = nvbios_rammapEm(bios, freq / 1000, &ver, &hdr,
				      &cnt, &rver, &cfg);
	if (!rammap_data || ver != 0x10 || hdr < 0x0e) {
		nvkm_error(subdev, "DDR3: missing/invalid VBIOS rammap for %u MHz\n",
			   freq / 1000);
		return -EINVAL;
	}

	strap = nvbios_ramcfg_index(subdev);
	if (strap >= cnt) {
		nvkm_error(subdev, "DDR3: invalid ramcfg strap %u >= %u\n",
			   strap, cnt);
		return -EINVAL;
	}

	ramcfg_data = nvbios_rammapSp(bios, rammap_data, ver, hdr, cnt, rver,
				      strap, &rver, &rhdr, &cfg);
	if (!ramcfg_data) {
		nvkm_error(subdev, "DDR3: missing ramcfg entry for strap %u\n",
			   strap);
		return -EINVAL;
	}
	if (rhdr > 0x0d)
		tgt_r0d = nvbios_rd08(bios, ramcfg_data + 0x0d) & 0x0f;

	if (cfg.ramcfg_timing != 0xff) {
		if (!nvbios_timingEp(bios, cfg.ramcfg_timing, &tver, &thdr,
				     &tcnt, &tlen, &cfg) || tver != 0x10) {
			nvkm_error(subdev, "DDR3: invalid timing entry %u (ver 0x%02x)\n",
				   cfg.ramcfg_timing, tver);
			return -EINVAL;
		}
	}

	fbpas = nvkm_rd32(device, 0x02243c);
	fbpam = nvkm_rd32(device, 0x022550);
	fbpa_mask = fbpas ? (((1U << fbpas) - 1) & ~fbpam) : 0x07;
	fbpa_base = 0x110000 + (fbpa_mask ? (__ffs(fbpa_mask) * 0x1000) : 0);
	for (i = 0; i < 16; i++) {
		if (fbpa_mask & BIT(i))
			f3f8_bits |= BIT(2 * i);
	}

	/* Compute VBIOS-driven 0x10f400..0x10f468 PHY states for low, high, and
	 * target ranges, plus board-level diffs for 0x10f440, 0x10f870, 0x10f618. */
	gf100_ddr3_phy_unpack(bios, rammap_data, hdr, &phy_tgt);
	phy_lo = phy_tgt;
	phy_hi = phy_tgt;
	lo_r0d = tgt_r0d;
	hi_r0d = tgt_r0d;
	lo_b3 = cfg.ramcfg_10_03_0f;
	hi_b3 = cfg.ramcfg_10_03_0f;

	lo_freq = ram->ddr3_lo ? ram->ddr3_lo : 324000;
	hi_freq = ram->ddr3_hi ? ram->ddr3_hi : 800000;
	lo_rm = nvbios_rammapEm(bios, lo_freq / 1000, &lo_ver, &lo_hdr,
				&lo_cnt, &lo_rver, &cfg_lo);
	if (lo_rm && lo_ver == 0x10 && lo_hdr >= 0x0c) {
		gf100_ddr3_phy_unpack(bios, lo_rm, lo_hdr, &phy_lo);
		if (strap < lo_cnt) {
			lo_rc = nvbios_rammapSp(bios, lo_rm, lo_ver, lo_hdr,
						lo_cnt, lo_rver, strap,
						&lo_rver, &lo_rhdr, &cfg_lo);
			if (lo_rc) {
				lo_b3 = cfg_lo.ramcfg_10_03_0f;
				lo_09 = cfg_lo.ramcfg_10_09_0f |
					(cfg_lo.ramcfg_10_09_f0 << 4);
				lo_r0d = (lo_rhdr > 0x0d) ?
					 (nvbios_rd08(bios, lo_rc + 0x0d) & 0x0f) : 0;
			}
		}
	}
	lo135_09 = lo_09;
	lo135_b3 = lo_b3;
	b_rm = nvbios_rammapEm(bios, 135, &b_ver, &b_hdr,
			       &b_cnt, &b_rver, &cfg_boot);
	if (b_rm && b_ver == 0x10 && b_hdr >= 0x0c && strap < b_cnt) {
		b_rc = nvbios_rammapSp(bios, b_rm, b_ver, b_hdr, b_cnt,
				       b_rver, strap, &b_rver, &b_rhdr,
				       &cfg_boot);
		if (b_rc) {
			lo135_09 = cfg_boot.ramcfg_10_09_0f |
				   (cfg_boot.ramcfg_10_09_f0 << 4);
			lo135_b3 = cfg_boot.ramcfg_10_03_0f;
		}
	}
	hi_rm = nvbios_rammapEm(bios, hi_freq / 1000, &hi_ver, &hi_hdr,
				&hi_cnt, &hi_rver, &cfg_hi);
	if (hi_rm && hi_ver == 0x10 && hi_hdr >= 0x0c) {
		gf100_ddr3_phy_unpack(bios, hi_rm, hi_hdr, &phy_hi);
		if (strap < hi_cnt) {
			hi_rc = nvbios_rammapSp(bios, hi_rm, hi_ver, hi_hdr,
						hi_cnt, hi_rver, strap,
						&hi_rver, &hi_rhdr, &cfg_hi);
			if (hi_rc) {
				hi_b3 = cfg_hi.ramcfg_10_03_0f;
				hi_r0d = (hi_rhdr > 0x0d) ?
					 (nvbios_rd08(bios, hi_rc + 0x0d) & 0x0f) : 0;
			}
		}
	}
	emit_f440 = (phy_lo.r440 != phy_hi.r440) ||
		    (phy_tgt.r440 != fexec_boot_phy.r440);

	in = kzalloc(sizeof(*in), GFP_KERNEL);
	s = kzalloc(sizeof(*s), GFP_KERNEL);
	if (!in || !s) {
		kfree(in);
		kfree(s);
		return -ENOMEM;
	}

	in->cur_mr0 = nvkm_rd32(device, fbpa_base + 0x300);
	in->cur_mr1 = nvkm_rd32(device, fbpa_base + 0x304);
	ram->base.mr[0] = in->cur_mr0;
	ram->base.mr[1] = in->cur_mr1;
	ram->base.mr[2] = nvkm_rd32(device, fbpa_base + 0x320);
	ram->base.target.freq = freq;
	ram->base.target.bios = cfg;
	ram->base.next = &ram->base.target;

	if (cfg.ramcfg_timing != 0xff) {
		ret = nvkm_sddr3_calc(&ram->base);
		if (ret) {
			nvkm_error(subdev, "DDR3: nvkm_sddr3_calc failed: %d\n", ret);
			kfree(in);
			kfree(s);
			return ret;
		}
	}

	ret = gt215_pll_calc(subdev, &ram->mempll, freq, &N1, NULL, &M1, &P);
	if (ret <= 0) {
		nvkm_error(subdev, "DDR3: mempll calc failed for %u kHz: %d\n",
			   freq, ret);
		kfree(in);
		kfree(s);
		return ret ? ret : -ERANGE;
	}

	/* GF108 (0xc1) has no REFPLL and uses 0x137360 bit 1 (3->2);
	 * big-Fermi (GF100..GF116) uses 0x10fe20 and GF119 (0xd9) uses
	 * 0x132020 REFPLL, both with 0x137360 bit 1 clear (1->0). */
	has_refpll = (device->chipset != 0xc1 && device->chipset < 0xd0);
	is_high = !cfg.ramcfg_10_02_01 && !(cfg.ramcfg_10_05 || cfg.ramcfg_10_06);

	in->chipset = device->chipset;
	in->freq = freq;
	in->cur = cur;
	in->from_cold_bypass = from_cold_bypass;
	in->has_disp = gf100_ram_has_active_head(device);
	in->is_muxless = nvkm_has_quirk(device, NOUVEAU_QUIRK_OPTIMUS_MUXLESS);
	in->has_refpll = has_refpll;
	in->fbpa_mask = fbpa_mask;
	in->f3f8_bits = f3f8_bits;
	in->phy_lo = phy_lo;
	in->phy_tgt = phy_tgt;
	in->emit_f440 = emit_f440;
	in->boot_f658 = fexec_boot_f658;
	in->ramcfg_timing = cfg.ramcfg_timing;
	in->ramcfg_DLLoff = cfg.ramcfg_DLLoff;
	in->ramcfg_10_02_01 = cfg.ramcfg_10_02_01;
	in->ramcfg_10_02_02 = cfg.ramcfg_10_02_02;
	in->ramcfg_10_02_04 = cfg.ramcfg_10_02_04;
	in->ramcfg_10_02_08 = cfg.ramcfg_10_02_08;
	in->ramcfg_10_02_10 = cfg.ramcfg_10_02_10;
	in->ramcfg_10_02_20 = cfg.ramcfg_10_02_20;
	in->ramcfg_10_03_0f = cfg.ramcfg_10_03_0f;
	in->ramcfg_10_05 = cfg.ramcfg_10_05;
	in->ramcfg_10_06 = cfg.ramcfg_10_06;
	in->ramcfg_10_07 = cfg.ramcfg_10_07;
	in->ramcfg_10_08 = cfg.ramcfg_10_08;
	in->ramcfg_10_09_0f = cfg.ramcfg_10_09_0f;
	in->ramcfg_10_09_f0 = cfg.ramcfg_10_09_f0;
	in->lo_b3 = lo_b3;
	in->hi_b3 = hi_b3;
	in->lo_r0d = lo_r0d;
	in->hi_r0d = hi_r0d;
	in->tgt_r0d = tgt_r0d;
	in->timing_10_CL = cfg.timing_10_CL;
	in->timing_10_18 = cfg.timing_10_18;
	in->timing_10_RP = cfg.timing_10_RP;
	in->timing_10_RAS = cfg.timing_10_RAS;
	in->timing_10_RFC = cfg.timing_10_RFC;
	in->timing_10_RC = cfg.timing_10_RC;
	in->timing_10_RCDWR = cfg.timing_10_RCDWR;
	in->timing_10_RCDRD = cfg.timing_10_RCDRD;
	in->timing_10_CWL = cfg.timing_10_CWL;
	in->timing_10_WR = cfg.timing_10_WR;
	in->timing_10_WTR = cfg.timing_10_WTR;
	in->timing_10_20 = cfg.timing_10_20;
	in->timing_10_21 = cfg.timing_10_21;
	in->timing_10_13 = cfg.timing_10_13;
	in->timing_10_RRD = cfg.timing_10_RRD;
	in->timing_10_24 = cfg.timing_10_24;
	in->N1 = N1;
	in->M1 = M1;
	in->P = P;
	in->rN = 21;
	in->rM = 15;
	in->rP = 1;
	if (!has_refpll && device->chipset >= 0xd0 && ram->mempll.refclk &&
	    gt215_pll_calc(subdev, &ram->refpll, ram->mempll.refclk,
			   &in->rN, NULL, &in->rM, &in->rP) <= 0) {
		in->rN = 21;
		in->rM = 15;
		in->rP = 1;
	}
	in->mr[0] = ram->base.mr[0];
	in->mr[1] = ram->base.mr[1];
	in->mr[2] = ram->base.mr[2];
	in->cur_200 = nvkm_rd32(device, fbpa_base + 0x200);
	in->cur_224 = nvkm_rd32(device, fbpa_base + 0x224);
	in->cur_290 = nvkm_rd32(device, fbpa_base + 0x290);
	in->cur_294 = nvkm_rd32(device, fbpa_base + 0x294);
	in->cur_298 = nvkm_rd32(device, fbpa_base + 0x298);
	in->cur_29c = nvkm_rd32(device, fbpa_base + 0x29c);
	in->cur_2a0 = nvkm_rd32(device, fbpa_base + 0x2a0);
	in->cur_604 = nvkm_rd32(device, fbpa_base + 0x604);
	in->cur_60c = nvkm_rd32(device, fbpa_base + 0x60c);
	in->cur_610 = nvkm_rd32(device, fbpa_base + 0x610);
	in->cur_614 = nvkm_rd32(device, fbpa_base + 0x614);
	in->cur_668 = nvkm_rd32(device, fbpa_base + 0x668);
	in->en_668 = ((fexec_boot_668 & 0x80000000U) != 0) ||
		     (lo135_09 != lo_09) || (lo135_b3 != lo_b3);
	in->cur_808 = nvkm_rd32(device, fbpa_base + 0x808);
	in->cur_824 = nvkm_rd32(device, fbpa_base + 0x824);
	in->cur_3ec = nvkm_rd32(device, 0x1373ec);
	in->cur_3f8 = nvkm_rd32(device, 0x1373f8);
	in->cur_c00 = nvkm_rd32(device, 0x100c00);
	in->cur_2000 = nvkm_rd32(device, 0x132000);
	in->cur_310 = nvkm_rd32(device, 0x137310);
	if (has_refpll)
		in->cur_fe20 = nvkm_rd32(device, 0x10fe20);
	else if (device->chipset >= 0xd0)
		in->cur_2020 = nvkm_rd32(device, 0x132020);
	if (device->chipset >= 0xd0 && is_high != (cur > 450000))
		in->cur_750 = nvkm_rd32(device, 0x100750);
	if (device->chipset >= 0xd0 && in->has_disp && !in->is_muxless) {
		in->cur_62c000 = nvkm_rd32(device, 0x62c000);
		in->cur_61c140 = nvkm_rd32(device, 0x61c140);
	}
	if (is_high) {
		for (i = 0; i < 16; i++) {
			u32 pbase;

			if (!(fbpa_mask & BIT(i)))
				continue;
			pbase = 0x110000 + (i * 0x1000);
			in->p620[i] = nvkm_rd32(device, pbase + 0x620);
			in->p628[i] = nvkm_rd32(device, pbase + 0x628);
			in->p630[i] = nvkm_rd32(device, pbase + 0x630);
		}
	}

	gf100_ddr3_build_script(in, s, &new_200, &new_808);
	kfree(in);

	if (s->nwords >= ARRAY_SIZE(s->buf)) {
		nvkm_error(subdev, "DDR3: fexec script overflow (%d words)\n", s->nwords);
		kfree(s);
		return -ENOSPC;
	}

	nvkm_info(subdev, "DDR3: VBIOS reclock %u -> %u kHz (%d words, chip %02x, strap %u, %s%s, N/M/P=%d/%d/%d, 200=%08x 808=%08x r0d=%x 440=%08x 444=%08x mr=%04x/%04x/%04x)\n",
		  cur, freq, s->nwords, device->chipset, strap,
		  is_high ? "DLL-ON" : "DLL-OFF",
		  from_cold_bypass ? ", bypass->MPLL" : "",
		  N1, M1, P, new_200, new_808, tgt_r0d, phy_tgt.r440, phy_tgt.r444,
		  ram->base.mr[0] & 0xffff, ram->base.mr[1] & 0xffff,
		  ram->base.mr[2] & 0xffff);

	if (!fexec_resident_running) {
		ret = gf100_ram_fexec_run(ram, NULL, 0, 0, 0, false);
		if (ret) {
			kfree(s);
			return ret;
		}
	}

	ret = gf100_ram_fexec_run(ram, s->buf, s->nwords, 1, freq,
				  has_refpll);
	kfree(s);
	return ret;
}

static int
gf100_ram_calc_ddr3(struct gf100_ram *ram, u32 freq)
{
	struct nvkm_subdev *subdev = &ram->base.fb->subdev;
	struct nvkm_device *device = subdev->device;
	u32 cur, fbpas, fbpam, fbpa_mask, fbpa_base;
	bool on_bypass;
	int ret;

	cur = nvkm_clk_read(device->clk, nv_clk_src_mem);

	/* Phase 1 covers GF100..GF116 + GF108 (chipset < 0xd0).
	 * Phase 2 covers GF119 (0xd9, has PDAEMON) under NvFermiMemReclock;
	 * GF117 (0xd7) has .pmu = NULL and cannot run PDAEMON fexec. */
	if (device->chipset >= 0xd0 && !device->pmu) {
		if (!ram->ddr3_skip_logged) {
			nvkm_info(subdev, "DDR3: no PDAEMON PMU available for chip %02x, memory stays at %u kHz\n",
				  device->chipset, cur);
			ram->ddr3_skip_logged = true;
		}
		return 0;
	}

	if (freq == 135000)
		freq = ram->ddr3_lo ? ram->ddr3_lo : 324000;

	if (!fexec_boot_phy_valid && cur <= 450000) {
		fbpas = nvkm_rd32(device, 0x02243c);
		fbpam = nvkm_rd32(device, 0x022550);
		fbpa_mask = fbpas ? (((1U << fbpas) - 1) & ~fbpam) : 0x07;
		fbpa_base = 0x110000 + (fbpa_mask ? (__ffs(fbpa_mask) * 0x1000) : 0);
		fexec_boot_phy.r468 = nvkm_rd32(device, fbpa_base + 0x468);
		fexec_boot_phy.r420 = nvkm_rd32(device, fbpa_base + 0x420);
		fexec_boot_phy.r430 = nvkm_rd32(device, fbpa_base + 0x430);
		fexec_boot_phy.r400 = nvkm_rd32(device, fbpa_base + 0x400);
		fexec_boot_phy.r410 = nvkm_rd32(device, fbpa_base + 0x410);
		fexec_boot_phy.r440 = nvkm_rd32(device, fbpa_base + 0x440);
		fexec_boot_phy.r444 = nvkm_rd32(device, fbpa_base + 0x444);
		fexec_boot_f658     = nvkm_rd32(device, fbpa_base + 0x658);
		fexec_boot_668      = nvkm_rd32(device, fbpa_base + 0x668);
		fexec_boot_phy_valid = true;
	}

	on_bypass = (nvkm_rd32(device, 0x137360) & 0x00000001) != 0;

	if (cur && abs((int)cur - (int)freq) < (int)(freq / 100)) {
		/* On cold boot or S3 resume, DRAM starts on the mdiv bypass
		 * (0x137360 bit 0 = 1) with REFPLL and MPLL powered down.
		 * Matching NVIDIA 390.157 Block 20, warm low MPLL once so
		 * every subsequent switch is a stutter-free MPLL <-> MPLL
		 * transition (covers both 324 MHz and 405 MHz DDR3 boards). */
		if ((on_bypass || !fexec_resident_running) && cur <= 450000) {
			nvkm_info(subdev, "DDR3: pre-warming resident Falcon interpreter (%u kHz bypass -> MPLL)\n", cur);
			return gf100_ram_calc_ddr3_step(ram, freq, on_bypass);
		}
		nvkm_debug(subdev, "DDR3: memory already at %u kHz\n", cur);
		return 0;
	}

	/* Matching NVIDIA 390.157 (block 20 -> block 28), never jump straight
	 * from cold mdiv bypass (IDDQ=1) to high DLL-ON frequency: warm MPLL
	 * at the board's low DDR3 clock first, then transition MPLL -> MPLL. */
	if (on_bypass && cur <= 450000 && freq > 450000) {
		u32 lo = ram->ddr3_lo ? ram->ddr3_lo : cur;

		nvkm_info(subdev, "DDR3: cold bypass (%u kHz) -> warming MPLL at %u kHz before %u kHz\n",
			  cur, lo, freq);
		ret = gf100_ram_calc_ddr3_step(ram, lo, true);
		if (ret)
			return ret;
		if (nvkm_boolopt(device->cfgopt, "NvFermiMemStep1Only", false)) {
			nvkm_info(subdev, "DDR3: NvFermiMemStep1Only active, stopping after %u kHz MPLL warm-up\n", lo);
			return 0;
		}
	}

	return gf100_ram_calc_ddr3_step(ram, freq, false);
}

int
gf100_ram_calc(struct nvkm_ram *base, u32 freq)
{
	struct gf100_ram *ram = gf100_ram(base);
	struct gf100_ramfuc *fuc = &ram->fuc;
	struct nvkm_subdev *subdev = &ram->base.fb->subdev;
	struct nvkm_device *device = subdev->device;
	struct nvkm_clk *clk = device->clk;
	struct nvkm_bios *bios = device->bios;
	struct nvbios_ramcfg cfg;
	u8  ver, cnt, len, strap;
	struct {
		u32 data;
		u8  size;
	} rammap, ramcfg, timing;
	int ref, div, out;
	int from, mode;
	int N1, M1, P;
	int ret;

	if (ram->base.type == NVKM_RAM_TYPE_DDR3)
		return gf100_ram_calc_ddr3(ram, freq);

	/* lookup memory config data relevant to the target frequency */
	rammap.data = nvbios_rammapEm(bios, freq / 1000, &ver, &rammap.size,
				      &cnt, &ramcfg.size, &cfg);
	if (!rammap.data || ver != 0x10 || rammap.size < 0x0e) {
		nvkm_error(subdev, "invalid/missing rammap entry\n");
		return -EINVAL;
	}

	/* locate specific data set for the attached memory */
	strap = nvbios_ramcfg_index(subdev);
	if (strap >= cnt) {
		nvkm_error(subdev, "invalid ramcfg strap\n");
		return -EINVAL;
	}

	ramcfg.data = rammap.data + rammap.size + (strap * ramcfg.size);
	if (!ramcfg.data || ver != 0x10 || ramcfg.size < 0x0e) {
		nvkm_error(subdev, "invalid/missing ramcfg entry\n");
		return -EINVAL;
	}

	/* lookup memory timings, if bios says they're present */
	strap = nvbios_rd08(bios, ramcfg.data + 0x01);
	if (strap != 0xff) {
		timing.data = nvbios_timingEe(bios, strap, &ver, &timing.size,
					      &cnt, &len);
		if (!timing.data || ver != 0x10 || timing.size < 0x19) {
			nvkm_error(subdev, "invalid/missing timing entry\n");
			return -EINVAL;
		}
	} else {
		timing.data = 0;
	}

	ret = ram_init(fuc, ram->base.fb);
	if (ret)
		return ret;

	/* determine current mclk configuration */
	from = !!(ram_rd32(fuc, 0x1373f0) & 0x00000002); /*XXX: ok? */

	/* determine target mclk configuration */
	if (!(ram_rd32(fuc, 0x137300) & 0x00000100))
		ref = nvkm_clk_read(clk, nv_clk_src_sppll0);
	else
		ref = nvkm_clk_read(clk, nv_clk_src_sppll1);
	div = max(min((ref * 2) / freq, (u32)65), (u32)2) - 2;
	out = (ref * 2) / (div + 2);
	mode = freq != out;

	ram_mask(fuc, 0x137360, 0x00000002, 0x00000000);

	if ((ram_rd32(fuc, 0x132000) & 0x00000002) || 0 /*XXX*/) {
		ram_nuke(fuc, 0x132000);
		ram_mask(fuc, 0x132000, 0x00000002, 0x00000002);
		ram_mask(fuc, 0x132000, 0x00000002, 0x00000000);
	}

	if (mode == 1) {
		ram_nuke(fuc, 0x10fe20);
		ram_mask(fuc, 0x10fe20, 0x00000002, 0x00000002);
		ram_mask(fuc, 0x10fe20, 0x00000002, 0x00000000);
	}

// 0x00020034 // 0x0000000a
	ram_wr32(fuc, 0x132100, 0x00000001);

	if (mode == 1 && from == 0) {
		/* calculate refpll */
		ret = gt215_pll_calc(subdev, &ram->refpll, ram->mempll.refclk,
				     &N1, NULL, &M1, &P);
		if (ret <= 0) {
			nvkm_error(subdev, "unable to calc refpll\n");
			return ret ? ret : -ERANGE;
		}

		ram_wr32(fuc, 0x10fe20, 0x20010000);
		ram_wr32(fuc, 0x137320, 0x00000003);
		ram_wr32(fuc, 0x137330, 0x81200006);
		ram_wr32(fuc, 0x10fe24, (P << 16) | (N1 << 8) | M1);
		ram_wr32(fuc, 0x10fe20, 0x20010001);
		ram_wait(fuc, 0x137390, 0x00020000, 0x00020000, 64000);

		/* calculate mempll */
		ret = gt215_pll_calc(subdev, &ram->mempll, freq,
				     &N1, NULL, &M1, &P);
		if (ret <= 0) {
			nvkm_error(subdev, "unable to calc refpll\n");
			return ret ? ret : -ERANGE;
		}

		ram_wr32(fuc, 0x10fe20, 0x20010005);
		ram_wr32(fuc, 0x132004, (P << 16) | (N1 << 8) | M1);
		ram_wr32(fuc, 0x132000, 0x18010101);
		ram_wait(fuc, 0x137390, 0x00000002, 0x00000002, 64000);
	} else
	if (mode == 0) {
		ram_wr32(fuc, 0x137300, 0x00000003);
	}

	if (from == 0) {
		ram_nuke(fuc, 0x10fb04);
		ram_mask(fuc, 0x10fb04, 0x0000ffff, 0x00000000);
		ram_nuke(fuc, 0x10fb08);
		ram_mask(fuc, 0x10fb08, 0x0000ffff, 0x00000000);
		ram_wr32(fuc, 0x10f988, 0x2004ff00);
		ram_wr32(fuc, 0x10f98c, 0x003fc040);
		ram_wr32(fuc, 0x10f990, 0x20012001);
		ram_wr32(fuc, 0x10f998, 0x00011a00);
		ram_wr32(fuc, 0x13d8f4, 0x00000000);
	} else {
		ram_wr32(fuc, 0x10f988, 0x20010000);
		ram_wr32(fuc, 0x10f98c, 0x00000000);
		ram_wr32(fuc, 0x10f990, 0x20012001);
		ram_wr32(fuc, 0x10f998, 0x00010a00);
	}

	if (from == 0) {
// 0x00020039 // 0x000000ba
	}

// 0x0002003a // 0x00000002
	ram_wr32(fuc, 0x100b0c, 0x00080012);
// 0x00030014 // 0x00000000 // 0x02b5f070
// 0x00030014 // 0x00010000 // 0x02b5f070
	ram_wr32(fuc, 0x611200, 0x00003300);
// 0x00020034 // 0x0000000a
// 0x00030020 // 0x00000001 // 0x00000000

	ram_mask(fuc, 0x10f200, 0x00000800, 0x00000000);
	ram_wr32(fuc, 0x10f210, 0x00000000);
	ram_nsec(fuc, 1000);
	if (mode == 0)
		gf100_ram_train(fuc, 0x000c1001);
	ram_wr32(fuc, 0x10f310, 0x00000001);
	ram_nsec(fuc, 1000);
	ram_wr32(fuc, 0x10f090, 0x00000061);
	ram_wr32(fuc, 0x10f090, 0xc000007f);
	ram_nsec(fuc, 1000);

	if (from == 0) {
		ram_wr32(fuc, 0x10f824, 0x00007fd4);
	} else {
		ram_wr32(fuc, 0x1373ec, 0x00020404);
	}

	if (mode == 0) {
		ram_mask(fuc, 0x10f808, 0x00080000, 0x00000000);
		ram_mask(fuc, 0x10f200, 0x00008000, 0x00008000);
		ram_wr32(fuc, 0x10f830, 0x41500010);
		ram_mask(fuc, 0x10f830, 0x01000000, 0x00000000);
		ram_mask(fuc, 0x132100, 0x00000100, 0x00000100);
		ram_wr32(fuc, 0x10f050, 0xff000090);
		ram_wr32(fuc, 0x1373ec, 0x00020f0f);
		ram_wr32(fuc, 0x1373f0, 0x00000003);
		ram_wr32(fuc, 0x137310, 0x81201616);
		ram_wr32(fuc, 0x132100, 0x00000001);
// 0x00020039 // 0x000000ba
		ram_wr32(fuc, 0x10f830, 0x00300017);
		ram_wr32(fuc, 0x1373f0, 0x00000001);
		ram_wr32(fuc, 0x10f824, 0x00007e77);
		ram_wr32(fuc, 0x132000, 0x18030001);
		ram_wr32(fuc, 0x10f090, 0x4000007e);
		ram_nsec(fuc, 2000);
		ram_wr32(fuc, 0x10f314, 0x00000001);
		ram_wr32(fuc, 0x10f210, 0x80000000);
		ram_wr32(fuc, 0x10f338, 0x00300220);
		ram_wr32(fuc, 0x10f300, 0x0000011d);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f290, 0x02060505);
		ram_wr32(fuc, 0x10f294, 0x34208288);
		ram_wr32(fuc, 0x10f298, 0x44050411);
		ram_wr32(fuc, 0x10f29c, 0x0000114c);
		ram_wr32(fuc, 0x10f2a0, 0x42e10069);
		ram_wr32(fuc, 0x10f614, 0x40044f77);
		ram_wr32(fuc, 0x10f610, 0x40044f77);
		ram_wr32(fuc, 0x10f344, 0x00600009);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f348, 0x00700008);
		ram_wr32(fuc, 0x61c140, 0x19240000);
		ram_wr32(fuc, 0x10f830, 0x00300017);
		gf100_ram_train(fuc, 0x80021001);
		gf100_ram_train(fuc, 0x80081001);
		ram_wr32(fuc, 0x10f340, 0x00500004);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f830, 0x01300017);
		ram_wr32(fuc, 0x10f830, 0x00300017);
// 0x00030020 // 0x00000000 // 0x00000000
// 0x00020034 // 0x0000000b
		ram_wr32(fuc, 0x100b0c, 0x00080028);
		ram_wr32(fuc, 0x611200, 0x00003330);
	} else {
		ram_wr32(fuc, 0x10f800, 0x00001800);
		ram_wr32(fuc, 0x13d8f4, 0x00000000);
		ram_wr32(fuc, 0x1373ec, 0x00020404);
		ram_wr32(fuc, 0x1373f0, 0x00000003);
		ram_wr32(fuc, 0x10f830, 0x40700010);
		ram_wr32(fuc, 0x10f830, 0x40500010);
		ram_wr32(fuc, 0x13d8f4, 0x00000000);
		ram_wr32(fuc, 0x1373f8, 0x00000000);
		ram_wr32(fuc, 0x132100, 0x00000101);
		ram_wr32(fuc, 0x137310, 0x89201616);
		ram_wr32(fuc, 0x10f050, 0xff000090);
		ram_wr32(fuc, 0x1373ec, 0x00030404);
		ram_wr32(fuc, 0x1373f0, 0x00000002);
	// 0x00020039 // 0x00000011
		ram_wr32(fuc, 0x132100, 0x00000001);
		ram_wr32(fuc, 0x1373f8, 0x00002000);
		ram_nsec(fuc, 2000);
		ram_wr32(fuc, 0x10f808, 0x7aaa0050);
		ram_wr32(fuc, 0x10f830, 0x00500010);
		ram_wr32(fuc, 0x10f200, 0x00ce1000);
		ram_wr32(fuc, 0x10f090, 0x4000007e);
		ram_nsec(fuc, 2000);
		ram_wr32(fuc, 0x10f314, 0x00000001);
		ram_wr32(fuc, 0x10f210, 0x80000000);
		ram_wr32(fuc, 0x10f338, 0x00300200);
		ram_wr32(fuc, 0x10f300, 0x0000084d);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f290, 0x0b343825);
		ram_wr32(fuc, 0x10f294, 0x3483028e);
		ram_wr32(fuc, 0x10f298, 0x440c0600);
		ram_wr32(fuc, 0x10f29c, 0x0000214c);
		ram_wr32(fuc, 0x10f2a0, 0x42e20069);
		ram_wr32(fuc, 0x10f200, 0x00ce0000);
		ram_wr32(fuc, 0x10f614, 0x60044e77);
		ram_wr32(fuc, 0x10f610, 0x60044e77);
		ram_wr32(fuc, 0x10f340, 0x00500000);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f344, 0x00600228);
		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f348, 0x00700000);
		ram_wr32(fuc, 0x13d8f4, 0x00000000);
		ram_wr32(fuc, 0x61c140, 0x09a40000);

		gf100_ram_train(fuc, 0x800e1008);

		ram_nsec(fuc, 1000);
		ram_wr32(fuc, 0x10f800, 0x00001804);
	// 0x00030020 // 0x00000000 // 0x00000000
	// 0x00020034 // 0x0000000b
		ram_wr32(fuc, 0x13d8f4, 0x00000000);
		ram_wr32(fuc, 0x100b0c, 0x00080028);
		ram_wr32(fuc, 0x611200, 0x00003330);
		ram_nsec(fuc, 100000);
		ram_wr32(fuc, 0x10f9b0, 0x05313f41);
		ram_wr32(fuc, 0x10f9b4, 0x00002f50);

		gf100_ram_train(fuc, 0x010c1001);
	}

	ram_mask(fuc, 0x10f200, 0x00000800, 0x00000800);
// 0x00020016 // 0x00000000

	if (mode == 0)
		ram_mask(fuc, 0x132000, 0x00000001, 0x00000000);

	return 0;
}

int
gf100_ram_prog(struct nvkm_ram *base)
{
	struct gf100_ram *ram = gf100_ram(base);
	struct nvkm_device *device = ram->base.fb->subdev.device;

	if (ram->base.type == NVKM_RAM_TYPE_DDR3) {
		/* Custom Falcon executor already ran synchronously inside
		 * calc (fuc never inited, fb NULL); nothing left to do. */
		return 0;
	}

	if (ram->fuc.base.direct_exec) {
		/* Direct MMIO mode: registers were written during _calc().
		 * ram_exec() just releases state (and IRQs on error paths). */
		ram_exec(&ram->fuc, false);
		nvkm_debug(&ram->base.fb->subdev,
			   "direct MMIO memory reclock completed\n");
		return 0;
	}

	ram_exec(&ram->fuc, nvkm_boolopt(device->cfgopt, "NvMemExec", true));
	return 0;
}

void
gf100_ram_tidy(struct nvkm_ram *base)
{
	struct gf100_ram *ram = gf100_ram(base);
	ram_exec(&ram->fuc, false);
}

int
gf100_ram_init(struct nvkm_ram *base)
{
	static const u8  train0[] = {
		0x00, 0xff, 0x55, 0xaa, 0x33, 0xcc,
		0x00, 0xff, 0xff, 0x00, 0xff, 0x00,
	};
	static const u32 train1[] = {
		0x00000000, 0xffffffff,
		0x55555555, 0xaaaaaaaa,
		0x33333333, 0xcccccccc,
		0xf0f0f0f0, 0x0f0f0f0f,
		0x00ff00ff, 0xff00ff00,
		0x0000ffff, 0xffff0000,
	};
	struct gf100_ram *ram = gf100_ram(base);
	struct nvkm_device *device = ram->base.fb->subdev.device;
	struct nvkm_bios *bios = device->bios;
	struct nvbios_perfE perfE;
	u8 ver, hdr, cnt, size;
	u32 data;
	int i = 0, idx;
	u32 mems[8];
	int nmems = 0;

	/* Reset resident executor state across subdev reinit/resume */
	fexec_resident_running = false;

	/* Class A: discover the board's own DDR3 clock pair from the VBIOS
	 * performance table (min + max memory clock). Boards like the GF119M
	 * 410M report 405/800 here instead of our GF106M 324/900. */
	if (ram->base.type == NVKM_RAM_TYPE_DDR3) {
		do {
			u32 mem;

			data = nvbios_perfEp(bios, i++, &ver, &hdr, &cnt,
					     &size, &perfE);
			if (!data || ver < 0x25 || ver > 0x40)
				break;
			mem = perfE.memory;
			if (ver == 0x40) {
				/* perf v0x40 keeps clocks in sub-entries; memory
				 * is domain 0x05 (gf100 clk domain index of
				 * nv_clk_src_mem).  Skip the unused 0xff entries. */
				struct nvbios_perfS perfS;
				u8 sver = ver, shdr = hdr;

				if (perfE.pstate == 0xff)
					continue;
				if (!nvbios_perfSp(bios, data, 0x05, &sver, &shdr,
						   cnt, size, &perfS) || sver != 0x40)
					continue;
				mem = perfS.v40.freq;
			} else if (size < 2) {
				break;
			}
			if (!mem)
				continue;
			for (idx = 0; idx < nmems; idx++) {
				if (mems[idx] == mem)
					break;
			}
			if (idx == nmems && nmems < 8)
				mems[nmems++] = mem;
		} while (data);
		if (nmems >= 2) {
			u32 lo = mems[0], hi = mems[0];
			for (idx = 1; idx < nmems; idx++) {
				if (mems[idx] < lo)
					lo = mems[idx];
				if (mems[idx] > hi)
					hi = mems[idx];
			}
			/* Ignore the 135 MHz boot-request alias some VBIOS
			 * list for the idle state; the driver maps it to lo. */
			if (lo <= 135000 && nmems >= 2) {
				lo = mems[0] == lo ? mems[1] : mems[0];
				for (idx = 0; idx < nmems; idx++) {
					if (mems[idx] > 135000 && mems[idx] < lo)
						lo = mems[idx];
				}
			}
			if (lo < hi) {
				ram->ddr3_lo = lo;
				ram->ddr3_hi = hi;
				nvkm_info(&ram->base.fb->subdev,
					  "DDR3: board memory pair %u/%u kHz from VBIOS (%d states)\n",
					  lo, hi, nmems);
			}
		}
		if (!ram->ddr3_lo) {
			nvkm_debug(&ram->base.fb->subdev,
				   "DDR3: VBIOS pair undiscovered, using GF106M 324/900 fallback\n");
		}
	}

	switch (ram->base.type) {
	case NVKM_RAM_TYPE_GDDR5:
		break;
	default:
		return 0;
	}

	/* prepare for ddr link training, and load training patterns */
	for (i = 0; i < 0x30; i++) {
		nvkm_wr32(device, 0x10f968, 0x00000000 | (i << 8));
		nvkm_wr32(device, 0x10f96c, 0x00000000 | (i << 8));
		nvkm_wr32(device, 0x10f920, 0x00000100 | train0[i % 12]);
		nvkm_wr32(device, 0x10f924, 0x00000100 | train0[i % 12]);
		nvkm_wr32(device, 0x10f918,              train1[i % 12]);
		nvkm_wr32(device, 0x10f91c,              train1[i % 12]);
		nvkm_wr32(device, 0x10f920, 0x00000000 | train0[i % 12]);
		nvkm_wr32(device, 0x10f924, 0x00000000 | train0[i % 12]);
		nvkm_wr32(device, 0x10f918,              train1[i % 12]);
		nvkm_wr32(device, 0x10f91c,              train1[i % 12]);
	}

	return 0;
}

u32
gf100_ram_probe_fbpa_amount(struct nvkm_device *device, int fbpa)
{
	return nvkm_rd32(device, 0x11020c + (fbpa * 0x1000));
}

u32
gf100_ram_probe_fbp_amount(const struct nvkm_ram_func *func, u32 fbpao,
			   struct nvkm_device *device, int fbp, int *pltcs)
{
	if (!(fbpao & BIT(fbp))) {
		*pltcs = 1;
		return func->probe_fbpa_amount(device, fbp);
	}
	return 0;
}

u32
gf100_ram_probe_fbp(const struct nvkm_ram_func *func,
		    struct nvkm_device *device, int fbp, int *pltcs)
{
	u32 fbpao = nvkm_rd32(device, 0x022554);
	return func->probe_fbp_amount(func, fbpao, device, fbp, pltcs);
}

int
gf100_ram_ctor(const struct nvkm_ram_func *func, struct nvkm_fb *fb,
	       struct nvkm_ram *ram)
{
	struct nvkm_subdev *subdev = &fb->subdev;
	struct nvkm_device *device = subdev->device;
	struct nvkm_bios *bios = device->bios;
	const u32 rsvd_head = ( 256 * 1024); /* vga memory */
	const u32 rsvd_tail = (1024 * 1024); /* vbios etc */
	enum nvkm_ram_type type = nvkm_fb_bios_memtype(bios);
	u32 fbps = nvkm_rd32(device, 0x022438);
	u64 total = 0, lcomm = ~0, lower, ubase, usize;
	int ret, fbp, ltcs, ltcn = 0;

	nvkm_debug(subdev, "%d FBP(s)\n", fbps);
	for (fbp = 0; fbp < fbps; fbp++) {
		u32 size = func->probe_fbp(func, device, fbp, &ltcs);
		if (size) {
			nvkm_debug(subdev, "FBP %d: %4d MiB, %d LTC(s)\n",
				   fbp, size, ltcs);
			lcomm  = min(lcomm, (u64)(size / ltcs) << 20);
			total += (u64) size << 20;
			ltcn  += ltcs;
		} else {
			nvkm_debug(subdev, "FBP %d: disabled\n", fbp);
		}
	}

	lower = lcomm * ltcn;
	ubase = lcomm + func->upper;
	usize = total - lower;

	nvkm_debug(subdev, "Lower: %4lld MiB @ %010llx\n", lower >> 20, 0ULL);
	nvkm_debug(subdev, "Upper: %4lld MiB @ %010llx\n", usize >> 20, ubase);
	nvkm_debug(subdev, "Total: %4lld MiB\n", total >> 20);

	ret = nvkm_ram_ctor(func, fb, type, total, ram);
	if (ret)
		return ret;

	nvkm_mm_fini(&ram->vram);

	/* Some GPUs are in what's known as a "mixed memory" configuration.
	 *
	 * This is either where some FBPs have more memory than the others,
	 * or where LTCs have been disabled on a FBP.
	 */
	if (lower != total) {
		/* The common memory amount is addressed normally. */
		ret = nvkm_mm_init(&ram->vram, NVKM_RAM_MM_NORMAL,
				   rsvd_head >> NVKM_RAM_MM_SHIFT,
				   (lower - rsvd_head) >> NVKM_RAM_MM_SHIFT, 1);
		if (ret)
			return ret;

		/* And the rest is much higher in the physical address
		 * space, and may not be usable for certain operations.
		 */
		ret = nvkm_mm_init(&ram->vram, NVKM_RAM_MM_MIXED,
				   ubase >> NVKM_RAM_MM_SHIFT,
				   (usize - rsvd_tail) >> NVKM_RAM_MM_SHIFT, 1);
		if (ret)
			return ret;
	} else {
		/* GPUs without mixed-memory are a lot nicer... */
		ret = nvkm_mm_init(&ram->vram, NVKM_RAM_MM_NORMAL,
				   rsvd_head >> NVKM_RAM_MM_SHIFT,
				   (total - rsvd_head - rsvd_tail) >>
				   NVKM_RAM_MM_SHIFT, 1);
		if (ret)
			return ret;
	}

	return 0;
}

int
gf100_ram_new_(const struct nvkm_ram_func *func,
	       struct nvkm_fb *fb, struct nvkm_ram **pram)
{
	struct nvkm_subdev *subdev = &fb->subdev;
	struct nvkm_bios *bios = subdev->device->bios;
	struct gf100_ram *ram;
	int ret;

	if (!(ram = kzalloc(sizeof(*ram), GFP_KERNEL)))
		return -ENOMEM;
	*pram = &ram->base;

	ret = gf100_ram_ctor(func, fb, &ram->base);
	if (ret)
		return ret;

	ret = nvbios_pll_parse(bios, 0x0c, &ram->refpll);
	if (ret) {
		nvkm_error(subdev, "mclk refpll data not found\n");
		return ret;
	}

	ret = nvbios_pll_parse(bios, 0x04, &ram->mempll);
	if (ret) {
		nvkm_error(subdev, "mclk pll data not found\n");
		return ret;
	}

	ram->fuc.r_0x10fe20 = ramfuc_reg(0x10fe20);
	ram->fuc.r_0x10fe24 = ramfuc_reg(0x10fe24);
	ram->fuc.r_0x137320 = ramfuc_reg(0x137320);
	ram->fuc.r_0x137330 = ramfuc_reg(0x137330);

	ram->fuc.r_0x132000 = ramfuc_reg(0x132000);
	ram->fuc.r_0x132004 = ramfuc_reg(0x132004);
	ram->fuc.r_0x132100 = ramfuc_reg(0x132100);

	ram->fuc.r_0x137390 = ramfuc_reg(0x137390);

	ram->fuc.r_0x10f290 = ramfuc_reg(0x10f290);
	ram->fuc.r_0x10f294 = ramfuc_reg(0x10f294);
	ram->fuc.r_0x10f298 = ramfuc_reg(0x10f298);
	ram->fuc.r_0x10f29c = ramfuc_reg(0x10f29c);
	ram->fuc.r_0x10f2a0 = ramfuc_reg(0x10f2a0);

	ram->fuc.r_0x10f300 = ramfuc_reg(0x10f300);
	ram->fuc.r_0x10f338 = ramfuc_reg(0x10f338);
	ram->fuc.r_0x10f340 = ramfuc_reg(0x10f340);
	ram->fuc.r_0x10f344 = ramfuc_reg(0x10f344);
	ram->fuc.r_0x10f348 = ramfuc_reg(0x10f348);

	ram->fuc.r_0x10f910 = ramfuc_reg(0x10f910);
	ram->fuc.r_0x10f914 = ramfuc_reg(0x10f914);

	ram->fuc.r_0x100b0c = ramfuc_reg(0x100b0c);
	ram->fuc.r_0x10f050 = ramfuc_reg(0x10f050);
	ram->fuc.r_0x10f090 = ramfuc_reg(0x10f090);
	ram->fuc.r_0x10f200 = ramfuc_reg(0x10f200);
	ram->fuc.r_0x10f210 = ramfuc_reg(0x10f210);
	ram->fuc.r_0x10f310 = ramfuc_reg(0x10f310);
	ram->fuc.r_0x10f314 = ramfuc_reg(0x10f314);
	ram->fuc.r_0x10f610 = ramfuc_reg(0x10f610);
	ram->fuc.r_0x10f614 = ramfuc_reg(0x10f614);
	ram->fuc.r_0x10f800 = ramfuc_reg(0x10f800);
	ram->fuc.r_0x10f808 = ramfuc_reg(0x10f808);
	ram->fuc.r_0x10f824 = ramfuc_reg(0x10f824);
	ram->fuc.r_0x10f830 = ramfuc_reg(0x10f830);
	ram->fuc.r_0x10f988 = ramfuc_reg(0x10f988);
	ram->fuc.r_0x10f98c = ramfuc_reg(0x10f98c);
	ram->fuc.r_0x10f990 = ramfuc_reg(0x10f990);
	ram->fuc.r_0x10f998 = ramfuc_reg(0x10f998);
	ram->fuc.r_0x10f9b0 = ramfuc_reg(0x10f9b0);
	ram->fuc.r_0x10f9b4 = ramfuc_reg(0x10f9b4);
	ram->fuc.r_0x10fb04 = ramfuc_reg(0x10fb04);
	ram->fuc.r_0x10fb08 = ramfuc_reg(0x10fb08);
	ram->fuc.r_0x137310 = ramfuc_reg(0x137300);
	ram->fuc.r_0x137310 = ramfuc_reg(0x137310);
	ram->fuc.r_0x137360 = ramfuc_reg(0x137360);
	ram->fuc.r_0x1373ec = ramfuc_reg(0x1373ec);
	ram->fuc.r_0x1373f0 = ramfuc_reg(0x1373f0);
	ram->fuc.r_0x1373f8 = ramfuc_reg(0x1373f8);

	ram->fuc.r_0x61c140 = ramfuc_reg(0x61c140);
	ram->fuc.r_0x611200 = ramfuc_reg(0x611200);

	ram->fuc.r_0x13d8f4 = ramfuc_reg(0x13d8f4);

	/* On Fermi (NV_C0) DDR3 boards the reclock script runs on the
	 * custom Falcon executor (see gf100_ram_calc_ddr3 / §8.1), never
	 * through host direct MMIO (FB_PAUSE faults from the host, engines
	 * stay live: hard hangs) nor PMU MEMX (firmware never answers).
	 * direct_exec is therefore never enabled here anymore.
	 */

	return 0;
}

static const struct nvkm_ram_func
gf100_ram = {
	.upper = 0x0200000000ULL,
	.probe_fbp = gf100_ram_probe_fbp,
	.probe_fbp_amount = gf100_ram_probe_fbp_amount,
	.probe_fbpa_amount = gf100_ram_probe_fbpa_amount,
	.init = gf100_ram_init,
	.calc = gf100_ram_calc,
	.prog = gf100_ram_prog,
	.tidy = gf100_ram_tidy,
};

int
gf100_ram_new(struct nvkm_fb *fb, struct nvkm_ram **pram)
{
	return gf100_ram_new_(&gf100_ram, fb, pram);
}
