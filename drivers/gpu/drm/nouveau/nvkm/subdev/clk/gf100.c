/*
 * Copyright 2012 Red Hat Inc.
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
#define gf100_clk(p) container_of((p), struct gf100_clk, base)
#include "priv.h"
#include "pll.h"

#include <core/pci.h>
#include <engine/disp.h>
#include <subdev/bios.h>
#include <subdev/bios/perf.h>
#include <subdev/bios/pll.h>
#include <subdev/timer.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/math64.h>

struct gf100_clk_info {
	u32 freq;
	u32 ssel;
	u32 mdiv;
	u32 dsrc;
	u32 ddiv;
	u32 coef;
};

struct gf100_clk {
	struct nvkm_clk base;
	struct gf100_clk_info eng[16];
	u32 fs_boot[2][3];
	bool boot_saved;
	bool ltc_unused;
	bool hub01_alt_on;
	bool hub01_alt_bad;
	u32 hub01_alt_want;
	u32 hub01_alt_src0;
	u32 hub01_alt_post0;
	u32 mux_stuck;
	u32 disp_khz;
};

static u32 read_div(struct gf100_clk *, int, u32, u32);
static u32 read_clk(struct gf100_clk *, int);

static void
gf100_clk_snapshot_boot(struct gf100_clk *clk)
{
	struct nvkm_device *device = clk->base.subdev.device;
	int i;

	if (clk->boot_saved)
		return;
	clk->boot_saved = true;

	for (i = 0; i < 2; i++) {
		clk->fs_boot[i][0] = nvkm_rd32(device, 0x020160 + i * 4);
		clk->fs_boot[i][1] = nvkm_rd32(device, 0x020180 + i * 4);
		clk->fs_boot[i][2] = nvkm_rd32(device, 0x0201a0 + i * 4);
	}

	/* Nodes left on the crystal by VBIOS (e.g. LTC2CLK on GF119) stay untouched. */
	if (!(nvkm_rd32(device, 0x137100) & 0x00000002) &&
	    read_clk(clk, 0x01) == device->crystal)
		clk->ltc_unused = true;
}

static u32
read_vco(struct gf100_clk *clk, u32 dsrc)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 ssrc = nvkm_rd32(device, dsrc);
	if (!(ssrc & 0x00000100))
		return nvkm_clk_read(&clk->base, nv_clk_src_sppll0);
	return nvkm_clk_read(&clk->base, nv_clk_src_sppll1);
}

static u32
read_pll(struct gf100_clk *clk, u32 pll)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 ctrl = nvkm_rd32(device, pll + 0x00);
	u32 coef = nvkm_rd32(device, pll + 0x04);
	u32 P = (coef & 0x003f0000) >> 16;
	u32 N = (coef & 0x0000ff00) >> 8;
	u32 M = (coef & 0x000000ff) >> 0;
	u32 sclk;

	if (!(ctrl & 0x00000001))
		return 0;

	switch (pll) {
	case 0x00e800:
	case 0x00e820:
		sclk = device->crystal;
		P = 1;
		break;
	case 0x132000:
		/* GF108 (0xc1) has no 0x132020 refpll (PRIVRING fault on read):
		 * the MPLL reference is the 0x137320/0x137330 divider.  On
		 * big-Fermi boards using 0x10fe20 REFPLL, 0x132020 reads 0;
		 * fall back to VBIOS PLL 0x04 refclk (same ref used by
		 * gt215_pll_calc in ramgf100.c). */
		if (device->chipset == 0xc1)
			sclk = nvkm_clk_read(&clk->base, nv_clk_src_mpllsrcref);
		else
			sclk = nvkm_clk_read(&clk->base, nv_clk_src_mpllsrc);
		if (!sclk) {
			struct nvbios_pll info;
			if (!nvbios_pll_parse(device->bios, 0x04, &info))
				sclk = info.refclk;
		}
		break;
	case 0x132020:
		sclk = nvkm_clk_read(&clk->base, nv_clk_src_mpllsrcref);
		break;
	case 0x137000:
	case 0x137020:
	case 0x137040:
	case 0x1370e0:
		sclk = read_div(clk, (pll & 0xff) / 0x20, 0x137120, 0x137140);
		break;
	default:
		return 0;
	}

	if (!M || !P)
		return 0;

	return sclk * N / M / P;
}

