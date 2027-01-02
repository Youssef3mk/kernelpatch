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

#include <linux/bitops.h>
#include <linux/math64.h>

#include <core/firmware.h>
#include <core/memory.h>
#include <core/option.h>
#include <subdev/fuse.h>
#include <subdev/mmu.h>
#include <subdev/timer.h>

#include <nvfw/flcn.h>
#include <nvfw/pmu.h>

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

#define GK104_PMU_FW_SIZE		0x1ce00
#define GK104_PMU_BL_SIZE		0x00200
#define GK104_PMU_BL_IMEM_OFFSET	0x05e00
#define GK104_PMU_APP_OFFSET		0x00200
#define GK104_PMU_APP_RES_CODE_SIZE	0x02d40
#define GK104_PMU_DATA_OFFSET		0x17600
#define GK104_PMU_DATA_SIZE		0x0173c
#define GK104_PMU_OS_VERSION		0x017faa4b
#define GK104_PMU_ARGS_OFFSET		0x05fc4
#define GK104_PMU_ARGS_FREQ_HZ		324000000

struct gk104_pmu_args {
	u32 freq_hz;
	u32 reserved[13];
	u32 flags;
};

struct gk104_pmu_init_msg {
	struct nvfw_falcon_msg hdr;
	u8 msg_type;
	u8 pad;
	u16 os_debug_entry_point;
	u8 num_queues;
	u8 unk09;
	u16 unk0a;
	u16 queue_size[5];
	u16 queue_base;
	u16 sw_managed_area_offset;
	u16 sw_managed_area_size;
	u32 os_data_end;
	u32 reserved[5];
};

static struct lock_class_key gk104_pmu_vmm_lock;

static u32
gk104_pmu_inst_target(struct nvkm_memory *mem)
{
	switch (nvkm_memory_target(mem)) {
	case NVKM_MEM_TARGET_VRAM: return 0;
	case NVKM_MEM_TARGET_HOST: return 2;
	case NVKM_MEM_TARGET_NCOH: return 3;
	default:
		WARN_ON(1);
		return 0;
	}
}

static void
gk104_pmu_vmm_fini(struct nvkm_pmu *pmu)
{
	if (pmu->vmm) {
		if (pmu->inst)
			nvkm_vmm_part(pmu->vmm, pmu->inst);
		nvkm_vmm_unref(&pmu->vmm);
	}
	nvkm_memory_unref(&pmu->inst);
}

static int
gk104_pmu_vmm_init(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	int ret;

	if (!pmu->inst) {
		ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST, 0x1000, 0,
				      false, &pmu->inst);
		if (ret)
			return ret;
	}

	if (!pmu->vmm) {
		ret = nvkm_vmm_new(device, 0x08000000ULL, 0x08000000ULL,
				   NULL, 0, &gk104_pmu_vmm_lock, "pmu",
				   &pmu->vmm);
		if (ret)
			goto err;
		pmu->vmm->debug = subdev->debug;

		ret = nvkm_vmm_join(pmu->vmm, pmu->inst);
		if (ret)
			goto err;
	}

	return 0;
err:
	gk104_pmu_vmm_fini(pmu);
	return ret;
}

static int gk104_pmu_pg_init(struct nvkm_pmu *);

static int
gk104_pmu_fw_fallback(struct nvkm_pmu *pmu, const char *reason, int err)
{
	nvkm_error(&pmu->subdev, "external PMU %s (%d), falling back to default\n",
		   reason, err);
	gf100_pmu_reset(pmu);
	nvkm_wr32(pmu->subdev.device, 0x10a47c, 0x00000000);
	gk104_pmu_vmm_fini(pmu);
	nvkm_memory_unref(&pmu->img_mem);
	kfree(pmu->img);
	pmu->img = NULL;
	pmu->img_size = 0;
	pmu->initmsg_received = false;
	pmu->sw_area_base = 0;
	pmu->sw_area_size = 0;
	memset(&pmu->pg, 0, sizeof(pmu->pg));
	pmu->falcon.func = gk104_pmu.flcn;
	pmu->func = &gk104_pmu;
	return gt215_pmu_init(pmu);
}

static int gk104_pmu_fw_event(void *priv, struct nvfw_falcon_msg *hdr);
static int gk104_pmu_perfmon_init(struct nvkm_pmu *pmu);
static void gk104_pmu_perfmon_fini(struct nvkm_pmu *pmu);

