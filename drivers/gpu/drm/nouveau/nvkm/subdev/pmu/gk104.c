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

#define GK104_PMU_FW_SIZE	0x1ce00
#define GK104_PMU_BOOT_VEC	0x5e00
#define GK104_PMU_BOOT_SIZE	0x0200
#define GK104_PMU_CODE_OFF	0x0200
#define GK104_PMU_CODE_RES_SIZE	0x2d40
#define GK104_PMU_DATA_OFF	0x17600
#define GK104_PMU_DATA_RES_SIZE	0x173c
#define GK104_PMU_ARGS_OFF	0x5fc4

#define GK104_PMU_UNIT_SEQ	0x02
#define GK104_PMU_SEQ_DMEM_OFF	0x5820
#define GK104_PMU_SEQ_DMEM_MAX	0x07a0

#define GK104_PMU_UNIT_PG	0x03
#define GK104_PMU_PG_CMD_ELPG	0x00
#define GK104_PMU_PG_CMD_BUF	0x01
#define GK104_PMU_PG_CMD_STAT	0x03
#define GK104_PMU_PG_CMD_AELPG	0x06
#define GK104_PMU_ELPG_INIT	0x00
#define GK104_PMU_ELPG_DISALLOW	0x01
#define GK104_PMU_ELPG_ALLOW	0x02

#define GK104_PMU_ARGS_SURF_SIZE	0x75b8
#define GK104_PMU_ARGS_SURF_DESC	0x010075b8
#define GK104_PMU_ENG_BUF1_OFF		0x8000
#define GK104_PMU_ENG_BUF1_SIZE		0x0200
#define GK104_PMU_ENG_BUF1_DESC		0x01000200
#define GK104_PMU_ENG_BUF2_OFF		0x9000
#define GK104_PMU_ENG_BUF2_SIZE		0x1200
#define GK104_PMU_ENG_BUF2_DESC		0x01001200
#define GK104_PMU_SURF_TOTAL		0xb000

struct gk104_pmu_init_msg {
	struct nvfw_falcon_msg hdr;
	u8 msg_type;
	u8 pad;
	u16 os_debug_entry_point;
	u32 raw[11];
} __packed;

struct gk104_pmu_pg_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 engine_id;
	u8 sub_cmd;
	u8 pad;
} __packed;

struct gk104_pmu_pg_buf_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 engine_id;
	u16 buf_idx;
	u32 dma_addr_lo;
	u32 dma_addr_hi;
	u32 mem_desc;
} __packed;

struct gk104_pmu_pg_aelpg_cmd {
	struct nvfw_falcon_cmd hdr;
	u8 cmd_type;
	u8 engine_id;
	u16 sub_cmd;
	u32 data[8];
} __packed;

struct gk104_pmu_pg_msg {
	struct nvfw_falcon_msg hdr;
	u32 msg;
	u32 val;
	u32 extra;
} __packed;

struct gk104_pmu_pg_event {
	struct nvfw_falcon_msg hdr;
	u8 status[3];
} __packed;

struct gk104_pmu_seq_cmd {
	struct nvfw_falcon_cmd hdr;
	u32 cmd_type;
	u32 script_size;
	u32 script_dmem;
	u32 zero0[3];
	u32 reg_size;
	u32 reg_dmem;
	u32 zero1[3];
} __packed;

static int
gk104_pmu_ext_seq_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	return (hdr->size == 12) ? 0 : -EIO;
}

