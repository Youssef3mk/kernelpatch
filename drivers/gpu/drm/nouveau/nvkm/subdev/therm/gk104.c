/*
 * Copyright 2018 Red Hat Inc.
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
 * Authors: Lyude Paul
 */
#include <core/device.h>

#include "priv.h"
#include "gk104.h"
#include "../fb/gk104.h"
#include "../../engine/gr/gk104.h"

/*
 * NV390 BLCG group 10 (DAT_00d0bfa0, _nv018843rm, descriptors 0x000000 PMC,
 * 0x001000 PBUS, 0x002000 PFIFO, 0x08b000 UNK08B000) tables for blocks not
 * owned by GR or FB. Order follows the GK104 mmiotrace.
 *
 * The 0x040000 PSPOON descriptor is programmed separately from FIFO init,
 * because its registers can only be accessed once the PBDMAs are enabled
 * through 0x000204.
 */
static const struct nvkm_therm_clkgate_init
gk104_therm_clkgate_blcg_init_pmc_0[] = {
	{ 0x0884e8, 1, 0x00000044 },
	{}
};

static const struct nvkm_therm_clkgate_init
gk104_therm_clkgate_blcg_init_unk08b000_0[] = {
	{ 0x08e000, 1, 0x00004142 },
	{}
};

static const struct nvkm_therm_clkgate_init
gk104_therm_clkgate_blcg_init_pbus_0[] = {
	{ 0x001c00, 1, 0x00000042 },
	{}
};

static const struct nvkm_therm_clkgate_init
gk104_therm_clkgate_blcg_init_pfifo_0[] = {
	{ 0x0026a0, 1, 0x0000c242 },
	{ 0x0026a4, 1, 0x0000c242 },
	{}
};

static const struct nvkm_therm_clkgate_pack
gk104_therm_clkgate_pack[] = {
	{ gk104_therm_clkgate_blcg_init_pmc_0 },
	{ gk104_therm_clkgate_blcg_init_unk08b000_0 },
	{ gk104_therm_clkgate_blcg_init_pbus_0 },
	{ gk104_therm_clkgate_blcg_init_pfifo_0 },
	{}
};

static bool
gk104_clkgate_engine_present(struct nvkm_device *dev,
			     const struct gk104_clkgate_engine_info *info)
{
	int type = info->type;

	/* GK104 with NVENC support exposes NVENC where the table says MSENC. */
	if (dev->chipset == 0xe4 && type == NVKM_ENGINE_MSENC)
		type = NVKM_ENGINE_NVENC;
	return nvkm_device_subdev(dev, type, info->inst) != NULL;
}

static void
gk104_clkgate_clear_pack(struct nvkm_device *dev,
			 const struct nvkm_therm_clkgate_pack *pack,
			 bool gr_enabled)
{
	const struct nvkm_therm_clkgate_init *init;
	u32 addr, next;

	for (; pack && pack->init; pack++) {
		for (init = pack->init; init && init->count; init++) {
			next = init->addr + init->count * 8;
			for (addr = init->addr; addr < next; addr += 8) {
				if (!gr_enabled &&
				    addr >= 0x400000 && addr < 0x420000)
					continue;
				nvkm_wr32(dev, addr, 0);
			}
		}
	}
}

void
gk104_clkgate_pspoon_enable(struct nvkm_therm *base, u32 mask)
{
	struct gk104_therm *therm;
	struct nvkm_device *dev;
	u32 bits = mask & 0x7;
	int i;

	if (!base || base->subdev.device->chipset != 0xe4 ||
	    !base->clkgating_enabled || !bits)
		return;

	therm = gk104_therm(base);
	dev = base->subdev.device;

	for (i = 0; i < 3; i++) {
		if (bits & BIT(i))
			nvkm_wr32(dev, 0x040130 + i * 0x2000, 0x0000c242);
	}
	therm->pspoon_mask |= bits;
}

void
gk104_clkgate_pspoon_disable(struct nvkm_therm *base)
{
	struct gk104_therm *therm;
	struct nvkm_device *dev;
	u32 bits;
	int i;

	if (!base || base->subdev.device->chipset != 0xe4)
		return;

	therm = gk104_therm(base);
	dev = base->subdev.device;
	bits = therm->pspoon_mask;
	if (!bits)
		return;

	for (i = 0; i < 3; i++) {
		if (bits & BIT(i))
			nvkm_wr32(dev, 0x040130 + i * 0x2000, 0);
	}
	therm->pspoon_mask = 0;
}