static int
gk104_pmu_fw_init(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	struct nvkm_falcon *falcon = &pmu->falcon;
	struct flcn_bl_dmem_desc_v2 desc = {};
	struct gk104_pmu_args args = {};
	struct gk104_pmu_init_msg init = {};
	bool elpg = nvkm_boolopt(device->cfgopt, "NvPmElpg", false);
	bool perfmon = nvkm_boolopt(device->cfgopt, "NvPmuPerfmon", false);
	u32 ctx_dma, head, tail;
	u16 hpq_off, lpq_off, msgq_off;
	u64 img_addr;
	void *map;
	int ret;

	pmu->initmsg_received = false;
	pmu->pg.elpg = false;
	pmu->pg.gr_enabled = false;
	pmu->pg.ms_enabled = false;
	pmu->pg.gr_dbg_hold = false;
	pmu->pg.gr_disallow = 0;
	pmu->pg.ms_disallow = 0;
	pmu->pg.gr_stat_off = 0;
	pmu->pg.ms_stat_off = 0;
	pmu->pg.gr_stat_size = 0;
	pmu->pg.ms_stat_size = 0;
	reinit_completion(&pmu->pg.disallow_done[0]);
	reinit_completion(&pmu->pg.disallow_done[1]);
	pmu->perfmon.enabled = false;
	pmu->perfmon.events = 0;
	pmu->perfmon.last_dir = 0;
	pmu->perfmon.last_group = 0;
	pmu->perfmon.last_pct = 0;
	reinit_completion(&pmu->perfmon.init_done);

	if (elpg) {
		ret = gk104_pmu_vmm_init(pmu);
		if (ret) {
			nvkm_warn(subdev, "PMU VMM init failed (%d), disabling ELPG\n", ret);
			elpg = false;
		}
	}

	if (!pmu->img)
		return gk104_pmu_fw_fallback(pmu, "image missing", -ENOENT);

	if (!pmu->img_mem) {
		ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST,
				      GK104_PMU_FW_SIZE, 256, false, &pmu->img_mem);
		if (ret)
			return gk104_pmu_fw_fallback(pmu, "memory alloc failed", ret);

		map = nvkm_kmap(pmu->img_mem);
		if (IS_ERR(map))
			return gk104_pmu_fw_fallback(pmu, "memory kmap failed", PTR_ERR(map));
		memcpy(map, pmu->img, GK104_PMU_FW_SIZE);
		nvkm_done(pmu->img_mem);
	}

	switch (nvkm_memory_target(pmu->img_mem)) {
	case NVKM_MEM_TARGET_VRAM:
		ctx_dma = 2;
		break;
	case NVKM_MEM_TARGET_HOST:
		ctx_dma = 3;
		break;
	default:
		ctx_dma = 4;
		break;
	}
	img_addr = nvkm_memory_addr(pmu->img_mem);

	if (pmu->func->enabled(pmu)) {
		nvkm_wr32(device, 0x10a014, 0x0000ffff);
		nvkm_msec(device, 2000,
			if (!nvkm_rd32(device, 0x10a04c))
				break;
		);
	}

	pmu->func->reset(pmu);
	if (nvkm_msec(device, 2000,
		if (!(nvkm_rd32(device, 0x10a10c) & 0x00000006))
			break;
	) < 0)
		return gk104_pmu_fw_fallback(pmu, "scrub timeout", -ETIMEDOUT);

	/* Program PMU instance block for virtual DMA, then FBIF apertures. */
	if (elpg && pmu->inst) {
		u32 inst_bind = BIT(30) |
			(gk104_pmu_inst_target(pmu->inst) << 28) |
			(u32)(nvkm_memory_addr(pmu->inst) >> 12);
		nvkm_wr32(device, 0x10a47c, inst_bind);
	}

	/* Program FBIF physical apertures and allow physical DMA without a context. */
	nvkm_wr32(device, 0x10a048, 0x00000001);
	nvkm_wr32(device, 0x10a600, 0x00000000);
	nvkm_wr32(device, 0x10a604, 0x00000000);
	nvkm_wr32(device, 0x10a608, 0x00000004);
	nvkm_wr32(device, 0x10a60c, 0x00000005);
	nvkm_wr32(device, 0x10a610, 0x00000006);
	nvkm_mask(device, 0x10a624, 0x00000080, 0x00000080);
	nvkm_wr32(device, 0x10a090, 0x00010040);

	/* Write boot args at DMEM 0x5fc4 and bootloader descriptor at DMEM 0x0000. */
	args.freq_hz = GK104_PMU_ARGS_FREQ_HZ;
	args.flags = (nvkm_rd32(device, 0x022500) & 1) ? 0 : 4;
	nvkm_falcon_pio_wr(falcon, (u8 *)&args, 0, 0, DMEM,
			   GK104_PMU_ARGS_OFFSET, sizeof(args), 0, false);

	desc.ctx_dma = ctx_dma;
	desc.code_dma_base = img_addr + GK104_PMU_APP_OFFSET;
	desc.non_sec_code_size = GK104_PMU_APP_RES_CODE_SIZE;
	desc.data_dma_base = img_addr + GK104_PMU_DATA_OFFSET;
	desc.data_size = GK104_PMU_DATA_SIZE;
	desc.argc = 1;
	desc.argv = GK104_PMU_ARGS_OFFSET;
	nvkm_falcon_pio_wr(falcon, (u8 *)&desc, 0, 0, DMEM,
			   0, sizeof(desc), 0, false);

	nvkm_wr32(device, 0x10a10c, 0x00000000);

	ret = nvkm_falcon_pio_wr(falcon, pmu->img, 0, 0, IMEM,
				 GK104_PMU_BL_IMEM_OFFSET, GK104_PMU_BL_SIZE,
				 GK104_PMU_BL_IMEM_OFFSET >> 8, false);
	if (ret)
		return gk104_pmu_fw_fallback(pmu, "bootloader upload failed", ret);

	nvkm_wr32(device, 0x10a080, GK104_PMU_OS_VERSION);
	nvkm_wr32(device, 0x10a104, GK104_PMU_BL_IMEM_OFFSET);
	nvkm_wr32(device, 0x10a100, 0x00000002);

	if (elpg) {
		nvkm_wr32(device, 0x10a8f0, 0x00000d11);
		nvkm_wr32(device, 0x10a8f0, 0x00000d01);
	}

	/*
	 * Wait for init message in MSGQ. PMU writes TAIL (0x10a4cc) before HEAD
	 * (0x10a4c8) during queue initialization while HEAD is still 0, so
	 * wait until both pointers are non-zero and differ.
	 */
	if (nvkm_msec(device, 2000,
		head = nvkm_rd32(device, 0x10a4c8);
		tail = nvkm_rd32(device, 0x10a4cc);
		if (head && tail && head != tail)
			break;
	) < 0) {
		u32 tidx = nvkm_rd32(device, 0x10a148);
		u32 sp, nr = (tidx >> 16) & 0xff;
		u32 imem0, imem_bl, dmem0, d20, d24, d30, d40, d48, d50;

		nvkm_wr32(device, 0x10a180, 0x02000000);
		imem0 = nvkm_rd32(device, 0x10a184);
		nvkm_wr32(device, 0x10a180, 0x02005e00);
		imem_bl = nvkm_rd32(device, 0x10a184);
		nvkm_wr32(device, 0x10a1c0, 0x02000000);
		dmem0 = nvkm_rd32(device, 0x10a1c4);
		nvkm_wr32(device, 0x10a1c0, 0x02000020);
		d20 = nvkm_rd32(device, 0x10a1c4);
		d24 = nvkm_rd32(device, 0x10a1c4);
		nvkm_wr32(device, 0x10a1c0, 0x02000030);
		d30 = nvkm_rd32(device, 0x10a1c4);
		nvkm_wr32(device, 0x10a1c0, 0x02000040);
		d40 = nvkm_rd32(device, 0x10a1c4);
		nvkm_wr32(device, 0x10a1c0, 0x02000048);
		d48 = nvkm_rd32(device, 0x10a1c4);
		nvkm_wr32(device, 0x10a1c0, 0x02000050);
		d50 = nvkm_rd32(device, 0x10a1c4);

		nvkm_error(subdev, "PMU timeout diag: cpuctl=%08x dmactl=%08x idle=%08x intr=%08x mb0=%08x acc=%08x fbif=%08x fbifctl=%08x uas=%08x/%08x tidx=%08x imem0=%08x bl=%08x dmem0=%08x desc=%08x/%08x/%08x/%08x/%08x/%08x msgq=%08x/%08x ctx=%u addr=%llx\n",
			   nvkm_rd32(device, 0x10a100),
			   nvkm_rd32(device, 0x10a10c),
			   nvkm_rd32(device, 0x10a120),
			   nvkm_rd32(device, 0x10a008),
			   nvkm_rd32(device, 0x10a040),
			   nvkm_rd32(device, 0x10a048),
			   nvkm_rd32(device, 0x10a090),
			   nvkm_rd32(device, 0x10a624),
			   nvkm_rd32(device, 0x10a16c),
			   nvkm_rd32(device, 0x10a168),
			   tidx, imem0, imem_bl, dmem0,
			   d20, d24, d30, d40, d48, d50,
			   nvkm_rd32(device, 0x10a4c8),
			   nvkm_rd32(device, 0x10a4cc),
			   ctx_dma, img_addr);
		for (sp = 0; sp < min_t(u32, nr, 8); sp++) {
			nvkm_wr32(device, 0x10a148, sp);
			nvkm_error(subdev, "PMU TRACEPC[%u] = %08x\n",
				   sp, nvkm_rd32(device, 0x10a14c));
		}
		return gk104_pmu_fw_fallback(pmu, "init message timeout", -ETIMEDOUT);
	}

	nvkm_falcon_pio_rd(falcon, 0, DMEM, tail, (u8 *)&init, 0, sizeof(init));
	nvkm_wr32(device, 0x10a4cc, head);
	nvkm_wr32(device, 0x10a004, 0x00000040);

	if (init.hdr.unit_id != NV_PMU_UNIT_INIT ||
	    init.hdr.size < sizeof(init) ||
	    init.msg_type != NV_PMU_INIT_MSG_INIT ||
	    !init.queue_base ||
	    !init.queue_size[0] || !init.queue_size[1] || !init.queue_size[4]) {
		nvkm_error(subdev,
			   "PMU bad init msg: head=%04x tail=%04x unit=%u size=%u type=%u qbase=%04x qsz=%04x/%04x/%04x sw=%04x+%04x\n",
			   head, tail, init.hdr.unit_id, init.hdr.size,
			   init.msg_type, init.queue_base, init.queue_size[0],
			   init.queue_size[1], init.queue_size[4],
			   init.sw_managed_area_offset,
			   init.sw_managed_area_size);
		return gk104_pmu_fw_fallback(pmu, "invalid init message", -EINVAL);
	}

	hpq_off = init.queue_base;
	lpq_off = hpq_off + init.queue_size[0];
	msgq_off = lpq_off + init.queue_size[1];

	nvkm_falcon_cmdq_init(pmu->hpq, 0, hpq_off, init.queue_size[0]);
	nvkm_falcon_cmdq_init(pmu->lpq, 1, lpq_off, init.queue_size[1]);
	nvkm_falcon_msgq_init(pmu->msgq, 0, msgq_off, init.queue_size[4]);
	nvkm_falcon_msgq_set_event(pmu->msgq, gk104_pmu_fw_event, pmu);
	pmu->sw_area_base = init.sw_managed_area_offset;
	pmu->sw_area_size = init.sw_managed_area_size;
	pmu->initmsg_received = true;

	nvkm_wr32(device, 0x10a010, 0x00000070);

	nvkm_info(subdev, "external PMU booted (ver 0x%08x, hpq 0x%04x, lpq 0x%04x, msgq 0x%04x, sw 0x%04x, route 0x%08x)\n",
		  GK104_PMU_OS_VERSION, hpq_off, lpq_off, msgq_off,
		  init.sw_managed_area_offset, nvkm_rd32(device, 0x10a01c));

	if (elpg) {
		ret = gk104_pmu_pg_init(pmu);
		if (ret) {
			nvkm_warn(subdev, "PMU ELPG init failed (%d)\n", ret);
			nvkm_wr32(device, 0x10a8f0, 0x00000d00);
		}
	}
	if (perfmon) {
		ret = gk104_pmu_perfmon_init(pmu);
		if (ret)
			nvkm_warn(subdev, "PMU PERFMON init failed (%d)\n", ret);
	}
	return 0;
}

#define GK104_PMU_UNIT_PG		0x03
#define GK104_PMU_PG_CMD_ELPG		0x00
#define GK104_PMU_PG_CMD_ENG_BUF_LOAD	0x01
#define GK104_PMU_PG_CMD_ENG_BUF_UNLOAD	0x02
#define GK104_PMU_PG_CMD_STAT		0x03
#define GK104_PMU_PG_CMD_AELPG		0x06
#define GK104_PMU_PG_ENGINE_GR		0x00
#define GK104_PMU_PG_ENGINE_MS		0x04
#define GK104_PMU_PG_MSG_INIT		0x00
#define GK104_PMU_PG_MSG_DISALLOW	0x01
#define GK104_PMU_PG_MSG_ALLOW		0x02

struct gk104_pmu_pg_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 engine_id;
	u8 msg;
	u8 pad;
};