static int
gk104_pmu_ext_seq_exec(struct nvkm_pmu *pmu, const u32 *script, u32 size_bytes)
{
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	struct gk104_pmu_seq_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_SEQ,
		.hdr.size = sizeof(cmd),
		.cmd_type = 0,
		.script_size = size_bytes,
		.script_dmem = GK104_PMU_SEQ_DMEM_OFF,
	};
	u32 i;
	int ret;

	if (!size_bytes || size_bytes > GK104_PMU_SEQ_DMEM_MAX)
		return -ENOSPC;

	if (nvkm_boolopt(device->cfgopt, "NvPmSeqDryRun", false)) {
		nvkm_info(subdev, "SEQ dry-run (%u bytes):\n", size_bytes);
		for (i = 0; i < size_bytes / 4; i++)
			nvkm_info(subdev, "  [%03x] %08x\n", i * 4, script[i]);
		return -EOPNOTSUPP;
	}

	if (!pmu->initmsg_received)
		return -EAGAIN;

	mutex_lock(&pmu->send.mutex);
	do {
		nvkm_wr32(device, 0x10a580, 0x00000003);
	} while (nvkm_rd32(device, 0x10a580) != 0x00000003);
	ret = nvkm_falcon_pio_wr(&pmu->falcon, (const u8 *)script, 0, 0, DMEM,
				 GK104_PMU_SEQ_DMEM_OFF, size_bytes, 0, false);
	nvkm_wr32(device, 0x10a580, 0x00000000);
	mutex_unlock(&pmu->send.mutex);
	if (ret)
		return ret;

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr,
				     gk104_pmu_ext_seq_cb, pmu,
				     msecs_to_jiffies(2000));
}

struct gk104_pmu_pg_reply_ctx {
	u8 cmd_type;
	u8 engine_id;
	u16 param;
};

static int
gk104_pmu_ext_pg_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct gk104_pmu_pg_reply_ctx *ctx = priv;
	u32 *words = (u32 *)(hdr + 1);

	switch (ctx->cmd_type) {
	case GK104_PMU_PG_CMD_AELPG:
		return (hdr->size == 4) ? 0 : -EIO;
	case GK104_PMU_PG_CMD_ELPG:
		if (hdr->size != 16)
			return -EIO;
		if ((words[0] & 0xff) != GK104_PMU_PG_CMD_ELPG ||
		    ((words[0] >> 16) & 0xff) != ctx->param)
			return -EIO;
		return 0;
	case GK104_PMU_PG_CMD_BUF:
		if (hdr->size != 8)
			return -EIO;
		if (words[0] != (((u32)ctx->param << 16) |
				 ((u32)ctx->engine_id << 8) |
				 GK104_PMU_PG_CMD_BUF))
			return -EIO;
		return 0;
	case GK104_PMU_PG_CMD_STAT:
		return (hdr->size == 12) ? 0 : -EIO;
	default:
		return -EINVAL;
	}
}

static void
gk104_pmu_ext_event(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct nvkm_pmu *pmu = priv;
	struct gk104_pmu_pg_event *ev =
		container_of(hdr, typeof(*ev), hdr);

	if (hdr->unit_id == GK104_PMU_UNIT_PG && hdr->size >= sizeof(*ev)) {
		u8 engine = ev->status[1];

		if (engine < ARRAY_SIZE(pmu->elpg.disallow_done))
			complete_all(&pmu->elpg.disallow_done[engine]);
	}
}

static int
gk104_pmu_ext_pg_cmd(struct nvkm_pmu *pmu, u8 cmd_type, u8 engine_id, u8 sub_cmd)
{
	struct gk104_pmu_pg_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = cmd_type,
		.engine_id = engine_id,
		.sub_cmd = sub_cmd,
	};
	struct gk104_pmu_pg_reply_ctx ctx = {
		.cmd_type = cmd_type,
		.engine_id = engine_id,
		.param = sub_cmd,
	};

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr,
				     gk104_pmu_ext_pg_cb, &ctx,
				     msecs_to_jiffies(2000));
}

static int
gk104_pmu_ext_pg_buf_load(struct nvkm_pmu *pmu, u8 engine_id, u16 buf_idx,
			  u64 addr, u32 mem_desc)
{
	struct gk104_pmu_pg_buf_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = GK104_PMU_PG_CMD_BUF,
		.engine_id = engine_id,
		.buf_idx = buf_idx,
		.dma_addr_lo = lower_32_bits(addr),
		.dma_addr_hi = upper_32_bits(addr),
		.mem_desc = mem_desc,
	};
	struct gk104_pmu_pg_reply_ctx ctx = {
		.cmd_type = GK104_PMU_PG_CMD_BUF,
		.engine_id = engine_id,
		.param = buf_idx,
	};

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr,
				     gk104_pmu_ext_pg_cb, &ctx,
				     msecs_to_jiffies(2000));
}