static u32
read_div(struct gf100_clk *clk, int doff, u32 dsrc, u32 dctl)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 ssrc = nvkm_rd32(device, dsrc + (doff * 4));
	u32 sclk, sctl, sdiv = 2;

	switch (ssrc & 0x00000003) {
	case 0:
		if ((ssrc & 0x00030000) != 0x00030000)
			return device->crystal;
		return 108000;
	case 2:
		if (dsrc == 0x137160 && doff == 8 && ((ssrc >> 24) & 7) == 7) {
			sclk = read_pll(clk, 0x137040);
			if (sclk)
				return sclk;
		}
		return 100000;
	case 3:
		sclk = read_vco(clk, dsrc + (doff * 4));

		/* Include doff 7 (0x1370e0 SYS2CLK PLL ref) divider when reading 0x137120/140. */
		if (doff <= 2 || (dsrc == 0x137120 && doff == 7)) {
			sctl = nvkm_rd32(device, dctl + (doff * 4));

			if (sctl & 0x80000000) {
				if (ssrc & 0x100)
					sctl >>= 8;

				sdiv = (sctl & 0x3f) + 2;
			}
		}

		return (sclk * 2) / sdiv;
	default:
		return 0;
	}
}

static u32
read_clk(struct gf100_clk *clk, int idx)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 sctl = nvkm_rd32(device, 0x137250 + (idx * 4));
	u32 ssel = nvkm_rd32(device, 0x137100);
	u32 sclk, sdiv;

	if (ssel & (1 << idx)) {
		if (idx < 7)
			sclk = read_pll(clk, 0x137000 + (idx * 0x20));
		else
			sclk = read_pll(clk, 0x1370e0);
		sdiv = ((sctl & 0x00003f00) >> 8) + 2;
	} else {
		sclk = read_div(clk, idx, 0x137160, 0x1371d0);
		sdiv = ((sctl & 0x0000003f) >> 0) + 2;
	}

	if (sctl & 0x80000000)
		return (sclk * 2) / sdiv;

	return sclk;
}

static int
gf100_clk_read(struct nvkm_clk *base, enum nv_clk_src src)
{
	struct gf100_clk *clk = gf100_clk(base);
	struct nvkm_subdev *subdev = &clk->base.subdev;
	struct nvkm_device *device = subdev->device;

	if (!clk->boot_saved)
		gf100_clk_snapshot_boot(clk);

	switch (src) {
	case nv_clk_src_crystal:
		return device->crystal;
	case nv_clk_src_href:
		return 100000;
	case nv_clk_src_sppll0:
		return read_pll(clk, 0x00e800);
	case nv_clk_src_sppll1:
		return read_pll(clk, 0x00e820);

	case nv_clk_src_mpllsrcref:
		return read_div(clk, 0, 0x137320, 0x137330);
	case nv_clk_src_mpllsrc:
		if (device->chipset == 0xc1)	/* 0x132020/0x132024 absent on GF108 */
			return 0;
		return read_pll(clk, 0x132020);
	case nv_clk_src_mpll:
		return read_pll(clk, 0x132000);
	case nv_clk_src_mdiv:
		return read_div(clk, 0, 0x137300, 0x137310);
	case nv_clk_src_mem: {
		u32 f = 0;
		if (!(nvkm_rd32(device, 0x137360) & 0x00000001) ||
		    (nvkm_rd32(device, 0x1373f0) & 0x00000002))
			f = nvkm_clk_read(&clk->base, nv_clk_src_mpll);
		if (!f)
			f = nvkm_clk_read(&clk->base, nv_clk_src_mdiv);
		return f;
	}

	case nv_clk_src_gpc:
		return read_clk(clk, 0x00);
	case nv_clk_src_shader:
		return read_clk(clk, 0x00);
	case nv_clk_src_rop:
		return read_clk(clk, 0x01);
	case nv_clk_src_hubk07:
		return read_clk(clk, 0x02);
	case nv_clk_src_hubk06:
		return read_clk(clk, 0x07);
	case nv_clk_src_hubk01:
		return read_clk(clk, 0x08);
	case nv_clk_src_copy:
		return read_clk(clk, 0x09);
	case nv_clk_src_pmu:
		return read_clk(clk, 0x0c);
	case nv_clk_src_vdec:
		return read_clk(clk, 0x0e);
	case nv_clk_src_dom6: {
		u32 v = nvkm_rd32(device, 0x00e9e0);
		if (!(v & 0x80000000))
			return 0;
		return nvkm_clk_read(&clk->base, nv_clk_src_sppll0) * 2 /
		       ((v & 0x3f) + 2);
	}
	default:
		nvkm_error(subdev, "invalid clock source %d\n", src);
		return -EINVAL;
	}
}

static u32
calc_div(struct gf100_clk *clk, int idx, u32 ref, u32 freq, u32 *ddiv)
{
	u32 div = min((ref * 2) / freq, (u32)65);
	if (div < 2)
		div = 2;

	*ddiv = div - 2;
	return (ref * 2) / div;
}