struct gk104_pmu_pg_init_msg {
	struct nvfw_falcon_msg hdr;
	u8 cmd_type;
	u8 engine_id;
	u8 msg;
	u8 pad;
	u32 param;
	u32 status;
};

struct gk104_pmu_pg_stat_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 engine_id;
	u16 pad;
};

struct gk104_pmu_pg_stat_msg {
	struct nvfw_falcon_msg hdr;
	u8 stat_size;
	u8 engine_id;
	u16 pad;
	u32 dmem_off;
};

struct gk104_pmu_pg_aelpg_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 pad;
	u16 sub_cmd;
	u32 arg[8];
};

struct gk104_pmu_pg_eng_buf_load_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 pad0;
	u8 buf_idx;
	u8 pad1;
	u32 dma_addr_lo;
	u32 dma_addr_hi;
	u32 dma_size;
};

struct gk104_pmu_pg_eng_buf_unload_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 pad0;
	u8 buf_idx;
	u8 pad1;
};

bool
nvkm_pmu_elpg_enabled(struct nvkm_pmu *pmu)
{
	return pmu && READ_ONCE(pmu->initmsg_received) &&
	       READ_ONCE(pmu->pg.elpg) && pmu->vmm && pmu->inst;
}

bool
nvkm_pmu_owns_idle_counters(struct nvkm_pmu *pmu)
{
	return pmu && READ_ONCE(pmu->initmsg_received) &&
	       (READ_ONCE(pmu->pg.elpg) || READ_ONCE(pmu->perfmon.enabled));
}

u32
nvkm_pmu_inst_bind_addr(struct nvkm_pmu *pmu)
{
	if (!pmu || !pmu->inst)
		return 0;

	return BIT(31) |
	       (gk104_pmu_inst_target(pmu->inst) << 28) |
	       (u32)(nvkm_memory_addr(pmu->inst) >> 12);
}

int
nvkm_pmu_vmm_map(struct nvkm_pmu *pmu, struct nvkm_memory *mem, u32 size,
		 struct nvkm_vma **pvma)
{
	struct nvkm_vma *vma;
	u64 map_size = ALIGN(size, PAGE_SIZE);
	int ret;

	if (!nvkm_pmu_elpg_enabled(pmu))
		return -ENODEV;

	ret = nvkm_vmm_get(pmu->vmm, 12, map_size, &vma);
	if (ret)
		return ret;

	ret = nvkm_memory_map(mem, 0, pmu->vmm, vma, NULL, 0);
	if (ret) {
		nvkm_vmm_put(pmu->vmm, &vma);
		return ret;
	}

	*pvma = vma;
	return 0;
}

void
nvkm_pmu_vmm_unmap(struct nvkm_pmu *pmu, struct nvkm_vma **pvma)
{
	if (!*pvma)
		return;

	if (pmu && pmu->vmm)
		nvkm_vmm_put(pmu->vmm, pvma);
	else
		*pvma = NULL;
}

static bool
gk104_pmu_pg_engine_slot(struct nvkm_pmu *pmu, u8 engine_id,
			 bool **penabled, u32 **pdisallow)
{
	switch (engine_id) {
	case GK104_PMU_PG_ENGINE_GR:
		*penabled = &pmu->pg.gr_enabled;
		*pdisallow = &pmu->pg.gr_disallow;
		return true;
	case GK104_PMU_PG_ENGINE_MS:
		*penabled = &pmu->pg.ms_enabled;
		*pdisallow = &pmu->pg.ms_disallow;
		return true;
	default:
		return false;
	}
}

static int
gk104_pmu_pg_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	return 0;
}

static int
gk104_pmu_pg_stat_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct gk104_pmu_pg_stat_msg *msg =
		container_of(hdr, typeof(*msg), hdr);
	struct gk104_pmu_pg_stat_msg *out = priv;

	if (hdr->unit_id != GK104_PMU_UNIT_PG || hdr->size < sizeof(*msg))
		return -EPROTO;

	*out = *msg;
	return 0;
}

static int
gk104_pmu_pg_aelpg(struct nvkm_pmu *pmu, u16 sub_cmd, u32 arg0, u32 arg1, u32 arg2)
{
	struct gk104_pmu_pg_aelpg_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = GK104_PMU_PG_CMD_AELPG,
		.sub_cmd = sub_cmd,
		.arg = { arg0, arg1, arg2 },
	};

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_cb,
				     pmu, msecs_to_jiffies(1000));
}

static int
gk104_pmu_pg_stat(struct nvkm_pmu *pmu, u8 engine_id, u8 *psize, u16 *poff)
{
	struct gk104_pmu_pg_stat_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = GK104_PMU_PG_CMD_STAT,
		.engine_id = engine_id,
	};
	struct gk104_pmu_pg_stat_msg reply = {};
	int ret;

	ret = nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_stat_cb,
				    &reply, msecs_to_jiffies(1000));
	if (ret)
		return ret;

	*psize = reply.stat_size;
	*poff = reply.dmem_off;
	return 0;
}

static int
gk104_pmu_pg_event(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct nvkm_pmu *pmu = priv;
	u8 *raw = (u8 *)hdr;

	if (hdr->unit_id != GK104_PMU_UNIT_PG || hdr->size < 6)
		return 0;

	if (raw[4] == 0x2c) {
		switch (raw[5]) {
		case GK104_PMU_PG_ENGINE_GR:
			complete_all(&pmu->pg.disallow_done[0]);
			break;
		case GK104_PMU_PG_ENGINE_MS:
			complete_all(&pmu->pg.disallow_done[1]);
			break;
		default:
			break;
		}
	}
	return 0;
}

static void
gk104_pmu_pg_timeout_diag(struct nvkm_pmu *pmu, const char *what,
			  u8 cmd_type, u8 engine_id, u8 msg)
{
	struct nvkm_device *device = pmu->subdev.device;

	nvkm_error(&pmu->subdev,
		   "PG %s timeout (cmd=%u eng=%u msg=%u): cpuctl=%08x intr=%08x mask=%08x/%08x disp=%08x hpq=%04x/%04x lpq=%04x/%04x msgq=%04x/%04x\n",
		   what, cmd_type, engine_id, msg,
		   nvkm_rd32(device, 0x10a100),
		   nvkm_rd32(device, 0x10a008),
		   nvkm_rd32(device, 0x10a018),
		   nvkm_rd32(device, 0x10a010),
		   nvkm_rd32(device, 0x10a01c),
		   nvkm_rd32(device, 0x10a4a0),
		   nvkm_rd32(device, 0x10a4b0),
		   nvkm_rd32(device, 0x10a4a4),
		   nvkm_rd32(device, 0x10a4b4),
		   nvkm_rd32(device, 0x10a4c8),
		   nvkm_rd32(device, 0x10a4cc));
}

int
nvkm_pmu_pg_cmd(struct nvkm_pmu *pmu, u8 engine_id, u8 msg)
{
	struct gk104_pmu_pg_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = GK104_PMU_PG_CMD_ELPG,
		.engine_id = engine_id,
		.msg = msg,
	};
	int slot = -1;
	int ret;

	if (!pmu || !pmu->initmsg_received || !pmu->hpq)
		return 0;

	if (msg == GK104_PMU_PG_MSG_DISALLOW) {
		if (engine_id == GK104_PMU_PG_ENGINE_GR)
			slot = 0;
		else if (engine_id == GK104_PMU_PG_ENGINE_MS)
			slot = 1;
		if (slot >= 0)
			reinit_completion(&pmu->pg.disallow_done[slot]);
	}

	ret = nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_cb,
				    pmu, msecs_to_jiffies(1000));
	if (ret) {
		if (ret == -ETIMEDOUT)
			gk104_pmu_pg_timeout_diag(pmu, "cmd",
						  GK104_PMU_PG_CMD_ELPG,
						  engine_id, msg);
		return ret;
	}

	if (slot >= 0) {
		if (!wait_for_completion_timeout(&pmu->pg.disallow_done[slot],
						 msecs_to_jiffies(1000))) {
			gk104_pmu_pg_timeout_diag(pmu, "disallow event",
						  GK104_PMU_PG_CMD_ELPG,
						  engine_id, msg);
			return -ETIMEDOUT;
		}
		if (!READ_ONCE(pmu->initmsg_received))
			return -EIO;
	}

	return 0;
}