static int
gk104_pmu_ext_pg_aelpg(struct nvkm_pmu *pmu, u16 sub_cmd, u32 d0, u32 d1, u32 d2)
{
	struct gk104_pmu_pg_aelpg_cmd cmd = {
		.hdr.unit_id = GK104_PMU_UNIT_PG,
		.hdr.size = sizeof(cmd),
		.cmd_type = GK104_PMU_PG_CMD_AELPG,
		.engine_id = 0,
		.sub_cmd = sub_cmd,
		.data = { d0, d1, d2 },
	};
	struct gk104_pmu_pg_reply_ctx ctx = {
		.cmd_type = GK104_PMU_PG_CMD_AELPG,
	};

	return nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr,
				     gk104_pmu_ext_pg_cb, &ctx,
				     msecs_to_jiffies(2000));
}

static int
gk104_pmu_ext_elpg_allow(struct nvkm_pmu *pmu, int engine)
{
	return gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_ELPG, engine,
				    GK104_PMU_ELPG_ALLOW);
}

static int
gk104_pmu_ext_elpg_disallow(struct nvkm_pmu *pmu, int engine)
{
	int ret;

	reinit_completion(&pmu->elpg.disallow_done[engine]);
	ret = gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_ELPG, engine,
				   GK104_PMU_ELPG_DISALLOW);
	if (ret)
		return ret;

	if (!wait_for_completion_timeout(&pmu->elpg.disallow_done[engine],
					 msecs_to_jiffies(2000)))
		return -ETIMEDOUT;

	return 0;
}