static u32
calc_src(struct gf100_clk *clk, int idx, u32 freq, u32 *dsrc, u32 *ddiv)
{
	u32 sclk;

	/* use one of the fixed frequencies if possible */
	*ddiv = 0x00000000;
	switch (freq) {
	case  27000:
	case 108000:
		*dsrc = 0x00000000;
		if (freq == 108000)
			*dsrc |= 0x00030000;
		return freq;
	case 100000:
		*dsrc = 0x00000002;
		return freq;
	default:
		*dsrc = 0x00000003;
		break;
	}

	/* otherwise, calculate the closest divider */
	sclk = read_vco(clk, 0x137160 + (idx * 4));
	if (idx < 7)
		sclk = calc_div(clk, idx, sclk, freq, ddiv);
	return sclk;
}

static bool
gf100_clk_hit(u32 want, u32 got)
{
	return got && got + want / 50 >= want && got <= want + want / 50;
}

static bool
gf100_in_window(u32 want, u32 got)
{
	int diff = (int)want - (int)got;

	return diff >= -2000 && diff < 3000;
}

static u32
gf100_clk_ceil2(u32 ref, u32 freq, u32 *ddiv, u32 clk0)
{
	if (!ref || clk0 <= freq + freq / 50)
		return clk0;

	while (*ddiv < 63 && (ref * 2) / (*ddiv + 2) > freq + freq / 50)
		(*ddiv)++;
	return (ref * 2) / (*ddiv + 2);
}

static struct nvkm_pstate *
gf100_cstate_pstate(struct gf100_clk *clk, struct nvkm_cstate *cstate)
{
	struct nvkm_pstate *pstate;

	list_for_each_entry(pstate, &clk->base.states, head) {
		struct nvkm_cstate *cs;

		if (&pstate->base == cstate)
			return pstate;
		list_for_each_entry(cs, &pstate->list, head) {
			if (cs == cstate)
				return pstate;
		}
	}
	return NULL;
}

static int
gf100_perf_flag(struct gf100_clk *clk, u8 level, int dom)
{
	struct nvkm_bios *bios = clk->base.subdev.device->bios;
	const struct nvkm_domain *d;
	struct nvbios_perfE perfE;
	u8 ver, hdr, cnt, len, sver, shdr;
	u32 data, sdata;
	int i = 0;

	for (d = clk->base.domains; d->name != nv_clk_src_max; d++) {
		if (d->name == dom)
			break;
	}
	if (d->name == nv_clk_src_max || d->bios == 0xff)
		return -1;

	while ((data = nvbios_perfEp(bios, i++, &ver, &hdr, &cnt, &len, &perfE))) {
		if (perfE.pstate != level)
			continue;
		sver = ver;
		shdr = hdr;
		sdata = nvbios_perfSe(bios, data, d->bios, &sver, &shdr, cnt, len);
		if (ver != 0x40 || !sdata)
			return -1;
		return nvbios_rd16(bios, sdata) >> 14;
	}
	return -1;
}

static u32
gf100_gpc_base(struct gf100_clk *clk, int dom, u32 vco)
{
	struct nvkm_pstate *pstate;
	u32 base = 0, div;

	list_for_each_entry(pstate, &clk->base.states, head) {
		u32 f = pstate->base.domain[dom];
		int flag;

		if (!f || f > vco || f <= base)
			continue;
		flag = gf100_perf_flag(clk, pstate->pstate, dom);
		if (flag == 2 ||
		    (flag == 0 && gf100_in_window(f, calc_div(clk, 0, vco, f, &div))))
			base = f;
	}
	return base;
}

static int
gf100_pll_calc_maxm(struct nvbios_pll *info, u32 freq, int *pN, int *pM, int *pP)
{
	u32 best_err = ~0U, err;
	int M, lM, hM, N, P;

	P = info->vco1.max_freq / freq;
	if (P > info->max_p)
		P = info->max_p;
	if (P < info->min_p)
		P = info->min_p;

	lM = (info->refclk + info->vco1.max_inputfreq) / info->vco1.max_inputfreq;
	lM = max(lM, (int)info->vco1.min_m);
	hM = (info->refclk + info->vco1.min_inputfreq) / info->vco1.min_inputfreq;
	hM = min(hM, (int)info->vco1.max_m);
	lM = min(lM, hM);

	for (M = lM; M <= hM; M++) {
		u32 tmp = freq * P * M;

		N = tmp / info->refclk;
		if (tmp % info->refclk >= info->refclk / 2)
			N++;
		if (N < info->vco1.min_n)
			continue;
		if (N > info->vco1.max_n)
			break;

		err = abs((int)freq - (int)(info->refclk * N / M / P));
		if (err <= best_err) {
			best_err = err;
			*pN = N;
			*pM = M;
		}
	}

	if (best_err == ~0U)
		return -EINVAL;
	*pP = P;
	return info->refclk * *pN / *pM / P;
}