int
nvkm_pmu_pg_eng_buf(struct nvkm_pmu *pmu, u8 buf_idx, bool load,
		    u64 dma_addr, u32 size)
{
	if (!nvkm_pmu_elpg_enabled(pmu))
		return -ENODEV;

	if (load) {
		struct gk104_pmu_pg_eng_buf_load_cmd cmd = {
			.hdr.unit_id = GK104_PMU_UNIT_PG,
			.hdr.size = sizeof(cmd),
			.cmd_type = GK104_PMU_PG_CMD_ENG_BUF_LOAD,
			.buf_idx = buf_idx,
			.dma_addr_lo = lower_32_bits(dma_addr),
			.dma_addr_hi = upper_32_bits(dma_addr),
			.dma_size = BIT(24) | (size & 0x00ffffff),
		};

		return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_cb,
					     pmu, msecs_to_jiffies(1000));
	} else {
		struct gk104_pmu_pg_eng_buf_unload_cmd cmd = {
			.hdr.unit_id = GK104_PMU_UNIT_PG,
			.hdr.size = sizeof(cmd),
			.cmd_type = GK104_PMU_PG_CMD_ENG_BUF_UNLOAD,
			.buf_idx = buf_idx,
		};

		return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_cb,
					     pmu, msecs_to_jiffies(1000));
	}
}

struct gk104_pmu_ms_wm {
	u32 r230;
	u32 r23c;
	u32 r240;
	u32 r244;
	u32 r248;
	u32 r25c;
	u32 r260;
};

static bool
gk104_pmu_ms_scan_heads(struct nvkm_device *device, u32 *out_active_mask,
			int *out_head, u32 *out_pclk_khz,
			u32 *out_hdisp, u32 *out_vdisp, u32 *out_hz)
{
	u32 pmask, active_mask = 0;
	u32 hdisp = 0, vdisp = 0, hz_sel = 0;
	int head, active_head = -1;

	pmask = nvkm_rd32(device, 0x612004) & 0x0000000f;
	for (head = 0; head < 4; head++) {
		u32 hoff = head * 0x300;
		u32 hz, hvtotal, hvblanke, hvblanks;
		u32 htotal, vtotal, hblanke, vblanke, hblanks, vblanks;

		if (!(pmask & BIT(head)))
			continue;

		hz = nvkm_rd32(device, 0x640450 + hoff);
		hvtotal = nvkm_rd32(device, 0x640414 + hoff);
		hvblanke = nvkm_rd32(device, 0x64041c + hoff);
		hvblanks = nvkm_rd32(device, 0x640420 + hoff);

		htotal = hvtotal & 0xffff;
		vtotal = (hvtotal >> 16) & 0xffff;
		hblanke = hvblanke & 0xffff;
		vblanke = (hvblanke >> 16) & 0xffff;
		hblanks = hvblanks & 0xffff;
		vblanks = (hvblanks >> 16) & 0xffff;

		if (!hz || !htotal || !vtotal ||
		    hblanks <= hblanke || vblanks <= vblanke)
			continue;

		active_mask |= BIT(head);
		if (active_head < 0) {
			active_head = head;
			hdisp = hblanks - hblanke;
			vdisp = vblanks - vblanke;
			hz_sel = hz;
		}
	}

	if (out_active_mask)
		*out_active_mask = active_mask;
	if (out_head)
		*out_head = active_head;
	if (out_pclk_khz)
		*out_pclk_khz = hz_sel / 1000U;
	if (out_hdisp)
		*out_hdisp = hdisp;
	if (out_vdisp)
		*out_vdisp = vdisp;
	if (out_hz)
		*out_hz = hz_sel;

	/* Headless / DPMS off needs no per-head scanout watermarks. */
	if (active_mask == 0)
		return true;

	/*
	 * Single active head on any head (0..3) scales dynamically via the
	 * verified 390.157 ISOHUB/IMP formulas.  Multi-head mempool
	 * partitioning is not yet wired, so skip MS ELPG safely if >1 head.
	 */
	return hweight32(active_mask) == 1 && hz_sel >= 1000U;
}

static void
gk104_pmu_ms_calc_wm(struct nvkm_device *device, int head, u32 pclk_khz,
		     struct gk104_pmu_ms_wm *wm)
{
	u32 off = head * 0x800;
	u32 blocks, min_blocks = 221U; /* _nv010345rm: 0xdd */
	u64 base_px;

	/*
	 * Exact NVIDIA 390.157 GK104 ISOHUB/IMP math (verified bit-for-bit
	 * against K3100M mmiotrace_new2.log @ 1920x1080, 152840 kHz, 756 blks):
	 *   0x625260 = (blocks * 1000) >> 10              (_nv023567rm)
	 *   0x62525c = 0x40000000 | ((221 * 1000) >> 10)  (_nv023567rm/_nv010345rm)
	 *   0x62523c = 0x20000000 | ceil(27.8us * pclk)   (_nv023467rm/_nv023589rm)
	 *   0x625240 = base_px + ceil(125us * pclk)       (_nv023369rm/_nv023589rm)
	 *   0x625244 = r240    + ceil(200us * pclk)       (_nv023369rm/_nv023589rm)
	 *   0x625230 = base_px + ceil(188.615us * pclk)   (_nv023367rm/_nv023416rm)
	 *   0x625248 = ceil(37.5us * pclk)                (_nv023360rm/_nv023565rm)
	 */
	blocks = nvkm_rd32(device, 0x62c03c + off) & 0x00000fff;
	if (!blocks)
		blocks = 0x000002f4;
	else if (blocks < min_blocks)
		blocks = min_blocks + 10U;

	wm->r260 = (blocks * 1000U) >> 10;
	wm->r25c = 0x40000000 | ((min_blocks * 1000U) >> 10);

	base_px = DIV_ROUND_UP_ULL(27800ULL * pclk_khz, 1000000ULL);
	wm->r23c = 0x20000000 | (u32)(base_px & 0x1fffffff);
	wm->r240 = (u32)((base_px +
			  DIV_ROUND_UP_ULL(125ULL * pclk_khz, 1000ULL)) &
			 0x1fffffff);
	wm->r244 = (u32)((wm->r240 +
			  DIV_ROUND_UP_ULL(200ULL * pclk_khz, 1000ULL)) &
			 0x1fffffff);
	wm->r230 = (u32)((base_px +
			  DIV_ROUND_UP_ULL(188615ULL * pclk_khz, 1000000ULL)) &
			 0x1fffffff);
	wm->r248 = (u32)(DIV_ROUND_UP_ULL(37500ULL * pclk_khz, 1000000ULL) &
			 0x1fffffff);
}

static void
gk104_pmu_ms_isohub_prog(struct nvkm_device *device, u32 active_mask,
			 int active_head, u32 pclk_khz)
{
	struct gk104_pmu_ms_wm wm;
	u32 off;
	int head;

	if (active_mask == 0 || active_head < 0) {
		for (head = 0; head < 4; head++) {
			off = head * 0x800;
			nvkm_wr32(device, 0x62522c + off, 0x00000000);
			nvkm_wr32(device, 0x625248 + off, 0x00000000);
		}
		nvkm_mask(device, 0x625008, 0x00000002, 0x00000002);
		nvkm_mask(device, 0x625008, 0x00000002, 0x00000000);
		return;
	}

	gk104_pmu_ms_calc_wm(device, active_head, pclk_khz, &wm);
	off = active_head * 0x800;

	if (!(nvkm_rd32(device, 0x62c03c + off) & 0x00000fff))
		nvkm_wr32(device, 0x62c03c + off, 0x000002f4);

	nvkm_wr32(device, 0x625260 + off, wm.r260);
	nvkm_wr32(device, 0x62525c + off, wm.r25c);
	nvkm_wr32(device, 0x625230 + off, wm.r230);
	for (head = 0; head < 4; head++)
		nvkm_wr32(device, 0x62522c + head * 0x800,
			  head == active_head ? 0xa0000001 : 0x00000000);

	/* Latch DMI/ASR settings (0x625008 bit 1 pulse). */
	nvkm_mask(device, 0x625008, 0x00000002, 0x00000002);
	nvkm_mask(device, 0x625008, 0x00000002, 0x00000000);

	for (head = 0; head < 4; head++)
		nvkm_wr32(device, 0x625248 + head * 0x800,
			  head == active_head ? (0x20000000 | wm.r248) :
						0x00000000);
}

static void
gk104_pmu_ms_pxbar_set(struct nvkm_device *device, bool enable)
{
	static const u32 regs[] = {
		0x13c1d4, 0x13c154, 0x13c0d4, 0x13c054,
		0x13c844, 0x13ec14,
	};
	u32 val = enable ? 0x00000001 : 0x00000000;
	int i;

	for (i = 0; i < ARRAY_SIZE(regs); i++)
		nvkm_mask(device, regs[i], 0x00000001, val);

	if (!enable) {
		/* Clear extra registers 390.157 clears on MCLK switch. */
		nvkm_wr32(device, 0x13b0d4, 0x00000000);
		nvkm_wr32(device, 0x13b054, 0x00000000);
		nvkm_wr32(device, 0x13e054, 0x00000000);
		nvkm_wr32(device, 0x13e014, 0x00000000);
	}
}