static void
gk104_pmu_ext_pg_work(struct work_struct *work)
{
	struct nvkm_pmu *pmu = container_of(work, typeof(*pmu), ext.pg_work);
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	u64 surf = pmu->ext.surf_vma->addr;
	bool en_gr = nvkm_boolopt(device->cfgopt, "NvPmElpgGr", true);
	bool en_ms = nvkm_boolopt(device->cfgopt, "NvPmElpgMs", true);
	int gr_ret = -ENODEV, ms_ret = -ENODEV;

	if (!en_gr && !en_ms)
		return;

	/* Replicate 390 PG init order (mmiotrace_new2.log 443225..2176620). */
	if (gk104_pmu_ext_pg_aelpg(pmu, 0x05, 0x2, 0, 0) ||
	    gk104_pmu_ext_pg_aelpg(pmu, 0x00, 0x3ee6, 0, 0)) {
		nvkm_warn(subdev, "AELPG pre-init failed; ELPG disabled\n");
		return;
	}

	if (en_gr) {
		gr_ret = gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_ELPG,
					      NVKM_PMU_ELPG_GR,
					      GK104_PMU_ELPG_INIT);
		if (gr_ret) {
			nvkm_warn(subdev, "GR ELPG init failed: %d\n", gr_ret);
		} else {
			gr_ret = gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_STAT,
						      NVKM_PMU_ELPG_GR, 0x00);
			nvkm_wr32(device, 0x10a6c0, 0x015a11c0);
			nvkm_wr32(device, 0x10a6e8, 0x134fd900);
			if (!gr_ret)
				gr_ret = gk104_pmu_ext_pg_aelpg(pmu, 0x08, 0x0,
								0x3ee6, 0);
			if (!gr_ret)
				gr_ret = gk104_pmu_ext_pg_aelpg(pmu, 0x01, 0x0,
								0x0, 0x512f);
			if (gr_ret)
				nvkm_warn(subdev, "GR ELPG setup failed: %d\n",
					  gr_ret);
		}
	}

	if (en_ms) {
		ms_ret = gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_ELPG,
					      NVKM_PMU_ELPG_MS,
					      GK104_PMU_ELPG_INIT);
		if (ms_ret) {
			nvkm_warn(subdev, "MS ELPG init failed: %d\n", ms_ret);
		} else {
			ms_ret = gk104_pmu_ext_pg_cmd(pmu, GK104_PMU_PG_CMD_STAT,
						      NVKM_PMU_ELPG_MS, 0x00);
			nvkm_wr32(device, 0x10a6d0, 0x00007e90);
			nvkm_wr32(device, 0x10a6f8, 0x134fd900);
			if (!ms_ret)
				ms_ret = gk104_pmu_ext_pg_aelpg(pmu, 0x08, 0x4,
								0x112f, 0);
			if (ms_ret)
				nvkm_warn(subdev, "MS ELPG setup failed: %d\n",
					  ms_ret);
		}
	}

	/* Program PMU idle counters (mmiotrace_new2.log 443948..443975). */
	nvkm_wr32(device, 0x10a504, 0x00000020);
	nvkm_wr32(device, 0x10a50c, 0x00000002);
	nvkm_wr32(device, 0x10a514, 0x00020070);
	nvkm_wr32(device, 0x10a51c, 0x00000002);
	nvkm_wr32(device, 0x10a534, 0x00380001);
	nvkm_wr32(device, 0x10a53c, 0x00000002);
	nvkm_wr32(device, 0x10a544, 0x00000080);
	nvkm_wr32(device, 0x10a54c, 0x00000002);
	nvkm_wr32(device, 0x10a554, 0x20000000);
	nvkm_wr32(device, 0x10a55c, 0x00000002);
	nvkm_wr32(device, 0x10a564, 0x00020000);
	nvkm_wr32(device, 0x10a56c, 0x00000002);
	nvkm_wr32(device, 0x10a57c, 0x00000003);

	if (!ms_ret) {
		mutex_lock(&pmu->elpg.mutex);
		pmu->elpg.initialized[NVKM_PMU_ELPG_MS] = true;
		if (pmu->elpg.disallow_cnt[NVKM_PMU_ELPG_MS] == 0)
			gk104_pmu_ext_elpg_allow(pmu, NVKM_PMU_ELPG_MS);
		mutex_unlock(&pmu->elpg.mutex);
	}

	if (!gr_ret) {
		gr_ret = gk104_pmu_ext_pg_buf_load(pmu, NVKM_PMU_ELPG_GR, 1,
						   surf + GK104_PMU_ENG_BUF1_OFF,
						   GK104_PMU_ENG_BUF1_DESC);
		if (!gr_ret)
			gr_ret = gk104_pmu_ext_pg_buf_load(pmu, NVKM_PMU_ELPG_GR, 2,
							   surf + GK104_PMU_ENG_BUF2_OFF,
							   GK104_PMU_ENG_BUF2_DESC);
		if (gr_ret) {
			nvkm_warn(subdev, "GR ENG_BUF_LOAD failed: %d\n", gr_ret);
			return;
		}

		mutex_lock(&pmu->elpg.mutex);
		pmu->elpg.initialized[NVKM_PMU_ELPG_GR] = true;
		if (pmu->elpg.gr_bound &&
		    pmu->elpg.disallow_cnt[NVKM_PMU_ELPG_GR] == 0)
			gk104_pmu_ext_elpg_allow(pmu, NVKM_PMU_ELPG_GR);
		mutex_unlock(&pmu->elpg.mutex);
	}
}

static int
gk104_pmu_ext_initmsg(struct nvkm_pmu *pmu)
{
	struct gk104_pmu_init_msg msg;
	int ret;

	ret = nvkm_falcon_msgq_recv_initmsg(pmu->msgq, &msg, sizeof(msg));
	if (ret)
		return ret;

	if (msg.hdr.unit_id != NV_PMU_UNIT_INIT ||
	    msg.msg_type != NV_PMU_INIT_MSG_INIT)
		return -EINVAL;

	nvkm_falcon_cmdq_init(pmu->hpq, 0, 0x5680, 0x80);
	nvkm_falcon_cmdq_init(pmu->lpq, 1, 0x5700, 0x80);
	nvkm_falcon_msgq_init(pmu->msgq, 0, 0x5780, 0x80);
	nvkm_falcon_msgq_set_event(pmu->msgq, gk104_pmu_ext_event, pmu);
	schedule_work(&pmu->ext.pg_work);
	return 0;
}

static void
gk104_pmu_ext_recv(struct nvkm_pmu *pmu)
{
	if (!pmu->initmsg_received) {
		int ret = pmu->func->initmsg(pmu);
		if (ret) {
			nvkm_error(&pmu->subdev,
				   "error parsing init message: %d\n", ret);
			return;
		}
		pmu->initmsg_received = true;
	}

	nvkm_falcon_msgq_recv(pmu->msgq);
}

