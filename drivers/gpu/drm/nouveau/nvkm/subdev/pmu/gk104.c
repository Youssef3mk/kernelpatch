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
#define gf119_pmu_code gk104_pmu_code
#define gf119_pmu_data gk104_pmu_data
#include "priv.h"
#include "fuc/gf119.fuc4.h"
#include "fuc/gk104.fuc4.h"

#include <core/option.h>
#include <subdev/fuse.h>
#include <subdev/timer.h>

static void
magic_(struct nvkm_device *device, u32 ctrl, int size)
{
	nvkm_wr32(device, 0x00c800, 0x00000000);
	nvkm_wr32(device, 0x00c808, 0x00000000);
	nvkm_wr32(device, 0x00c800, ctrl);
	nvkm_msec(device, 2000,
		if (nvkm_rd32(device, 0x00c800) & 0x40000000) {
			while (size--)
				nvkm_wr32(device, 0x00c804, 0x00000000);
			break;
		}
	);
	nvkm_wr32(device, 0x00c800, 0x00000000);
}

static void
magic(struct nvkm_device *device, u32 ctrl)
{
	magic_(device, 0x8000a41f | ctrl, 6);
	magic_(device, 0x80000421 | ctrl, 1);
}

static void
gk104_pmu_pgob(struct nvkm_pmu *pmu, bool enable)
{
	struct nvkm_device *device = pmu->subdev.device;

	if (!(nvkm_fuse_read(device->fuse, 0x31c) & 0x00000001))
		return;

	nvkm_mask(device, 0x000200, 0x00001000, 0x00000000);
	nvkm_rd32(device, 0x000200);
	nvkm_mask(device, 0x000200, 0x08000000, 0x08000000);
	msleep(50);

	nvkm_mask(device, 0x10a78c, 0x00000002, 0x00000002);
	nvkm_mask(device, 0x10a78c, 0x00000001, 0x00000001);
	nvkm_mask(device, 0x10a78c, 0x00000001, 0x00000000);

	nvkm_mask(device, 0x020004, 0xc0000000, enable ? 0xc0000000 : 0x40000000);
	msleep(50);

	nvkm_mask(device, 0x10a78c, 0x00000002, 0x00000000);
	nvkm_mask(device, 0x10a78c, 0x00000001, 0x00000001);
	nvkm_mask(device, 0x10a78c, 0x00000001, 0x00000000);

	nvkm_mask(device, 0x000200, 0x08000000, 0x00000000);
	nvkm_mask(device, 0x000200, 0x00001000, 0x00001000);
	nvkm_rd32(device, 0x000200);

	if (nvkm_boolopt(device->cfgopt, "War00C800_0", true)) {
		switch (device->chipset) {
		case 0xe4:
			magic(device, 0x04000000);
			magic(device, 0x06000000);
			magic(device, 0x0c000000);
			magic(device, 0x0e000000);
			break;
		case 0xe6:
			magic(device, 0x02000000);
			magic(device, 0x04000000);
			magic(device, 0x0a000000);
			break;
		case 0xe7:
			magic(device, 0x02000000);
			break;
		default:
			break;
		}
	}
}

static int
gk104_pmu_elpg_allow(struct nvkm_pmu *pmu)
{
	u32 reply[2];
	int ret;

	if (!pmu->elpg.bound) {
		if (pmu->elpg.refcnt > 0)
			pmu->elpg.refcnt--;
		return -ENODEV;
	}

	if (pmu->elpg.refcnt == 0)
		return 0;

	if (pmu->elpg.refcnt > 1) {
		pmu->elpg.refcnt--;
		return 0;
	}

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_ALLOW, PG_ENG_GR, 0);
	if (ret) {
		nvkm_error(&pmu->subdev, "ELPG allow failed: %d\n", ret);
		return ret;
	}

	pmu->elpg.refcnt = 0;
	return 0;
}

static int
gk104_pmu_elpg_disallow(struct nvkm_pmu *pmu)
{
	u32 reply[2];
	int ret;

	if (pmu->elpg.refcnt == 0) {
		ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_DISALLOW,
				    PG_ENG_GR, 0);
		if (ret) {
			nvkm_error(&pmu->subdev, "ELPG disallow failed: %d\n",
				   ret);
			return ret;
		}
		if ((int)reply[0]) {
			nvkm_error(&pmu->subdev,
				   "ELPG disallow ungate failed: %d\n",
				   (int)reply[0]);
			return -ETIMEDOUT;
		}
	}

	pmu->elpg.refcnt++;
	return 0;
}

static int
gk104_pmu_elpg_stat(struct nvkm_pmu *pmu, u32 *pmu_state, u32 *hw_stat)
{
	u32 reply[2];
	int ret;

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_STAT, PG_ENG_GR, 0);
	if (ret)
		return ret;

	if (pmu_state)
		*pmu_state = reply[0];
	if (hw_stat)
		*hw_stat = reply[1];
	return 0;
}

static int
gk104_pmu_elpg_gate(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;
	u32 reply[2];
	int ret;

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_GATE, PG_ENG_GR, 0);
	if (ret)
		return ret;

	if ((int)reply[0]) {
		nvkm_warn(&pmu->subdev,
			  "ELPG gate failed: stage=%d 0x10b30c=%08x 0x2640=%08x 0x2100=%08x 0x100=%08x 0x409800=%08x 0x100c80=%08x\n",
			  (int)reply[0],
			  nvkm_rd32(device, 0x10b30c),
			  nvkm_rd32(device, 0x002640),
			  nvkm_rd32(device, 0x002100),
			  nvkm_rd32(device, 0x000100),
			  nvkm_rd32(device, 0x409800),
			  nvkm_rd32(device, 0x100c80));
		return -EBUSY;
	}
	return 0;
}