static bool
gk104_pmu_ms_gate(struct nvkm_device *device, bool enable, bool full)
{
	int head;

	if (enable) {
		u32 active_mask = 0, pclk_khz = 0;
		int active_head = -1;

		if (!gk104_pmu_ms_scan_heads(device, &active_mask, &active_head,
					     &pclk_khz, NULL, NULL, NULL))
			return false;

		gk104_pmu_ms_pxbar_set(device, true);
		if (active_mask && active_head >= 0) {
			struct gk104_pmu_ms_wm wm;
			u32 off = active_head * 0x800;

			gk104_pmu_ms_calc_wm(device, active_head, pclk_khz,
					     &wm);
			if (nvkm_rd32(device, 0x62522c + off) != 0xa0000001 ||
			    nvkm_rd32(device, 0x625230 + off) != wm.r230)
				gk104_pmu_ms_isohub_prog(device, active_mask,
							 active_head, pclk_khz);

			for (head = 0; head < 4; head++) {
				u32 hoff = head * 0x800;

				if (head == active_head) {
					nvkm_wr32(device, 0x62523c + hoff,
						  wm.r23c);
					nvkm_wr32(device, 0x625240 + hoff,
						  wm.r240);
					nvkm_wr32(device, 0x625244 + hoff,
						  wm.r244);
				} else {
					nvkm_wr32(device, 0x62523c + hoff, 0);
					nvkm_wr32(device, 0x625240 + hoff, 0);
					nvkm_wr32(device, 0x625244 + hoff, 0);
				}
			}
			nvkm_mask(device, 0x625248 + off,
				  0x20000000, 0x20000000);
		} else {
			for (head = 0; head < 4; head++) {
				u32 off = head * 0x800;

				nvkm_wr32(device, 0x62523c + off, 0x00000000);
				nvkm_wr32(device, 0x625240 + off, 0x00000000);
				nvkm_wr32(device, 0x625244 + off, 0x00000000);
				nvkm_mask(device, 0x625248 + off,
					  0x20000000, 0x00000000);
			}
		}
		nvkm_mask(device, 0x625008, 0x00000100, 0x00000100);
		return true;
	}

	nvkm_mask(device, 0x625008, 0x00000100, 0x00000000);
	for (head = 0; head < 4; head++) {
		u32 off = head * 0x800;

		nvkm_mask(device, 0x625248 + off, 0x20000000, 0x00000000);
		if (full) {
			nvkm_wr32(device, 0x62523c + off, 0x00000000);
			nvkm_wr32(device, 0x625240 + off, 0x00000000);
			nvkm_wr32(device, 0x625244 + off, 0x00000000);
		}
	}
	gk104_pmu_ms_pxbar_set(device, false);
	return true;
}

bool
nvkm_pmu_ms_dmi_armed(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device;
	struct gk104_pmu_ms_wm wm;
	u32 active_mask = 0, pclk_khz = 0;
	int active_head = -1;

	if (!pmu || !pmu->initmsg_received)
		return false;

	device = pmu->subdev.device;
	if (device->chipset < 0xe0)
		return false;

	if (!gk104_pmu_ms_scan_heads(device, &active_mask, &active_head,
				     &pclk_khz, NULL, NULL, NULL))
		return false;

	if (active_mask != BIT(0) || active_head != 0)
		return false;

	/*
	 * PMU firmware SEQ op=0x14 (0x10200) polls Falcon I[0x7e8] bit 3;
	 * only use it when head 0 is the sole active head and its DMI
	 * registers match the live mode timing.
	 */
	gk104_pmu_ms_calc_wm(device, 0, pclk_khz, &wm);
	return nvkm_rd32(device, 0x62522c) == 0xa0000001 &&
	       nvkm_rd32(device, 0x625230) == wm.r230;
}

int
nvkm_pmu_pg_enable(struct nvkm_pmu *pmu, u8 engine_id, bool enable)
{
	struct nvkm_device *device;
	bool *enabled;
	u32 *disallow;
	int ret = 0;

	if (!pmu)
		return 0;

	device = pmu->subdev.device;
	mutex_lock(&pmu->pg_mutex);
	if (!nvkm_pmu_elpg_enabled(pmu) ||
	    !gk104_pmu_pg_engine_slot(pmu, engine_id, &enabled, &disallow)) {
		mutex_unlock(&pmu->pg_mutex);
		return 0;
	}

	if (enable && !*enabled) {
		if (!*disallow) {
			if (engine_id == GK104_PMU_PG_ENGINE_MS &&
			    !gk104_pmu_ms_gate(device, true, false)) {
				mutex_unlock(&pmu->pg_mutex);
				return -EOPNOTSUPP;
			}
			ret = nvkm_pmu_pg_cmd(pmu, engine_id,
					      GK104_PMU_PG_MSG_ALLOW);
			if (ret && engine_id == GK104_PMU_PG_ENGINE_MS)
				gk104_pmu_ms_gate(device, false, false);
		}
		if (!ret)
			*enabled = true;
	} else if (!enable && *enabled) {
		if (!*disallow) {
			ret = nvkm_pmu_pg_cmd(pmu, engine_id,
					      GK104_PMU_PG_MSG_DISALLOW);
			if (engine_id == GK104_PMU_PG_ENGINE_MS)
				gk104_pmu_ms_gate(device, false, false);
		}
		*enabled = false;
	}
	mutex_unlock(&pmu->pg_mutex);
	return ret;
}

int
nvkm_pmu_pg_disallow(struct nvkm_pmu *pmu, u8 engine_id)
{
	struct nvkm_device *device;
	bool *enabled;
	u32 *disallow;
	int ret = 0;

	if (!pmu)
		return 0;

	device = pmu->subdev.device;
	mutex_lock(&pmu->pg_mutex);
	if (!nvkm_pmu_elpg_enabled(pmu) ||
	    !gk104_pmu_pg_engine_slot(pmu, engine_id, &enabled, &disallow)) {
		mutex_unlock(&pmu->pg_mutex);
		return 0;
	}

	if (*disallow == 0 && *enabled) {
		ret = nvkm_pmu_pg_cmd(pmu, engine_id, GK104_PMU_PG_MSG_DISALLOW);
		if (ret) {
			mutex_unlock(&pmu->pg_mutex);
			return ret;
		}
		if (engine_id == GK104_PMU_PG_ENGINE_MS)
			gk104_pmu_ms_gate(device, false, true);
	}
	(*disallow)++;
	mutex_unlock(&pmu->pg_mutex);
	return 0;
}

int
nvkm_pmu_pg_allow(struct nvkm_pmu *pmu, u8 engine_id)
{
	struct nvkm_device *device;
	bool *enabled;
	u32 *disallow;
	int ret = 0;

	if (!pmu)
		return 0;

	device = pmu->subdev.device;
	mutex_lock(&pmu->pg_mutex);
	if (!nvkm_pmu_elpg_enabled(pmu) ||
	    !gk104_pmu_pg_engine_slot(pmu, engine_id, &enabled, &disallow)) {
		mutex_unlock(&pmu->pg_mutex);
		return 0;
	}

	if (WARN_ON(!*disallow)) {
		mutex_unlock(&pmu->pg_mutex);
		return 0;
	}

	if (--(*disallow) == 0 && *enabled) {
		if (engine_id == GK104_PMU_PG_ENGINE_MS &&
		    !gk104_pmu_ms_gate(device, true, false)) {
			mutex_unlock(&pmu->pg_mutex);
			return -EOPNOTSUPP;
		}
		ret = nvkm_pmu_pg_cmd(pmu, engine_id, GK104_PMU_PG_MSG_ALLOW);
		if (ret && engine_id == GK104_PMU_PG_ENGINE_MS)
			gk104_pmu_ms_gate(device, false, false);
	}

	mutex_unlock(&pmu->pg_mutex);
	return ret;
}

void
nvkm_pmu_pg_stat_log(struct nvkm_pmu *pmu, u8 engine_id)
{
	u32 stat[16] = {};
	u16 off = 0;
	u8 size = 0;
	const char *name;

	if (!nvkm_pmu_elpg_enabled(pmu))
		return;

	switch (engine_id) {
	case GK104_PMU_PG_ENGINE_GR:
		off = pmu->pg.gr_stat_off;
		size = pmu->pg.gr_stat_size;
		name = "GR";
		break;
	case GK104_PMU_PG_ENGINE_MS:
		off = pmu->pg.ms_stat_off;
		size = pmu->pg.ms_stat_size;
		name = "MS";
		break;
	default:
		return;
	}

	if (!off || size < sizeof(stat))
		return;

	if (nvkm_falcon_pio_rd(&pmu->falcon, 0, DMEM, off, (u8 *)stat, 0,
			       sizeof(stat)))
		return;

	nvkm_info(&pmu->subdev,
		  "%s ELPG stats: entries=%u exits=%u avg_en=%uus avg_ex=%uus total_gated=%uus max_en=%uus max_ex=%uus\n",
		  name, stat[0], stat[1], stat[7], stat[8], stat[9],
		  stat[12], stat[13]);
}