static u32
calc_pll(struct gf100_clk *clk, int idx, u32 freq, u32 *coef)
{
	struct nvkm_subdev *subdev = &clk->base.subdev;
	struct nvkm_bios *bios = subdev->device->bios;
	struct nvbios_pll limits;
	int N, M, P, ret;

	ret = nvbios_pll_parse(bios, 0x137000 + (idx * 0x20), &limits);
	if (ret)
		return 0;

	limits.refclk = read_div(clk, idx, 0x137120, 0x137140);
	if (!limits.refclk)
		return 0;

	if (idx == 0)
		ret = gf100_pll_calc_maxm(&limits, freq, &N, &M, &P);
	else
		ret = gt215_pll_calc(subdev, &limits, freq, &N, NULL, &M, &P);
	if (ret <= 0)
		return 0;

	*coef = (P << 16) | (N << 8) | M;
	return ret;
}

static bool
gf100_hub06_pll(struct gf100_clk *clk, struct nvkm_cstate *cstate, int level)
{
	int flag = (level >= 0) ? gf100_perf_flag(clk, level, nv_clk_src_hubk06) : -1;
	u32 f = cstate->domain[nv_clk_src_hubk06], div;

	if (flag == 1)
		return true;
	if (flag == 0 && f)
		return !gf100_in_window(f, calc_div(clk, 7,
					read_vco(clk, 0x137160 + (7 * 4)), f, &div));
	return false;
}

static int
calc_clk(struct gf100_clk *clk, struct nvkm_cstate *cstate, int idx, int dom,
	 int level)
{
	struct gf100_clk_info *info = &clk->eng[idx];
	u32 freq = cstate->domain[dom];
	u32 src0 = 0, div0 = 0, div1D = 0, div1P = 0;
	u32 clk0 = 0, clk1 = 0, coef = 0, pre = 0, base = 0;
	int flag = (level >= 0) ? gf100_perf_flag(clk, level, dom) : -1;
	bool can_pll, use_pll;

	memset(info, 0, sizeof(*info));
	if (!freq)
		return 0;

	if (idx == 0x00) {
		u32 vco = read_vco(clk, 0x137160);
		if (vco)
			base = gf100_gpc_base(clk, dom, vco);
		if (base) {
			src0 = 0x00000003;
			pre = calc_div(clk, idx, vco, base, &div0);
			clk0 = calc_div(clk, idx, pre, freq, &div1D);
			if (!gf100_in_window(freq, clk0)) {
				base = 0;
				div0 = div1D = 0;
			}
		}
	}
	if (!base) {
		pre = calc_src(clk, idx, freq, &src0, &div0);
		clk0 = calc_div(clk, idx, pre, freq, &div1D);
	}
	clk0 = gf100_clk_ceil2(pre, freq, &div1D, clk0);

	can_pll = (idx <= 0x02) || (idx == 0x07) ||
		  (idx == 0x08 && (flag < 0 || gf100_hub06_pll(clk, cstate, level)));
	if (can_pll && (flag >= 0 || clk0 != freq) && (0x00004387 & (1 << idx))) {
		u32 ref = 0;

		if (idx <= 7) {
			ref = calc_pll(clk, idx, freq, &coef);
		} else {
			ref = clk->eng[0x07].freq ?
			      clk->eng[0x07].freq :
			      cstate->domain[nv_clk_src_hubk06];
		}
		if (ref) {
			clk1 = calc_div(clk, idx, ref, freq, &div1P);
			clk1 = gf100_clk_ceil2(ref, freq, &div1P, clk1);
		}
	}

	if (flag >= 0) {
		u32 got;

		switch (flag) {
		case 1:
			use_pll = clk1 != 0;
			break;
		case 2:
			use_pll = false;
			break;
		default:
			use_pll = clk1 && !gf100_in_window(freq, clk0);
			break;
		}

		got = use_pll ? clk1 : clk0;
		if (!gf100_clk_hit(freq, got)) {
			if (use_pll && gf100_clk_hit(freq, clk0))
				use_pll = false;
			else if (!use_pll && gf100_clk_hit(freq, clk1))
				use_pll = true;
		}
		if (!gf100_clk_hit(freq, use_pll ? clk1 : clk0) &&
		    idx == 0x08 && !clk->hub01_alt_bad && clk->eng[2].ssel &&
		    gf100_clk_hit(freq, cstate->domain[nv_clk_src_hubk07])) {
			clk->hub01_alt_want = freq;
			use_pll = false;
		}
	} else {
		use_pll = clk1 && abs((int)freq - (int)clk1) < abs((int)freq - (int)clk0);
	}

	if (use_pll) {
		info->mdiv = div1P ? (0x80000000 | (div1P << 8)) : 0;
		info->coef = coef;
		info->ssel = (1 << idx);
		info->freq = clk1;
	} else {
		info->dsrc = src0;
		if (div0) {
			info->ddiv |= 0x80000000;
			info->ddiv |= div0 << 8;
			info->ddiv |= div0;
		}
		if (div1D) {
			info->mdiv |= 0x80000000;
			info->mdiv |= div1D;
		}
		info->ssel = info->coef = 0;
		info->freq = clk0;
	}

	return 0;
}