static int
gk104_pmu_ext_alloc(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;
	static struct lock_class_key key;
	u64 ucode_size = ALIGN(pmu->ext.fw.size, 0x1000);
	const u32 *src = pmu->ext.fw.data;
	u32 i;
	int ret;

	if (pmu->ext.vma && pmu->ext.surf_vma)
		return 0;

	if (!pmu->ext.inst) {
		ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST, 0x1000,
				      0x1000, true, &pmu->ext.inst);
		if (ret)
			return ret;
	}

	if (!pmu->ext.vmm) {
		ret = nvkm_vmm_new(device, 0x08000000, 0x08000000, NULL, 0,
				   &key, "pmu", &pmu->ext.vmm);
		if (ret)
			return ret;

		atomic_inc(&pmu->ext.vmm->engref[NVKM_SUBDEV_PMU]);

		ret = nvkm_vmm_boot(pmu->ext.vmm);
		if (ret)
			return ret;

		ret = nvkm_vmm_join(pmu->ext.vmm, pmu->ext.inst);
		if (ret)
			return ret;
	}

	if (!pmu->ext.ucode) {
		ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST, ucode_size,
				      0x1000, true, &pmu->ext.ucode);
		if (ret)
			return ret;

		nvkm_kmap(pmu->ext.ucode);
		for (i = 0; i < pmu->ext.fw.size / 4; i++)
			nvkm_wo32(pmu->ext.ucode, i * 4, src[i]);
		nvkm_done(pmu->ext.ucode);
	}

	if (!pmu->ext.vma) {
		ret = nvkm_vmm_get(pmu->ext.vmm, 12, ucode_size, &pmu->ext.vma);
		if (ret)
			return ret;

		ret = nvkm_memory_map(pmu->ext.ucode, 0, pmu->ext.vmm,
				      pmu->ext.vma, NULL, 0);
		if (ret) {
			nvkm_vmm_put(pmu->ext.vmm, &pmu->ext.vma);
			return ret;
		}
	}

	if (!pmu->ext.surf) {
		ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST,
				      GK104_PMU_SURF_TOTAL, 0x1000, true,
				      &pmu->ext.surf);
		if (ret)
			return ret;
	}

	ret = nvkm_vmm_get(pmu->ext.vmm, 12, GK104_PMU_SURF_TOTAL,
			   &pmu->ext.surf_vma);
	if (ret)
		return ret;

	ret = nvkm_memory_map(pmu->ext.surf, 0, pmu->ext.vmm,
			      pmu->ext.surf_vma, NULL, 0);
	if (ret)
		nvkm_vmm_put(pmu->ext.vmm, &pmu->ext.surf_vma);
	return ret;
}

static u32
gk104_pmu_inst_target(struct nvkm_memory *inst)
{
	switch (nvkm_memory_target(inst)) {
	case NVKM_MEM_TARGET_HOST:
		return 2;
	case NVKM_MEM_TARGET_NCOH:
		return 3;
	default:
		return 0;
	}
}

static void
gk104_pmu_ext_fini(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;

	cancel_work_sync(&pmu->ext.pg_work);

	mutex_lock(&pmu->elpg.mutex);
	if (pmu->elpg.initialized[NVKM_PMU_ELPG_GR] && pmu->elpg.gr_bound &&
	    pmu->elpg.disallow_cnt[NVKM_PMU_ELPG_GR] == 0)
		gk104_pmu_ext_elpg_disallow(pmu, NVKM_PMU_ELPG_GR);
	if (pmu->elpg.initialized[NVKM_PMU_ELPG_MS] &&
	    pmu->elpg.disallow_cnt[NVKM_PMU_ELPG_MS] == 0)
		gk104_pmu_ext_elpg_disallow(pmu, NVKM_PMU_ELPG_MS);

	pmu->elpg.initialized[NVKM_PMU_ELPG_GR] = false;
	pmu->elpg.initialized[NVKM_PMU_ELPG_MS] = false;
	mutex_unlock(&pmu->elpg.mutex);

	nvkm_wr32(device, 0x10a014, 0x0000ffff);
	flush_work(&pmu->recv.work);
	nvkm_falcon_cmdq_fini(pmu->lpq);
	nvkm_falcon_cmdq_fini(pmu->hpq);
	pmu->func->reset(pmu);
}