int
nvkm_pmu_pg_ms_enable(struct nvkm_pmu *pmu, bool enable)
{
	struct nvkm_device *device;
	int ret = 0;

	if (!pmu)
		return 0;

	device = pmu->subdev.device;
	mutex_lock(&pmu->pg_mutex);
	if (enable) {
		u32 active_mask = 0, pclk_khz = 0, hdisp = 0, vdisp = 0, hz = 0;
		int active_head = -1;

		if (!nvkm_pmu_elpg_enabled(pmu)) {
			ret = -ENODEV;
			goto out;
		}
		if (pmu->pg.ms_enabled)
			goto out;

		if (!gk104_pmu_ms_scan_heads(device, &active_mask, &active_head,
					     &pclk_khz, &hdisp, &vdisp, &hz)) {
			nvkm_info(&pmu->subdev,
				  "MS ELPG skipped: unsupported display mode (mask=0x%x %ux%u %uHz)\n",
				  active_mask, hdisp, vdisp, hz);
			ret = -EOPNOTSUPP;
			goto out;
		}

		gk104_pmu_ms_isohub_prog(device, active_mask, active_head,
					 pclk_khz);
		if (!pmu->pg.ms_disallow &&
		    !gk104_pmu_ms_gate(device, true, false)) {
			ret = -EOPNOTSUPP;
			goto out;
		}

		ret = gk104_pmu_pg_aelpg(pmu, 8, GK104_PMU_PG_ENGINE_MS,
					 0x112f, 0);
		if (ret) {
			if (!pmu->pg.ms_disallow)
				gk104_pmu_ms_gate(device, false, true);
			goto out;
		}

		if (!pmu->pg.ms_disallow) {
			ret = nvkm_pmu_pg_cmd(pmu, GK104_PMU_PG_ENGINE_MS,
					      GK104_PMU_PG_MSG_ALLOW);
			if (ret) {
				gk104_pmu_ms_gate(device, false, true);
				gk104_pmu_pg_aelpg(pmu, 8,
						   GK104_PMU_PG_ENGINE_MS,
						   0x512f, 0);
				gk104_pmu_pg_aelpg(pmu, 8,
						   GK104_PMU_PG_ENGINE_MS,
						   0, 0);
				goto out;
			}
		}
		pmu->pg.ms_enabled = true;
	} else {
		if (!pmu->pg.ms_enabled)
			goto out;

		if (nvkm_pmu_elpg_enabled(pmu)) {
			nvkm_pmu_pg_stat_log(pmu, GK104_PMU_PG_ENGINE_MS);
			if (!pmu->pg.ms_disallow)
				ret = nvkm_pmu_pg_cmd(pmu,
						      GK104_PMU_PG_ENGINE_MS,
						      GK104_PMU_PG_MSG_DISALLOW);
			gk104_pmu_ms_gate(device, false, true);
			gk104_pmu_pg_aelpg(pmu, 8, GK104_PMU_PG_ENGINE_MS,
					   0x512f, 0);
			gk104_pmu_pg_aelpg(pmu, 8, GK104_PMU_PG_ENGINE_MS,
					   0, 0);
		} else {
			gk104_pmu_ms_gate(device, false, true);
		}
		pmu->pg.ms_enabled = false;
	}
out:
	mutex_unlock(&pmu->pg_mutex);
	return ret;
}

int
nvkm_pmu_pg_ms_pstate(struct nvkm_pmu *pmu, u32 mem_khz)
{
	bool want;

	if (!pmu || !nvkm_pmu_elpg_enabled(pmu))
		return 0;

	if (!nvkm_boolopt(pmu->subdev.device->cfgopt, "NvPmElpgMs", false))
		return 0;

	if (READ_ONCE(pmu->pg.ms_user_disabled))
		return 0;

	/*
	 * The GK104 ISOHUB MSCG watermarks (0x62523c/240/244) captured from
	 * NVIDIA 390.157 are for the low-MCLK idle state (P-state 0x07,
	 * 324 MHz; VBIOS memory frequency band 163-419 MHz).  Disable MS ELPG
	 * on higher MCLK P-states (0x0a/0x0f), matching 390.157 traces, and
	 * re-enable it automatically when returning to low MCLK.
	 */
	want = (mem_khz > 0 && mem_khz <= 420000);
	return nvkm_pmu_pg_ms_enable(pmu, want);
}

int
nvkm_pmu_pg_info(struct nvkm_pmu *pmu, u8 engine_id,
		 struct nvkm_pmu_pg_info *info)
{
	struct nvkm_device *device;
	u32 idlefilth_reg;

	if (!pmu || !info)
		return -EINVAL;

	memset(info, 0, sizeof(*info));
	device = pmu->subdev.device;

	mutex_lock(&pmu->pg_mutex);
	if (!nvkm_pmu_elpg_enabled(pmu)) {
		mutex_unlock(&pmu->pg_mutex);
		return -ENODEV;
	}

	info->elpg = true;
	switch (engine_id) {
	case GK104_PMU_PG_ENGINE_GR:
		info->enabled = pmu->pg.gr_enabled;
		info->dbg_hold = pmu->pg.gr_dbg_hold;
		info->disallow = pmu->pg.gr_disallow;
		info->stat_off = pmu->pg.gr_stat_off;
		info->stat_size = pmu->pg.gr_stat_size;
		idlefilth_reg = 0x10a6c0;
		break;
	case GK104_PMU_PG_ENGINE_MS:
		info->enabled = pmu->pg.ms_enabled;
		info->disallow = pmu->pg.ms_disallow;
		info->stat_off = pmu->pg.ms_stat_off;
		info->stat_size = pmu->pg.ms_stat_size;
		idlefilth_reg = 0x10a6d0;
		break;
	default:
		mutex_unlock(&pmu->pg_mutex);
		return -EINVAL;
	}

	info->idlefilth = nvkm_rd32(device, idlefilth_reg);
	if (info->stat_off && info->stat_size >= sizeof(info->stat) &&
	    !nvkm_falcon_pio_rd(&pmu->falcon, 0, DMEM, info->stat_off,
				(u8 *)info->stat, 0, sizeof(info->stat)))
		info->stat_valid = true;

	mutex_unlock(&pmu->pg_mutex);
	return 0;
}

int
nvkm_pmu_pg_dbg_set(struct nvkm_pmu *pmu, u8 engine_id, bool enable)
{
	int ret = 0;

	if (!pmu)
		return -ENODEV;

	if (engine_id == GK104_PMU_PG_ENGINE_MS) {
		WRITE_ONCE(pmu->pg.ms_user_disabled, !enable);
		return nvkm_pmu_pg_ms_enable(pmu, enable);
	}

	if (engine_id != GK104_PMU_PG_ENGINE_GR)
		return -EINVAL;

	mutex_lock(&pmu->pg_mutex);
	if (!nvkm_pmu_elpg_enabled(pmu)) {
		ret = -ENODEV;
		goto out;
	}

	if (!enable) {
		if (pmu->pg.gr_dbg_hold)
			goto out;
		if (pmu->pg.gr_disallow == 0 && pmu->pg.gr_enabled) {
			ret = nvkm_pmu_pg_cmd(pmu, GK104_PMU_PG_ENGINE_GR,
					      GK104_PMU_PG_MSG_DISALLOW);
			if (ret)
				goto out;
		}
		pmu->pg.gr_disallow++;
		pmu->pg.gr_dbg_hold = true;
	} else {
		if (!pmu->pg.gr_dbg_hold)
			goto out;
		if (WARN_ON(!pmu->pg.gr_disallow)) {
			pmu->pg.gr_dbg_hold = false;
			goto out;
		}
		if (--pmu->pg.gr_disallow == 0 && pmu->pg.gr_enabled) {
			ret = nvkm_pmu_pg_cmd(pmu, GK104_PMU_PG_ENGINE_GR,
					      GK104_PMU_PG_MSG_ALLOW);
			if (ret) {
				pmu->pg.gr_disallow++;
				goto out;
			}
		}
		pmu->pg.gr_dbg_hold = false;
	}
out:
	mutex_unlock(&pmu->pg_mutex);
	return ret;
}

static void
gk104_pmu_idle_counters_init(struct nvkm_device *device)
{
	/* Configure PMU idle counters used by ELPG/AELPG and PERFMON. */
	nvkm_wr32(device, 0x10a504, 0x00000020);
	nvkm_mask(device, 0x10a50c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a514, 0x00020070);
	nvkm_mask(device, 0x10a51c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a534, 0x00380001);
	nvkm_mask(device, 0x10a53c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a544, 0x00000080);
	nvkm_mask(device, 0x10a54c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a554, 0x20000000);
	nvkm_mask(device, 0x10a55c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a564, 0x00020000);
	nvkm_mask(device, 0x10a56c, 0x00000003, 0x00000002);
	nvkm_mask(device, 0x10a57c, 0x00000003, 0x00000003);
}