static int
gf100_clk_calc(struct nvkm_clk *base, struct nvkm_cstate *cstate)
{
	struct gf100_clk *clk = gf100_clk(base);
	struct nvkm_pstate *pstate = gf100_cstate_pstate(clk, cstate);
	int level = pstate ? pstate->pstate : -1;
	int ret;

	if (!clk->boot_saved)
		gf100_clk_snapshot_boot(clk);
	clk->hub01_alt_want = 0;
	clk->disp_khz = cstate->domain[nv_clk_src_dom6];

	/* NOTE: nv_clk_src_pmu (domain 0x0c) is intentionally excluded from
	 * runtime clock recalculation. Reclocking the PDAEMON Falcon clock
	 * while its resident microcode is actively executing causes an
	 * asynchronous clock glitch on the Falcon pipeline, triggering an
	 * instruction fetch abort / STOPPED fault that breaks bidirectional
	 * memory reclocking fast-path handshakes.
	 */
	if ((ret = calc_clk(clk, cstate, 0x00, nv_clk_src_gpc, level)) ||
	    (!clk->ltc_unused &&
	     (ret = calc_clk(clk, cstate, 0x01, nv_clk_src_rop, level))) ||
	    (ret = calc_clk(clk, cstate, 0x02, nv_clk_src_hubk07, level)) ||
	    (ret = calc_clk(clk, cstate, 0x07, nv_clk_src_hubk06, level)) ||
	    (ret = calc_clk(clk, cstate, 0x08, nv_clk_src_hubk01, level)) ||
	    (ret = calc_clk(clk, cstate, 0x09, nv_clk_src_copy, level)) ||
	    (ret = calc_clk(clk, cstate, 0x0e, nv_clk_src_vdec, level)))
		return ret;

	return 0;
}

struct gf100_therm_save {
	bool on;
	u8 idx;
	u32 ctrl1;
	u32 f2;
	u32 f3;
	u32 f4;
};

static u32
gf100_therm_code(struct nvkm_device *device, bool gpc)
{
	switch (device->chipset) {
	case 0xc0:
		return 0xe;
	case 0xc1:
		return gpc ? 0xe : 0x2;
	case 0xc3:
	case 0xc4:
	case 0xd7:
	case 0xd9:
		return 0x2;
	case 0xc8:
		if (!gpc)
			return 0x2;
		return (device->pci && device->pci->pdev &&
			(device->pci->pdev->device == 0x1080 ||
			 device->pci->pdev->device == 0x1081)) ? 0x2 : 0xa;
	default:
		return gpc ? 0xa : 0x2;
	}
}

static u32
gf100_therm_wait_ns(struct nvkm_device *device, u32 code, bool gpc)
{
	u32 b1 = (nvkm_rd32(device, 0x020130) >> 8) & 0xf;
	u32 bit7 = (nvkm_rd32(device, 0x020144) & 0x80) ? 1 : 0;
	u32 t10 = (u32)(((1ULL << (b1 + 6)) * 1000) / 27);
	u32 s = (code + 2) / 2;
	u32 t11 = gpc ? 1000 * (1 + bit7 + DIV_ROUND_UP(s << b1, 16))
		      : 1000 * (2 + bit7 + ((1U << b1) >> 4));
	u32 t;

	switch (device->chipset) {
	case 0xc0:
	case 0xc1:
	case 0xc3:
		t = t10;
		break;
	case 0xc4:
		t = max(t10, t11);
		break;
	default:
		t = t11;
		break;
	}
	return clamp_t(u32, t, 2000, 300000);
}

static void
gf100_therm_enter(struct gf100_clk *clk, int idx, struct gf100_therm_save *sv)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 code, e2, wait_ns;
	u64 t0;

	sv->on = false;
	if (idx != 0 && idx != 7)
		return;

	sv->idx = (idx == 0) ? 0 : 1;
	code = gf100_therm_code(device, idx == 0);
	e2 = (code << 16) | 0x80 | code;

	sv->ctrl1 = nvkm_rd32(device, 0x020004);
	sv->f2 = nvkm_rd32(device, 0x020160 + sv->idx * 4);
	sv->f3 = nvkm_rd32(device, 0x020180 + sv->idx * 4);
	sv->f4 = nvkm_rd32(device, 0x0201a0 + sv->idx * 4);

	nvkm_wr32(device, 0x020160 + sv->idx * 4, e2);
	nvkm_wr32(device, 0x020180 + sv->idx * 4, code);
	nvkm_wr32(device, 0x0201a0 + sv->idx * 4, 0x00004040);
	nvkm_wr32(device, 0x020004, sv->ctrl1 & ~0x1ffU);
	sv->on = true;

	/* Fixed VBIOS-derived DI/DT settle wait (never poll 0x0201e0). */
	wait_ns = gf100_therm_wait_ns(device, code, idx == 0);
	t0 = ktime_get_ns();
	while (ktime_get_ns() - t0 < wait_ns)
		cpu_relax();
}

