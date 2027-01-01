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

#include <core/firmware.h>
#include <core/memory.h>
#include <core/option.h>
#include <subdev/fuse.h>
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

static int
gk104_pmu_fw_fallback(struct nvkm_pmu *pmu, const char *reason, int err)
{
	nvkm_error(&pmu->subdev, "external PMU %s (%d), falling back to default\n",
		   reason, err);
	gf100_pmu_reset(pmu);
	nvkm_memory_unref(&pmu->img_mem);
	kfree(pmu->img);
	pmu->img = NULL;
	pmu->img_size = 0;
	pmu->initmsg_received = false;
	pmu->sw_area_base = 0;
	pmu->sw_area_size = 0;
	pmu->falcon.func = gk104_pmu.flcn;
	pmu->func = &gk104_pmu;
	return gt215_pmu_init(pmu);
}

static int
gk104_pmu_fw_init(struct nvkm_pmu *pmu)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	struct nvkm_falcon *falcon = &pmu->falcon;
	struct flcn_bl_dmem_desc_v2 desc = {};
	struct gk104_pmu_args args = {};
	struct gk104_pmu_init_msg init = {};
	u32 ctx_dma, head, tail;
	u16 hpq_off, lpq_off, msgq_off;
	u64 img_addr;
	void *map;
	int ret;

	pmu->initmsg_received = false;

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
	pmu->sw_area_base = init.sw_managed_area_offset;
	pmu->sw_area_size = init.sw_managed_area_size;
	pmu->initmsg_received = true;

	nvkm_wr32(device, 0x10a010, 0x00000050);

	nvkm_info(subdev, "external PMU booted (ver 0x%08x, hpq 0x%04x, lpq 0x%04x, msgq 0x%04x, sw 0x%04x, route 0x%08x)\n",
		  GK104_PMU_OS_VERSION, hpq_off, lpq_off, msgq_off,
		  init.sw_managed_area_offset, nvkm_rd32(device, 0x10a01c));
	return 0;
}

#define GK104_PMU_UNIT_PG		0x03
#define GK104_PMU_PG_CMD_ELPG		0x00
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

static int
gk104_pmu_pg_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	return 0;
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

	if (!pmu || !pmu->initmsg_received || !pmu->hpq)
		return 0;

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr, gk104_pmu_pg_cb,
				     pmu, msecs_to_jiffies(1000));
}

static void
gk104_pmu_fw_fini(struct nvkm_pmu *pmu)
{
	nvkm_wr32(pmu->subdev.device, 0x10a014, 0x0000ffff);
	flush_work(&pmu->recv.work);
	nvkm_falcon_cmdq_fini(pmu->lpq);
	nvkm_falcon_cmdq_fini(pmu->hpq);
	pmu->sw_area_base = 0;
	pmu->sw_area_size = 0;
	pmu->initmsg_received = false;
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
		if (pmu->initmsg_received)
			schedule_work(&pmu->recv.work);
		nvkm_wr32(device, 0x10a004, 0x00000040);
		intr &= ~0x00000040;
	}

	if (intr & 0x00000010) {
		nvkm_error(subdev, "external PMU halted (cpuctl=%08x)\n",
			   nvkm_rd32(device, 0x10a100));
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