#define GK104_PMU_UNIT_PERFMON		0x11
#define GK104_PMU_PERFMON_CMD_INIT	0x00
#define GK104_PMU_PERFMON_CMD_DEINIT	0x01
#define GK104_PMU_PERFMON_CMD_STOP	0x03
#define GK104_PMU_PERFMON_CMD_QUERY	0x04
#define GK104_PMU_PERFMON_SENSORS	7

struct gk104_pmu_dmem_rpc_cmd {
	struct nvfw_falcon_cmd hdr;
	u16 dmem_flags;
	u16 dmem_size;
	u32 dmem_off;
};

struct gk104_pmu_perfmon_sensor {
	u8 counter_id;
	u8 flags;
	u16 sensor_flags;
	u32 param0;
	u32 param1;
};

struct gk104_pmu_perfmon_init_rpc {
	u8 unit_id;
	u8 cmd_id;
	u8 flags;
	u8 pad;
	u32 reserved[2];
	u32 sample_period_us;
	u8 to_decrease_count;
	u8 base_counter_id;
	u8 samples_in_moving_avg;
	u8 num_sensors;
	struct gk104_pmu_perfmon_sensor sensors[12];
};

struct gk104_pmu_perfmon_query_rpc {
	u8 unit_id;
	u8 cmd_id;
	u8 flags;
	u8 pad;
	u32 reserved[2];
	u16 samples[12];
};

static int
gk104_pmu_perfmon_event(struct nvkm_pmu *pmu, struct nvfw_falcon_msg *hdr)
{
	u8 *raw = (u8 *)hdr;

	if (hdr->size < 8)
		return 0;

	switch (raw[4]) {
	case 0x02:
		complete_all(&pmu->perfmon.init_done);
		break;
	case 0x00:
	case 0x01:
		WRITE_ONCE(pmu->perfmon.last_dir, raw[4]);
		WRITE_ONCE(pmu->perfmon.last_group, raw[6]);
		WRITE_ONCE(pmu->perfmon.last_pct, raw[7]);
		pmu->perfmon.events++;
		break;
	default:
		break;
	}
	return 0;
}

static int
gk104_pmu_fw_event(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct nvkm_pmu *pmu = priv;

	switch (hdr->unit_id) {
	case GK104_PMU_UNIT_PG:
		return gk104_pmu_pg_event(pmu, hdr);
	case GK104_PMU_UNIT_PERFMON:
		return gk104_pmu_perfmon_event(pmu, hdr);
	default:
		return 0;
	}
}

static int
gk104_pmu_perfmon_rpc(struct nvkm_pmu *pmu, void *payload, u16 size, u16 flags)
{
	struct gk104_pmu_dmem_rpc_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PERFMON,
		.hdr.size = sizeof(cmd),
		.dmem_flags = flags,
		.dmem_size = size,
		.dmem_off = pmu->sw_area_base,
	};
	int ret;

	if (!pmu->sw_area_base || pmu->sw_area_size < size)
		return -ENOSPC;

	mutex_lock(&pmu->seq_mutex);
	if (!READ_ONCE(pmu->initmsg_received) || !pmu->lpq) {
		mutex_unlock(&pmu->seq_mutex);
		return -ENODEV;
	}

	ret = nvkm_falcon_pio_wr(&pmu->falcon, payload, 0, 0, DMEM,
				 pmu->sw_area_base, size, 0, false);
	if (ret) {
		mutex_unlock(&pmu->seq_mutex);
		return ret;
	}

	ret = nvkm_falcon_cmdq_send(pmu->lpq, &cmd.hdr, gk104_pmu_pg_cb,
				    pmu, msecs_to_jiffies(1000));
	if (!ret && !(flags & 0x0200))
		ret = nvkm_falcon_pio_rd(&pmu->falcon, 0, DMEM,
					 pmu->sw_area_base, payload, 0, size);
	mutex_unlock(&pmu->seq_mutex);
	return ret;
}

static int
gk104_pmu_perfmon_init(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	struct gk104_pmu_perfmon_init_rpc req = {
		.unit_id = GK104_PMU_UNIT_PERFMON,
		.cmd_id = GK104_PMU_PERFMON_CMD_INIT,
		.flags = 0x02,
		.sample_period_us = 167000,
		.to_decrease_count = 15,
		.base_counter_id = 7,
		.samples_in_moving_avg = 17,
		.num_sensors = GK104_PMU_PERFMON_SENSORS,
		.sensors = {
			{ .counter_id = 0, .flags = 0, .sensor_flags = 0x0021 },
			{ .counter_id = 1, .flags = 0, .sensor_flags = 0x0001 },
			{ .counter_id = 3, .flags = 1, .sensor_flags = 0x0004 },
			{ .counter_id = 4, .flags = 0, .sensor_flags = 0x0008 },
			{ .counter_id = 5, .flags = 0, .sensor_flags = 0x0000 },
			{ .counter_id = 6, .flags = 0, .sensor_flags = 0x0011 },
			{ .counter_id = 2, .flags = 0, .sensor_flags = 0x0000,
			  .param0 = 0x27102710 },
		},
	};
	int ret;

	if (!READ_ONCE(pmu->pg.elpg))
		gk104_pmu_idle_counters_init(device);

	/*
	 * Separate VDEC (slot 1), CE0|1|2 (slot 2), and GR (slot 3) inside
	 * hardware PERFMON counters. Slot 2 is unused by NVIDIA's PERFMON
	 * table, and VENC is already dedicated in slot 6.
	 */
	nvkm_wr32(device, 0x10a514, 0x00000070);
	nvkm_wr32(device, 0x10a524, 0x00380000);
	nvkm_mask(device, 0x10a52c, 0x00000003, 0x00000002);
	nvkm_wr32(device, 0x10a534, 0x00000001);

	reinit_completion(&pmu->perfmon.init_done);
	ret = gk104_pmu_perfmon_rpc(pmu, &req, sizeof(req), 0x0280);
	if (ret)
		return ret;

	if (!wait_for_completion_timeout(&pmu->perfmon.init_done,
					 msecs_to_jiffies(1000)))
		return -ETIMEDOUT;

	if (!READ_ONCE(pmu->initmsg_received))
		return -EIO;

	WRITE_ONCE(pmu->perfmon.enabled, true);
	nvkm_info(subdev, "PMU PERFMON initialized (%u sensors, %uus period)\n",
		  GK104_PMU_PERFMON_SENSORS, req.sample_period_us);
	return 0;
}

static void
gk104_pmu_perfmon_fini(struct nvkm_pmu *pmu)
{
	u32 deinit[3] = { 0x00020111, 0, 0 };

	if (!READ_ONCE(pmu->perfmon.enabled))
		return;

	WRITE_ONCE(pmu->perfmon.enabled, false);
	if (READ_ONCE(pmu->initmsg_received))
		gk104_pmu_perfmon_rpc(pmu, deinit, sizeof(deinit), 0x0280);
}

int
nvkm_pmu_perfmon_query(struct nvkm_pmu *pmu, u16 samples[7], u32 *events,
		       u8 *last_dir, u8 *last_group, u8 *last_pct)
{
	struct gk104_pmu_perfmon_query_rpc req = {
		.unit_id = GK104_PMU_UNIT_PERFMON,
		.cmd_id = GK104_PMU_PERFMON_CMD_QUERY,
	};
	int ret;

	if (!pmu || !READ_ONCE(pmu->perfmon.enabled))
		return -ENODEV;

	ret = gk104_pmu_perfmon_rpc(pmu, &req, sizeof(req), 0x0080);
	if (ret)
		return ret;

	if (samples)
		memcpy(samples, req.samples, sizeof(u16) * GK104_PMU_PERFMON_SENSORS);
	if (events)
		*events = READ_ONCE(pmu->perfmon.events);
	if (last_dir)
		*last_dir = READ_ONCE(pmu->perfmon.last_dir);
	if (last_group)
		*last_group = READ_ONCE(pmu->perfmon.last_group);
	if (last_pct)
		*last_pct = READ_ONCE(pmu->perfmon.last_pct);
	return 0;
}