static void
gf100_therm_leave(struct gf100_clk *clk, int idx, struct gf100_therm_save *sv)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 x2 = sv->f2, x3 = sv->f3, x4 = sv->f4;

	if (!sv->on)
		return;
	if (clk->boot_saved) {
		x2 = clk->fs_boot[sv->idx][0];
		x3 = clk->fs_boot[sv->idx][1];
		x4 = clk->fs_boot[sv->idx][2];
	}
	nvkm_wr32(device, 0x020160 + sv->idx * 4, x2);
	nvkm_wr32(device, 0x020180 + sv->idx * 4, x3);
	nvkm_wr32(device, 0x0201a0 + sv->idx * 4, x4);
	nvkm_wr32(device, 0x020004, sv->ctrl1);
}

static u32
gf100_meas_khz(struct nvkm_device *device, u32 base, u32 src)
{
	const u32 n = 8191;
	u32 c1, c2;

	nvkm_wr32(device, base, 0x01010000);
	nvkm_wr32(device, base, (src << 28) | 0x00110000 | n);
	nvkm_rd32(device, base);
	udelay(400);
	c1 = nvkm_rd32(device, base + 4) & 0xfffff;
	udelay(50);
	c2 = nvkm_rd32(device, base + 4) & 0xfffff;
	return (c1 == c2) ? (u32)div_u64((u64)c2 * 27000, n + 4) : 0;
}

static void
gf100_hub01_alt_apply(struct gf100_clk *clk)
{
	struct nvkm_device *device = clk->base.subdev.device;
	u32 want = clk->hub01_alt_want;
	u32 src0, post0, xbar, a, expect, got, cnt;

	clk->hub01_alt_want = 0;
	if (!want || clk->hub01_alt_on || clk->hub01_alt_bad)
		return;
	if (nvkm_rd32(device, 0x137100) & 0x100)
		return;

	xbar = read_pll(clk, 0x137040);
	cnt = nvkm_rd32(device, 0x1373b0);
	if (!xbar || (cnt & 0xfff00000) == 0xbad00000)
		return;

	for (a = 0; a < 63 && (xbar * 2) / (a + 2) > want + want / 50; a++)
		;
	expect = (xbar * 2) / (a + 2);
	src0 = nvkm_rd32(device, 0x137180);
	post0 = nvkm_rd32(device, 0x137270);

	nvkm_wr32(device, 0x137180, (src0 & ~0x07000103) | 0x07000002);
	udelay(5);
	nvkm_wr32(device, 0x137270, (post0 & ~0x3f) | 0x80000000 | a);
	udelay(20);
	got = gf100_meas_khz(device, 0x1373b0, 1);
	if (gf100_clk_hit(expect, got)) {
		clk->hub01_alt_on = true;
		clk->hub01_alt_src0 = src0;
		clk->hub01_alt_post0 = post0;
		nvkm_debug(&clk->base.subdev,
			   "HUB2CLK switched to XBAR2CLK PLL (%u kHz verified)\n", got);
		return;
	}

	clk->hub01_alt_bad = true;
	nvkm_wr32(device, 0x137270, post0);
	udelay(5);
	nvkm_wr32(device, 0x137180, src0);
}

static void
gf100_hub01_alt_leave(struct gf100_clk *clk)
{
	struct nvkm_device *device = clk->base.subdev.device;

	if (!clk->hub01_alt_on)
		return;
	nvkm_wr32(device, 0x137270, clk->hub01_alt_post0);
	udelay(5);
	nvkm_wr32(device, 0x137180, clk->hub01_alt_src0);
	clk->hub01_alt_on = false;
}

static void
gf100_clk_prog_0(struct gf100_clk *clk, int idx)
{
	struct gf100_clk_info *info = &clk->eng[idx];
	struct nvkm_device *device = clk->base.subdev.device;
	if (idx < 7 && !info->ssel) {
		nvkm_mask(device, 0x1371d0 + (idx * 0x04), 0x80003f3f, info->ddiv);
		nvkm_wr32(device, 0x137160 + (idx * 0x04), info->dsrc);
	}
}