void
gk104_clkgate_enable(struct nvkm_therm *base)
{
	struct gk104_therm *therm = gk104_therm(base);
	struct nvkm_device *dev = therm->base.subdev.device;
	const struct gk104_clkgate_engine_info *order = therm->clkgate_order;
	int i;

	/* Program remaining GK104 BLCG tables before enabling clockgating. */
	if (dev->chipset == 0xe4)
		nvkm_therm_clkgate_init(&therm->base, gk104_therm_clkgate_pack);

	/* Program ENG_MANT, ENG_FILTER */
	for (i = 0; order[i].type != NVKM_SUBDEV_NR; i++) {
		if (!gk104_clkgate_engine_present(dev, &order[i]))
			continue;

		nvkm_mask(dev, 0x20200 + order[i].offset, 0xff00, 0x4500);
	}

	/* magic */
	nvkm_wr32(dev, 0x020288, therm->idle_filter->fecs);
	nvkm_wr32(dev, 0x02028c, therm->idle_filter->hubmmu);

	/* Enable clockgating (ENG_CLK = RUN->AUTO) */
	for (i = 0; order[i].type != NVKM_SUBDEV_NR; i++) {
		if (!gk104_clkgate_engine_present(dev, &order[i]))
			continue;

		nvkm_mask(dev, 0x20200 + order[i].offset, 0x00ff, 0x0045);
	}

	therm->clkgate_active = true;
}

void
gk104_clkgate_fini(struct nvkm_therm *base, bool suspend)
{
	struct gk104_therm *therm = gk104_therm(base);
	struct nvkm_device *dev = therm->base.subdev.device;
	const struct gk104_clkgate_engine_info *order = therm->clkgate_order;
	int i;

	/* ENG_CLK = AUTO->RUN, ENG_PWR = RUN->AUTO */
	for (i = 0; order[i].type != NVKM_SUBDEV_NR; i++) {
		if (!gk104_clkgate_engine_present(dev, &order[i]))
			continue;

		nvkm_mask(dev, 0x20200 + order[i].offset, 0xff, 0x54);
	}

	/*
	 * Clear programmed BLCG and SLCG register tables. BLCG clearing matches
	 * NV390 _nv018797rm(); SLCG zero writes match the disabled path of
	 * NV390 _nv019140rm().
	 */
	if (dev->chipset == 0xe4 && therm->clkgate_active) {
		bool gr_enabled = nvkm_rd32(dev, 0x000200) & 0x00001000;

		gk104_clkgate_clear_pack(dev, gk104_therm_clkgate_pack,
					 gr_enabled);
		gk104_clkgate_clear_pack(dev, gk104_fb_clkgate_pack,
					 gr_enabled);
		gk104_clkgate_clear_pack(dev, gk104_clkgate_pack_full,
					 gr_enabled);
		therm->clkgate_active = false;
	}
}

const struct gk104_clkgate_engine_info gk104_clkgate_engine_info[] = {
	{ NVKM_ENGINE_GR,     0, 0x00 },
	{ NVKM_ENGINE_MSPDEC, 0, 0x04 },
	{ NVKM_ENGINE_MSPPP,  0, 0x08 },
	{ NVKM_ENGINE_MSVLD,  0, 0x0c },
	{ NVKM_ENGINE_CE,     0, 0x10 },
	{ NVKM_ENGINE_CE,     1, 0x14 },
	{ NVKM_ENGINE_MSENC,  0, 0x18 },
	{ NVKM_ENGINE_CE,     2, 0x1c },
	{ NVKM_SUBDEV_NR },
};

const struct gf100_idle_filter gk104_idle_filter = {
	.fecs = 0x00001000,
	.hubmmu = 0x00001000,
};

static const struct nvkm_therm_func
gk104_therm_func = {
	.init = gf119_therm_init,
	.fini = g84_therm_fini,
	.pwm_ctrl = gf119_fan_pwm_ctrl,
	.pwm_get = gf119_fan_pwm_get,
	.pwm_set = gf119_fan_pwm_set,
	.pwm_clock = gf119_fan_pwm_clock,
	.temp_get = g84_temp_get,
	.fan_sense = gt215_therm_fan_sense,
	.program_alarms = nvkm_therm_program_alarms_polling,
	.clkgate_init = gf100_clkgate_init,
	.clkgate_enable = gk104_clkgate_enable,
	.clkgate_fini = gk104_clkgate_fini,
};

static int
gk104_therm_new_(const struct nvkm_therm_func *func, struct nvkm_device *device,
		 enum nvkm_subdev_type type, int inst,
		 const struct gk104_clkgate_engine_info *clkgate_order,
		 const struct gf100_idle_filter *idle_filter,
		 struct nvkm_therm **ptherm)
{
	struct gk104_therm *therm = kzalloc_obj(*therm);

	if (!therm)
		return -ENOMEM;

	nvkm_therm_ctor(&therm->base, device, type, inst, func);
	*ptherm = &therm->base;
	therm->clkgate_order = clkgate_order;
	therm->idle_filter = idle_filter;
	return 0;
}

int
gk104_therm_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst, struct nvkm_therm **ptherm)
{
	return gk104_therm_new_(&gk104_therm_func, device, type, inst,
				gk104_clkgate_engine_info, &gk104_idle_filter,
				ptherm);
}