static int
gk104_pmu_elpg_ungate(struct nvkm_pmu *pmu)
{
	u32 reply[2];
	int ret;

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_UNGATE, PG_ENG_GR, 0);
	if (ret)
		return ret;

	return (int)reply[0] ? -ETIMEDOUT : 0;
}

static void
gk104_pmu_elpg_init(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;
	u32 reply[2];
	int ret;

	if (device->chipset != 0xe4)
		return;

	pmu->elpg.supported = true;
	pmu->elpg.enabled = nvkm_boolopt(device->cfgopt, "NvPmElpg", false);
	if (!pmu->elpg.enabled)
		return;

	/* Configure GR + CE idle counter (slot 6) and total cycle counter (slot 7) */
	nvkm_wr32(device, 0x10a564, 0x00380001);
	nvkm_wr32(device, 0x10a56c, 0x00000002);
	nvkm_wr32(device, 0x10a57c, 0x00000003);

	/* Program GK104 GR ELPG idle thresholds (~800 us idle, ~1.6 ms post-powerup) */
	nvkm_wr32(device, 0x10a6c0, 0x00040000);
	nvkm_wr32(device, 0x10a6e8, 0x00080000);

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_INIT, PG_ENG_GR, 0);
	if (ret) {
		nvkm_error(&pmu->subdev, "ELPG init failed: %d\n", ret);
		return;
	}

	ret = nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_DISALLOW, PG_ENG_GR, 0);
	if (ret) {
		nvkm_error(&pmu->subdev, "ELPG initial disallow failed: %d\n", ret);
		return;
	}

	mutex_lock(&pmu->elpg.mutex);
	pmu->elpg.refcnt = 0;
	pmu->elpg.initialized = true;
	mutex_unlock(&pmu->elpg.mutex);

	nvkm_info(&pmu->subdev, "GK104 ELPG initialized\n");
}

static int
gk104_pmu_init(struct nvkm_pmu *pmu)
{
	int ret;

	ret = gt215_pmu_init(pmu);
	if (ret)
		return ret;

	gk104_pmu_elpg_init(pmu);
	return 0;
}

static void
gk104_pmu_fini(struct nvkm_pmu *pmu)
{
	u32 reply[2];

	mutex_lock(&pmu->elpg.mutex);
	if (pmu->elpg.initialized) {
		nvkm_pmu_send(pmu, reply, PROC_PG, PG_MSG_DISALLOW, PG_ENG_GR, 0);
		pmu->elpg.initialized = false;
		pmu->elpg.bound = false;
		pmu->elpg.gr_fini = false;
		pmu->elpg.refcnt = 0;
	}
	mutex_unlock(&pmu->elpg.mutex);

	gt215_pmu_fini(pmu);
}

static const struct nvkm_pmu_func
gk104_pmu = {
	.flcn = &gt215_pmu_flcn,
	.code.data = gk104_pmu_code,
	.code.size = sizeof(gk104_pmu_code),
	.data.data = gk104_pmu_data,
	.data.size = sizeof(gk104_pmu_data),
	.enabled = gf100_pmu_enabled,
	.reset = gf100_pmu_reset,
	.init = gt215_pmu_init,
	.fini = gt215_pmu_fini,
	.intr = gt215_pmu_intr,
	.send = gt215_pmu_send,
	.recv = gt215_pmu_recv,
	.pgob = gk104_pmu_pgob,
};

static const struct nvkm_pmu_func
gk104_elpg_pmu = {
	.flcn = &gt215_pmu_flcn,
	.code.data = gk104_elpg_pmu_code,
	.code.size = sizeof(gk104_elpg_pmu_code),
	.data.data = gk104_elpg_pmu_data,
	.data.size = sizeof(gk104_elpg_pmu_data),
	.enabled = gf100_pmu_enabled,
	.reset = gf100_pmu_reset,
	.init = gk104_pmu_init,
	.fini = gk104_pmu_fini,
	.intr = gt215_pmu_intr,
	.send = gt215_pmu_send,
	.recv = gt215_pmu_recv,
	.pgob = gk104_pmu_pgob,
	.elpg_allow = gk104_pmu_elpg_allow,
	.elpg_disallow = gk104_pmu_elpg_disallow,
	.elpg_stat = gk104_pmu_elpg_stat,
	.elpg_gate = gk104_pmu_elpg_gate,
	.elpg_ungate = gk104_pmu_elpg_ungate,
};

static const struct nvkm_pmu_fwif
gk104_pmu_fwif[] = {
	{ -1, gf100_pmu_nofw, &gk104_pmu },
	{}
};

static const struct nvkm_pmu_fwif
gk104_elpg_pmu_fwif[] = {
	{ -1, gf100_pmu_nofw, &gk104_elpg_pmu },
	{}
};

int
gk104_pmu_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
	      struct nvkm_pmu **ppmu)
{
	if (device->chipset == 0xe4 &&
	    nvkm_boolopt(device->cfgopt, "NvPmElpg", false))
		return nvkm_pmu_new_(gk104_elpg_pmu_fwif, device, type, inst, ppmu);

	return nvkm_pmu_new_(gk104_pmu_fwif, device, type, inst, ppmu);
}