static void
gf100_clk_prog_1(struct gf100_clk *clk, int idx)
{
	struct nvkm_device *device = clk->base.subdev.device;
	struct gf100_therm_save th = { .on = false };
	u32 mux = nvkm_rd32(device, 0x137100);
	bool chg;

	if (mux == 0xffffffff) {
		clk->mux_stuck |= BIT(idx);
		return;
	}
	chg = !!(mux & (1 << idx));

	if (chg)
		gf100_therm_enter(clk, idx, &th);
	nvkm_mask(device, 0x137100, (1 << idx), 0x00000000);
	if (nvkm_msec(device, 2000,
		if (!(nvkm_rd32(device, 0x137100) & (1 << idx)))
			break;
	) < 0) {
		int tries;

		for (tries = 0; tries < 3 && (nvkm_rd32(device, 0x137100) & (1 << idx)); tries++) {
			gf100_therm_leave(clk, idx, &th);
			if (chg)
				gf100_therm_enter(clk, idx, &th);
			nvkm_mask(device, 0x137100, (1 << idx), 0x00000000);
			nvkm_msec(device, 20,
				if (!(nvkm_rd32(device, 0x137100) & (1 << idx)))
					break;
			);
		}
		if (nvkm_rd32(device, 0x137100) & (1 << idx)) {
			nvkm_error(&clk->base.subdev,
				   "mux %d stuck on PLL (0x137100=%08x)\n",
				   idx, nvkm_rd32(device, 0x137100));
			clk->mux_stuck |= BIT(idx);
		}
	}
	gf100_therm_leave(clk, idx, &th);
}

static void
gf100_clk_prog_2(struct gf100_clk *clk, int idx)
{
	struct gf100_clk_info *info = &clk->eng[idx];
	struct nvkm_device *device = clk->base.subdev.device;
	const u32 addr = 0x137000 + (idx * 0x20);
	u32 ctrl, coef;

	if (idx > 7 || (clk->mux_stuck & BIT(idx)))
		return;

	ctrl = nvkm_rd32(device, addr + 0x00);
	coef = nvkm_rd32(device, addr + 0x04);
	if (!info->coef)
		return;
	if ((ctrl & 0x00000001) && (ctrl & 0x00020000) && coef == info->coef)
		return;

	nvkm_mask(device, addr + 0x00, 0x00000004, 0x00000000);
	nvkm_mask(device, addr + 0x00, 0x00000001, 0x00000000);
	nvkm_wr32(device, addr + 0x04, info->coef);
	nvkm_mask(device, addr + 0x00, 0x00000001, 0x00000001);

	/* Test PLL lock without setting ENB_LCKDET (0x10) afterwards. */
	nvkm_mask(device, addr + 0x00, 0x00000010, 0x00000000);
	nvkm_msec(device, 2000,
		if (nvkm_rd32(device, addr + 0x00) & 0x00020000)
			break;
	);

	/* Enable sync mode */
	nvkm_mask(device, addr + 0x00, 0x00000004, 0x00000004);
}

static void
gf100_clk_prog_3(struct gf100_clk *clk, int idx)
{
	struct gf100_clk_info *info = &clk->eng[idx];
	struct nvkm_device *device = clk->base.subdev.device;
	if (info->ssel) {
		struct gf100_therm_save th = { .on = false };
		bool chg = (nvkm_rd32(device, 0x137100) & (1 << idx)) != info->ssel;

		if (chg)
			gf100_therm_enter(clk, idx, &th);
		nvkm_mask(device, 0x137100, (1 << idx), info->ssel);
		nvkm_msec(device, 2000,
			u32 tmp = nvkm_rd32(device, 0x137100) & (1 << idx);
			if (tmp == info->ssel)
				break;
		);
		gf100_therm_leave(clk, idx, &th);
	}
}

static void
gf100_clk_prog_4(struct gf100_clk *clk, int idx)
{
	struct gf100_clk_info *info = &clk->eng[idx];
	struct nvkm_device *device = clk->base.subdev.device;
	struct gf100_therm_save th = { .on = false };
	u32 cur = nvkm_rd32(device, 0x137250 + (idx * 0x04));

	if (cur == 0xffffffff)
		return;
	if ((idx == 0 || idx == 7) &&
	    (cur & 0x00003f3f) != (info->mdiv & 0x00003f3f))
		gf100_therm_enter(clk, idx, &th);
	nvkm_mask(device, 0x137250 + (idx * 0x04), 0x00003f3f, info->mdiv);
	gf100_therm_leave(clk, idx, &th);
}