static int
gk104_pmu_ext_init(struct nvkm_pmu *pmu)
{
	struct nvkm_device *device = pmu->subdev.device;
	struct nvkm_falcon *falcon = &pmu->falcon;
	struct loader_config cfg = {};
	u32 args[15] = { 0x134fd900 };
	u32 target, off;
	u64 base;
	int ret;

	ret = gk104_pmu_ext_alloc(pmu);
	if (ret)
		return ret;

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
		return -ETIMEDOUT;

	/* Configure FBIF and bind PMU instance block. */
	nvkm_wr32(device, 0x10a600, 0x00000000);
	nvkm_wr32(device, 0x10a604, 0x00000000);
	nvkm_wr32(device, 0x10a608, 0x00000004);
	nvkm_wr32(device, 0x10a60c, 0x00000005);
	nvkm_wr32(device, 0x10a610, 0x00000006);
	nvkm_mask(device, 0x10a598, 0x00000008, 0x00000008);
	nvkm_wr32(device, 0x10a048, 0x00000001);
	nvkm_mask(device, 0x10a090, 0x00010000, 0x00010000);

	target = gk104_pmu_inst_target(pmu->ext.inst);
	nvkm_wr32(device, 0x10a47c,
		  (1 << 30) | (target << 28) |
		  (nvkm_memory_addr(pmu->ext.inst) >> 12));
	nvkm_wr32(device, 0x10a200, 0x0000030e);
	nvkm_rd32(device, 0x10a20c);

	/* Write boot args and loader_config into DMEM. */
	base = pmu->ext.vma->addr;
	args[11] = lower_32_bits(pmu->ext.surf_vma->addr);
	args[12] = upper_32_bits(pmu->ext.surf_vma->addr);
	args[13] = GK104_PMU_ARGS_SURF_DESC;
	args[14] = 0x00000004;
	cfg.dma_idx = 0;
	cfg.code_dma_base = lower_32_bits(base + GK104_PMU_CODE_OFF);
	cfg.code_dma_base1 = upper_32_bits(base + GK104_PMU_CODE_OFF);
	cfg.code_size_to_load = GK104_PMU_CODE_RES_SIZE;
	cfg.data_dma_base = lower_32_bits(base + GK104_PMU_DATA_OFF);
	cfg.data_dma_base1 = upper_32_bits(base + GK104_PMU_DATA_OFF);
	cfg.data_size = GK104_PMU_DATA_RES_SIZE;
	cfg.argc = 1;
	cfg.argv = GK104_PMU_ARGS_OFF;

	nvkm_falcon_pio_wr(falcon, (u8 *)args, 0, 0, DMEM,
			   GK104_PMU_ARGS_OFF, sizeof(args), 0, false);
	/* Bootloader reads dma_idx at D[0x20], code_dma_base at D[0x24]. */
	nvkm_wr32(device, 0x10a1c0, 0x01000000);
	for (off = 0; off < 0x20; off += 4)
		nvkm_wr32(device, 0x10a1c4, 0);
	nvkm_wr32(device, 0x10a1c4, cfg.dma_idx);
	nvkm_wr32(device, 0x10a1c4, cfg.code_dma_base);
	nvkm_wr32(device, 0x10a1c4, cfg.code_dma_base1);
	nvkm_wr32(device, 0x10a1c4, cfg.code_size_total);
	nvkm_wr32(device, 0x10a1c4, cfg.code_size_to_load);
	nvkm_wr32(device, 0x10a1c4, cfg.code_entry_point);
	nvkm_wr32(device, 0x10a1c4, 0);
	nvkm_wr32(device, 0x10a1c4, 0);
	nvkm_wr32(device, 0x10a1c4, cfg.data_dma_base);
	nvkm_wr32(device, 0x10a1c4, cfg.data_dma_base1);
	nvkm_wr32(device, 0x10a1c4, cfg.data_size);
	nvkm_wr32(device, 0x10a1c4, cfg.argc);
	nvkm_wr32(device, 0x10a1c4, cfg.argv);

	/* DMA-load the 512-byte bootloader to IMEM 0x5e00. */
	nvkm_wr32(device, 0x10a110, (base - GK104_PMU_BOOT_VEC) >> 8);
	for (off = 0; off < GK104_PMU_BOOT_SIZE; off += 0x100) {
		nvkm_wr32(device, 0x10a114, GK104_PMU_BOOT_VEC + off);
		nvkm_wr32(device, 0x10a11c, GK104_PMU_BOOT_VEC + off);
		nvkm_wr32(device, 0x10a118, 0x00000610);
		if (nvkm_msec(device, 2000,
			if (!(nvkm_rd32(device, 0x10a118) & 0x00000002))
				break;
		) < 0)
			return -ETIMEDOUT;
	}

	pmu->initmsg_received = false;
	pmu->elpg.faulted[NVKM_PMU_ELPG_GR] = false;
	pmu->elpg.faulted[NVKM_PMU_ELPG_MS] = false;
	nvkm_wr32(device, 0x10a010, 0x000000e0);
	nvkm_wr32(device, 0x10a104, GK104_PMU_BOOT_VEC);
	nvkm_wr32(device, 0x10a100, 0x00000002);
	nvkm_wr32(device, 0x10a8f0, 0x00000d11);
	nvkm_wr32(device, 0x10a8f0, 0x00000d01);

	return 0;
}