static int
gk104_pmu_pg_init(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	bool ms_elpg = nvkm_boolopt(device->cfgopt, "NvPmElpgMs", false);
	int ret;

	ret = gk104_pmu_pg_aelpg(pmu, 5, 2, 0, 0);
	if (ret)
		return ret;
	ret = gk104_pmu_pg_aelpg(pmu, 0, 0x3ee6, 0, 0);
	if (ret)
		return ret;

	ret = nvkm_pmu_pg_cmd(pmu, GK104_PMU_PG_ENGINE_GR, GK104_PMU_PG_MSG_INIT);
	if (ret)
		return ret;
	ret = gk104_pmu_pg_stat(pmu, GK104_PMU_PG_ENGINE_GR,
				&pmu->pg.gr_stat_size, &pmu->pg.gr_stat_off);
	if (ret)
		return ret;

	nvkm_wr32(device, 0x10a6c0, 0x015a11c0);
	nvkm_wr32(device, 0x10a6e8, 0x134fd900);

	ret = gk104_pmu_pg_aelpg(pmu, 8, GK104_PMU_PG_ENGINE_GR, 0x3ee6, 0);
	if (ret)
		return ret;
	ret = gk104_pmu_pg_aelpg(pmu, 1, 0, 0, 0x512f);
	if (ret)
		return ret;

	ret = nvkm_pmu_pg_cmd(pmu, GK104_PMU_PG_ENGINE_MS, GK104_PMU_PG_MSG_INIT);
	if (ret)
		return ret;
	ret = gk104_pmu_pg_stat(pmu, GK104_PMU_PG_ENGINE_MS,
				&pmu->pg.ms_stat_size, &pmu->pg.ms_stat_off);
	if (ret)
		return ret;

	nvkm_wr32(device, 0x10a6d0, 0x00007e90);
	nvkm_wr32(device, 0x10a6f8, 0x134fd900);

	if (!ms_elpg) {
		ret = gk104_pmu_pg_aelpg(pmu, 8, GK104_PMU_PG_ENGINE_MS,
					 0x112f, 0);
		if (ret)
			return ret;
	}

	gk104_pmu_idle_counters_init(device);

	WRITE_ONCE(pmu->pg.elpg, true);
	nvkm_info(subdev, "PMU ELPG initialized (GR stat 0x%04x/%u, MS stat 0x%04x/%u)\n",
		  pmu->pg.gr_stat_off, pmu->pg.gr_stat_size,
		  pmu->pg.ms_stat_off, pmu->pg.ms_stat_size);

	if (ms_elpg && !READ_ONCE(pmu->pg.ms_user_disabled)) {
		ret = nvkm_pmu_pg_ms_enable(pmu, true);
		if (ret && ret != -EOPNOTSUPP)
			nvkm_warn(subdev, "PMU MS ELPG enable failed (%d)\n", ret);
		else if (!ret)
			nvkm_info(subdev, "PMU MS ELPG enabled (stat 0x%04x/%u)\n",
				  pmu->pg.ms_stat_off, pmu->pg.ms_stat_size);
	}
	return 0;
}

static void
gk104_pmu_fw_fini(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;

	gk104_pmu_perfmon_fini(pmu);
	if (READ_ONCE(pmu->pg.elpg)) {
		nvkm_pmu_pg_ms_enable(pmu, false);
		nvkm_pmu_pg_stat_log(pmu, GK104_PMU_PG_ENGINE_GR);
		nvkm_wr32(device, 0x10a8f0, 0x00000d00);
		WRITE_ONCE(pmu->pg.gr_dbg_hold, false);
		WRITE_ONCE(pmu->pg.elpg, false);
	}
	nvkm_wr32(device, 0x10a014, 0x0000ffff);
	flush_work(&pmu->recv.work);
	nvkm_falcon_msgq_set_event(pmu->msgq, NULL, NULL);
	nvkm_falcon_cmdq_fini(pmu->lpq);
	nvkm_falcon_cmdq_fini(pmu->hpq);
	complete_all(&pmu->pg.disallow_done[0]);
	complete_all(&pmu->pg.disallow_done[1]);
	complete_all(&pmu->perfmon.init_done);
	pmu->sw_area_base = 0;
	pmu->sw_area_size = 0;
	WRITE_ONCE(pmu->initmsg_received, false);
}

static void
gk104_pmu_fw_dump_tracepc(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	u32 tidx = nvkm_rd32(device, 0x10a148);
	u32 sp, nr = (tidx >> 16) & 0xff;

	for (sp = 0; sp < min_t(u32, nr, 8); sp++) {
		nvkm_wr32(device, 0x10a148, sp);
		nvkm_error(subdev, "PMU TRACEPC[%u] = %08x\n",
			   sp, nvkm_rd32(device, 0x10a14c));
	}
}

static void
gk104_pmu_fw_intr(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	u32 disp = nvkm_rd32(device, 0x10a01c);
	u32 mask = nvkm_rd32(device, 0x10a018);
	u32 intr = nvkm_rd32(device, 0x10a008) & mask & disp & ~(disp >> 16);

	if (intr & 0x00000040) {
		nvkm_wr32(device, 0x10a004, 0x00000040);
		if (READ_ONCE(pmu->initmsg_received))
			schedule_work(&pmu->recv.work);
		intr &= ~0x00000040;
	}

	if (intr & 0x00000020) {
		nvkm_error(subdev, "external PMU exterr (cpuctl=%08x)\n",
			   nvkm_rd32(device, 0x10a100));
		gk104_pmu_fw_dump_tracepc(pmu);
		WRITE_ONCE(pmu->pg.gr_dbg_hold, false);
		WRITE_ONCE(pmu->pg.ms_enabled, false);
		WRITE_ONCE(pmu->pg.gr_enabled, false);
		WRITE_ONCE(pmu->pg.elpg, false);
		WRITE_ONCE(pmu->perfmon.enabled, false);
		WRITE_ONCE(pmu->initmsg_received, false);
		complete_all(&pmu->pg.disallow_done[0]);
		complete_all(&pmu->pg.disallow_done[1]);
		complete_all(&pmu->perfmon.init_done);
		nvkm_wr32(device, 0x10a004, 0x00000020);
		intr &= ~0x00000020;
	}

	if (intr & 0x00000010) {
		nvkm_error(subdev, "external PMU halted (cpuctl=%08x)\n",
			   nvkm_rd32(device, 0x10a100));
		gk104_pmu_fw_dump_tracepc(pmu);
		WRITE_ONCE(pmu->pg.gr_dbg_hold, false);
		WRITE_ONCE(pmu->pg.ms_enabled, false);
		WRITE_ONCE(pmu->pg.gr_enabled, false);
		WRITE_ONCE(pmu->pg.elpg, false);
		WRITE_ONCE(pmu->perfmon.enabled, false);
		WRITE_ONCE(pmu->initmsg_received, false);
		complete_all(&pmu->pg.disallow_done[0]);
		complete_all(&pmu->pg.disallow_done[1]);
		complete_all(&pmu->perfmon.init_done);
		nvkm_wr32(device, 0x10a004, 0x00000010);
		intr &= ~0x00000010;
	}

	if (intr) {
		nvkm_debug(subdev, "pmu intr %08x\n", intr);
		nvkm_wr32(device, 0x10a004, intr);
	}
}

static void
gk104_pmu_fw_recv(struct nvkm_pmu *pmu)
{
	if (!pmu->initmsg_received)
		return;
	nvkm_falcon_msgq_recv(pmu->msgq);
}

static const struct nvkm_falcon_func
gk104_pmu_fw_flcn = {
	.imem_pio = &gm200_flcn_imem_pio,
	.dmem_pio = &gm200_flcn_dmem_pio,
	.start = nvkm_falcon_v1_start,
	.cmdq = { 0x4a0, 0x4b0, 4 },
	.msgq = { 0x4c8, 0x4cc, 0 },
};

static int
gk104_pmu_load(struct nvkm_pmu *pmu, int ver, const struct nvkm_pmu_fwif *fwif)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	const struct firmware *fw;
	int ret;

	if (device->chipset != 0xe4 ||
	    !nvkm_boolopt(device->cfgopt, "NvPmuUseFW", false))
		return -EINVAL;

	ret = nvkm_firmware_get(subdev, "pmu/image", 0, &fw);
	if (ret) {
		nvkm_warn(subdev, "unable to load external PMU firmware (%d), falling back\n", ret);
		return ret;
	}

	if (fw->size != GK104_PMU_FW_SIZE) {
		nvkm_warn(subdev, "unexpected PMU firmware size %zu (expected %u), falling back\n",
			  fw->size, GK104_PMU_FW_SIZE);
		nvkm_firmware_put(fw);
		return -EINVAL;
	}

	pmu->img = kmemdup(fw->data, fw->size, GFP_KERNEL);
	pmu->img_size = fw->size;
	nvkm_firmware_put(fw);
	if (!pmu->img)
		return -ENOMEM;

	return 0;
}

static const struct nvkm_pmu_func
gk104_pmu_fw = {
	.flcn = &gk104_pmu_fw_flcn,
	.enabled = gf100_pmu_enabled,
	.reset = gf100_pmu_reset,
	.init = gk104_pmu_fw_init,
	.fini = gk104_pmu_fw_fini,
	.intr = gk104_pmu_fw_intr,
	.recv = gk104_pmu_fw_recv,
	.pgob = gk104_pmu_pgob,
};

static const struct nvkm_pmu_fwif
gk104_pmu_fwif[] = {
	{  0, gk104_pmu_load, &gk104_pmu_fw },
	{ -1, gf100_pmu_nofw, &gk104_pmu },
	{}
};

int
gk104_pmu_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
	      struct nvkm_pmu **ppmu)
{
	return nvkm_pmu_new_(gk104_pmu_fwif, device, type, inst, ppmu);
}

MODULE_FIRMWARE("nvidia/gk104/pmu/image.bin");