static int
gf100_clk_prog(struct nvkm_clk *base)
{
	static const int up_order[16]     = { 7, 8, 0, 1, 2, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15 };
	static const int down_order[16]   = { 2, 1, 0, 8, 7, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15 };
	static const int up_follow[16]    = { 7, 2, 8, 0, 1, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15 };
	static const int down_follow[16]  = { 0, 1, 8, 2, 7, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15 };
	struct gf100_clk *clk = gf100_clk(base);
	struct nvkm_device *device = clk->base.subdev.device;
	struct {
		void (*exec)(struct gf100_clk *, int);
	} stage[] = {
		{ gf100_clk_prog_0 }, /* div programming */
		{ gf100_clk_prog_1 }, /* select div mode */
		{ gf100_clk_prog_2 }, /* (maybe) program pll */
		{ gf100_clk_prog_3 }, /* (maybe) select pll mode */
		{ gf100_clk_prog_4 }, /* final divider */
	};
	u32 mask = base->fermi_prog_mask ? base->fermi_prog_mask : ~0U;
	bool up = clk->eng[0].ssel != 0;
	bool hf_up = clk->hub01_alt_want && clk->eng[2].ssel;
	bool hf_dn = clk->hub01_alt_on && (!clk->eng[8].freq || !clk->hub01_alt_want);
	int i, j;

	if (nvkm_rd32(device, 0x137100) == 0xffffffff)
		return -ENODEV;
	clk->mux_stuck = 0;
	if (hf_dn && (mask & BIT(2)) && !(mask & BIT(8)))
		gf100_hub01_alt_leave(clk);

	for (i = 0; i < ARRAY_SIZE(stage); i++) {
		bool mux_stage = (i == 1 || i == 3);
		const int *ord = up ? (hf_up ? up_follow : up_order)
				    : (hf_dn ? down_follow : down_order);

		for (j = 0; j < ARRAY_SIZE(clk->eng); j++) {
			int e = mux_stage ? ord[j] : j;

			if (hf_dn && i == 1 && e == 8)
				gf100_hub01_alt_leave(clk);
			if (!clk->eng[e].freq || !(mask & BIT(e)))
				continue;
			if (i == 4 && e == 8 && clk->hub01_alt_on)
				continue;
			stage[i].exec(clk, e);
			if (clk->mux_stuck && nvkm_rd32(device, 0x137100) == 0xffffffff)
				return -ENODEV;
			if (hf_up && i == 3 && e == 2)
				gf100_hub01_alt_apply(clk);
		}
	}

	if ((mask & BIT(7)) && clk->disp_khz &&
	    (nvkm_rd32(device, 0x00e9e0) & 0x80000000)) {
		u32 ref = nvkm_clk_read(&clk->base, nv_clk_src_sppll0);
		u32 disp_khz = clk->disp_khz;
		u32 pclk_khz = nvkm_disp_max_pclk_khz(device->disp);
		bool clamped = false;

		if (pclk_khz && disp_khz < pclk_khz) {
			disp_khz = pclk_khz;
			clamped = true;
		}
		if (ref) {
			int a = clamped ? (int)((ref * 2) / disp_khz) - 2
					: (int)DIV_ROUND_CLOSEST(ref * 2, disp_khz) - 2;
			nvkm_mask(device, 0x00e9e0, 0x3f, clamp(a, 0, 0x3f));
		}
	}

	return clk->mux_stuck ? -ETIMEDOUT : 0;
}

static void
gf100_clk_tidy(struct nvkm_clk *base)
{
	struct gf100_clk *clk = gf100_clk(base);
	memset(clk->eng, 0x00, sizeof(clk->eng));
}

static const struct nvkm_clk_func
gf100_clk = {
	.read = gf100_clk_read,
	.calc = gf100_clk_calc,
	.prog = gf100_clk_prog,
	.tidy = gf100_clk_tidy,
	.domains = {
		{ nv_clk_src_crystal, 0xff },
		{ nv_clk_src_href   , 0xff },
		{ nv_clk_src_hubk06 , 0x00 },
		{ nv_clk_src_hubk01 , 0x01 },
		{ nv_clk_src_copy   , 0x02 },
		{ nv_clk_src_gpc    , 0x03, NVKM_CLK_DOM_FLAG_CORE |
					    NVKM_CLK_DOM_FLAG_VPSTATE, "core", 2000 },
		{ nv_clk_src_shader , 0xff, 0, "shader", 1000 },
		{ nv_clk_src_rop    , 0x04 },
		{ nv_clk_src_mem    , 0x05, NVKM_CLK_DOM_FLAG_CORE, "memory", 1000 },
		{ nv_clk_src_vdec   , 0x06 },
		{ nv_clk_src_dom6   , 0x07 },
		{ nv_clk_src_pmu    , 0x0a },
		{ nv_clk_src_hubk07 , 0x0b },
		{ nv_clk_src_max }
	}
};

int
gf100_clk_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
	      struct nvkm_clk **pclk)
{
	struct gf100_clk *clk;

	if (!(clk = kzalloc(sizeof(*clk), GFP_KERNEL)))
		return -ENOMEM;
	*pclk = &clk->base;

	return nvkm_clk_ctor(&gf100_clk, device, type, inst, true, &clk->base);
}