static const struct nvkm_falcon_func
gk104_pmu_ext_flcn = {
	.imem_pio = &gm200_flcn_imem_pio,
	.dmem_pio = &gm200_flcn_dmem_pio,
	.cmdq = { 0x4a0, 0x4b0, 4 },
	.msgq = { 0x4c8, 0x4cc, 0 },
};

static const struct nvkm_pmu_func
gk104_pmu_ext = {
	.flcn = &gk104_pmu_ext_flcn,
	.enabled = gf100_pmu_enabled,
	.reset = gf100_pmu_reset,
	.init = gk104_pmu_ext_init,
	.fini = gk104_pmu_ext_fini,
	.intr = gt215_pmu_intr,
	.recv = gk104_pmu_ext_recv,
	.initmsg = gk104_pmu_ext_initmsg,
	.pgob = gk104_pmu_pgob,
	.elpg_allow = gk104_pmu_ext_elpg_allow,
	.elpg_disallow = gk104_pmu_ext_elpg_disallow,
	.seq_exec = gk104_pmu_ext_seq_exec,
};

MODULE_FIRMWARE("nvidia/gk104/pmu/image.bin");

static int
gk104_pmu_load(struct nvkm_pmu *pmu, int ver, const struct nvkm_pmu_fwif *fwif)
{
	struct nvkm_device *device = pmu->subdev.device;
	int ret;

	if (device->chipset != 0xe4 ||
	    !nvkm_boolopt(device->cfgopt, "NvPmElpg", false))
		return -ENOENT;

	ret = nvkm_firmware_load_blob(&pmu->subdev, "pmu/", "image", ver,
				      &pmu->ext.fw);
	if (ret)
		return ret;

	if (pmu->ext.fw.size != GK104_PMU_FW_SIZE) {
		nvkm_error(&pmu->subdev,
			   "unexpected GK104 PMU firmware size %u (expected %u)\n",
			   pmu->ext.fw.size, GK104_PMU_FW_SIZE);
		nvkm_blob_dtor(&pmu->ext.fw);
		return -EINVAL;
	}

	INIT_WORK(&pmu->ext.pg_work, gk104_pmu_ext_pg_work);
	pmu->ext.active = true;
	return 0;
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

static const struct nvkm_pmu_fwif
gk104_pmu_fwif[] = {
	{  0, gk104_pmu_load, &gk104_pmu_ext },
	{ -1, gf100_pmu_nofw, &gk104_pmu },
	{}
};

int
gk104_pmu_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
	      struct nvkm_pmu **ppmu)
{
	return nvkm_pmu_new_(gk104_pmu_fwif, device, type, inst, ppmu);
}
