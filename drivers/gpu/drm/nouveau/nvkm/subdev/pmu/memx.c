// SPDX-License-Identifier: MIT
#ifndef __NVKM_PMU_MEMX_H__
#define __NVKM_PMU_MEMX_H__
#include "priv.h"
#include <core/option.h>

#define GK104_PMU_UNIT_SEQ		0x02
#define GK104_PMU_SEQ_BUF_MAX_WORDS	512

struct gk104_pmu_seq_cmd {
	struct nvfw_falcon_cmd hdr;
	u32 cmd_type;
	u32 script_size;
	u32 script_dmem_off;
	u32 reserved[8];
};

struct gk104_pmu_seq_msg {
	struct nvfw_falcon_msg hdr;
	u8 unk04;
	u8 status;
	u16 pc;
	u32 timeout_mask;
};

struct nvkm_memx {
	struct nvkm_pmu *pmu;
	u32 base;
	u32 size;
	bool seq_mode;
	bool seq_err;
	u32 seq_len;
	u32 seq_buf[GK104_PMU_SEQ_BUF_MAX_WORDS];
	struct {
		u32 mthd;
		u32 size;
		u32 data[64];
	} c;
};

static void
memx_seq_push(struct nvkm_memx *memx, u32 word)
{
	u32 max_words = min_t(u32, memx->size / sizeof(u32),
			      GK104_PMU_SEQ_BUF_MAX_WORDS);

	if (memx->seq_len < max_words)
		memx->seq_buf[memx->seq_len++] = word;
	else
		memx->seq_err = true;
}

static int
memx_seq_cb(void *priv, struct nvfw_falcon_msg *hdr)
{
	struct nvkm_pmu *pmu = priv;
	struct gk104_pmu_seq_msg *msg =
		container_of(hdr, typeof(*msg), hdr);

	if (hdr->unit_id != GK104_PMU_UNIT_SEQ || hdr->size < sizeof(*msg))
		return -EPROTO;

	if (msg->status || msg->timeout_mask) {
		nvkm_error(&pmu->subdev,
			   "PMU SEQ failed (status 0x%02x pc 0x%04x timeout 0x%08x)\n",
			   msg->status, msg->pc, msg->timeout_mask);
		return -EIO;
	}

	return 0;
}

static void
memx_out(struct nvkm_memx *memx)
{
	struct nvkm_device *device = memx->pmu->subdev.device;
	int i;

	if (memx->c.mthd) {
		nvkm_wr32(device, 0x10a1c4, (memx->c.size << 16) | memx->c.mthd);
		for (i = 0; i < memx->c.size; i++)
			nvkm_wr32(device, 0x10a1c4, memx->c.data[i]);
		memx->c.mthd = 0;
		memx->c.size = 0;
	}
}

static void
memx_cmd(struct nvkm_memx *memx, u32 mthd, u32 size, u32 data[])
{
	if ((memx->c.size + size >= ARRAY_SIZE(memx->c.data)) ||
	    (memx->c.mthd && memx->c.mthd != mthd))
		memx_out(memx);
	memcpy(&memx->c.data[memx->c.size], data, size * sizeof(data[0]));
	memx->c.size += size;
	memx->c.mthd  = mthd;
}

int
nvkm_memx_init(struct nvkm_pmu *pmu, struct nvkm_memx **pmemx)
{
	struct nvkm_device *device = pmu->subdev.device;
	struct nvkm_memx *memx;
	u32 reply[2];
	int ret;

	if (pmu && pmu->initmsg_received && pmu->hpq) {
		memx = *pmemx = kzalloc_obj(*memx);
		if (!memx)
			return -ENOMEM;
		memx->pmu = pmu;
		memx->seq_mode = true;
		memx->base = pmu->sw_area_base ? pmu->sw_area_base : 0x5800;
		memx->size = pmu->sw_area_size ? pmu->sw_area_size : 0x0800;
		return 0;
	}

	ret = nvkm_pmu_send(pmu, reply, PROC_MEMX, MEMX_MSG_INFO,
			    MEMX_INFO_DATA, 0);
	if (ret)
		return ret;

	memx = *pmemx = kzalloc_obj(*memx);
	if (!memx)
		return -ENOMEM;
	memx->pmu = pmu;
	memx->base = reply[0];
	memx->size = reply[1];

	/* acquire data segment access */
	do {
		nvkm_wr32(device, 0x10a580, 0x00000003);
	} while (nvkm_rd32(device, 0x10a580) != 0x00000003);
	nvkm_wr32(device, 0x10a1c0, 0x01000000 | memx->base);
	return 0;
}

int
nvkm_memx_fini(struct nvkm_memx **pmemx, bool exec)
{
	struct nvkm_memx *memx = *pmemx;
	struct nvkm_pmu *pmu = memx->pmu;
	struct nvkm_subdev *subdev = &pmu->subdev;
	struct nvkm_device *device = subdev->device;
	u32 finish, reply[2];

	if (memx->seq_mode) {
		int ret = 0;

		if (exec && memx->seq_len) {
			struct gk104_pmu_seq_cmd cmd = {
				.hdr.unit_id = GK104_PMU_UNIT_SEQ,
				.hdr.size = sizeof(cmd),
			};
			bool gr_disallowed = false, ms_disallowed = false;
			bool dmi_armed = false;
			u32 max_words = min_t(u32, memx->size / sizeof(u32),
					      GK104_PMU_SEQ_BUF_MAX_WORDS);
			u32 byte_len;

			memx_seq_push(memx, 0x00020016);
			memx_seq_push(memx, 0x00000000);
			if (memx->seq_err) {
				nvkm_error(&pmu->subdev, "PMU SEQ script overflow\n");
				kfree(memx);
				*pmemx = NULL;
				return -ENOSPC;
			}
			byte_len = memx->seq_len * sizeof(u32);

			mutex_lock(&pmu->seq_mutex);
			if (nvkm_pmu_elpg_enabled(pmu)) {
				ret = nvkm_pmu_pg_disallow(pmu, 0);
				if (ret) {
					mutex_unlock(&pmu->seq_mutex);
					kfree(memx);
					*pmemx = NULL;
					return ret;
				}
				gr_disallowed = true;

				ret = nvkm_pmu_pg_disallow(pmu, 4);
				if (ret) {
					nvkm_pmu_pg_allow(pmu, 0);
					mutex_unlock(&pmu->seq_mutex);
					kfree(memx);
					*pmemx = NULL;
					return ret;
				}
				ms_disallowed = true;
			}

			/*
			 * Match NVIDIA 390.157 MCLK-switch DMI synchronization:
			 * when head 0 is armed (0x62522c == 0xa0000001), hold
			 * 0x625008[1] across execution and prepend SEQ op=0x14
			 * (0x10200, 45.478ms timeout) bracketed by 0x62503c
			 * 3 -> 1 so the PMU waits in hardware with zero CPU
			 * polling.
			 */
			dmi_armed = nvkm_boolopt(device->cfgopt, "NvMemDmi", true) &&
				    nvkm_pmu_ms_dmi_armed(pmu) &&
				    (memx->seq_len + 9 <= max_words);
			if (dmi_armed) {
				static const u32 dmi_prefix[9] = {
					0x00030021, 0x0062503c, 0x00000003,
					0x00030014, 0x00010200, 0x02b5f070,
					0x00030021, 0x0062503c, 0x00000001,
				};

				memmove(&memx->seq_buf[9], memx->seq_buf,
					memx->seq_len * sizeof(u32));
				memcpy(memx->seq_buf, dmi_prefix,
				       sizeof(dmi_prefix));
				memx->seq_len += 9;
				byte_len = memx->seq_len * sizeof(u32);
				nvkm_mask(device, 0x625008, 0x00000002,
					  0x00000002);
			}

			nvkm_falcon_pio_wr(&pmu->falcon, (u8 *)memx->seq_buf,
					   0, 0, DMEM, memx->base, byte_len,
					   0, false);
			cmd.script_size = byte_len;
			cmd.script_dmem_off = memx->base;
			ret = nvkm_falcon_cmdq_send(pmu->hpq, &cmd.hdr,
						    memx_seq_cb, pmu,
						    msecs_to_jiffies(2000));

			if (dmi_armed) {
				if (ret)
					nvkm_wr32(device, 0x62503c, 0x00000001);
				nvkm_mask(device, 0x625008, 0x00000002,
					  0x00000000);
			}

			if (ms_disallowed)
				nvkm_pmu_pg_allow(pmu, 4);
			if (gr_disallowed)
				nvkm_pmu_pg_allow(pmu, 0);
			mutex_unlock(&pmu->seq_mutex);
		}
		kfree(memx);
		*pmemx = NULL;
		return ret;
	}

	/* flush the cache... */
	memx_out(memx);

	/* release data segment access */
	finish = nvkm_rd32(device, 0x10a1c0) & 0x00ffffff;
	nvkm_wr32(device, 0x10a580, 0x00000000);

	/* call MEMX process to execute the script, and wait for reply */
	if (exec) {
		nvkm_pmu_send(pmu, reply, PROC_MEMX, MEMX_MSG_EXEC,
			      memx->base, finish);
		nvkm_debug(subdev, "Exec took %uns, PMU_IN %08x\n",
			   reply[0], reply[1]);
	}

	kfree(memx);
	return 0;
}

void
nvkm_memx_wr32(struct nvkm_memx *memx, u32 addr, u32 data)
{
	nvkm_debug(&memx->pmu->subdev, "R[%06x] = %08x\n", addr, data);
	if (memx->seq_mode) {
		memx_seq_push(memx, 0x00030021);
		memx_seq_push(memx, addr);
		memx_seq_push(memx, data);
		return;
	}
	memx_cmd(memx, MEMX_WR32, 2, (u32[]){ addr, data });
}

void
nvkm_memx_wait(struct nvkm_memx *memx,
		  u32 addr, u32 mask, u32 data, u32 nsec)
{
	nvkm_debug(&memx->pmu->subdev, "R[%06x] & %08x == %08x, %d us\n",
		   addr, mask, data, nsec);
	if (memx->seq_mode) {
		memx_seq_push(memx, 0x00020000);
		memx_seq_push(memx, data);
		memx_seq_push(memx, 0x00020001);
		memx_seq_push(memx, addr);
		memx_seq_push(memx, 0x00030015);
		memx_seq_push(memx, mask);
		memx_seq_push(memx, nsec);
		return;
	}
	memx_cmd(memx, MEMX_WAIT, 4, (u32[]){ addr, mask, data, nsec });
	memx_out(memx); /* fuc can't handle multiple */
}

void
nvkm_memx_nsec(struct nvkm_memx *memx, u32 nsec)
{
	nvkm_debug(&memx->pmu->subdev, "    DELAY = %d ns\n", nsec);
	if (memx->seq_mode) {
		memx_seq_push(memx, 0x0002002e);
		memx_seq_push(memx, nsec);
		return;
	}
	memx_cmd(memx, MEMX_DELAY, 1, (u32[]){ nsec });
	memx_out(memx); /* fuc can't handle multiple */
}

void
nvkm_memx_wait_vblank(struct nvkm_memx *memx)
{
	struct nvkm_subdev *subdev = &memx->pmu->subdev;
	struct nvkm_device *device = subdev->device;
	u32 heads, x, y, px = 0;
	int i, head_sync;

	if (memx->seq_mode)
		return;

	if (device->chipset < 0xd0) {
		heads = nvkm_rd32(device, 0x610050);
		for (i = 0; i < 2; i++) {
			/* Heuristic: sync to head with biggest resolution */
			if (heads & (2 << (i << 3))) {
				x = nvkm_rd32(device, 0x610b40 + (0x540 * i));
				y = (x & 0xffff0000) >> 16;
				x &= 0x0000ffff;
				if ((x * y) > px) {
					px = (x * y);
					head_sync = i;
				}
			}
		}
	}

	if (px == 0) {
		nvkm_debug(subdev, "WAIT VBLANK !NO ACTIVE HEAD\n");
		return;
	}

	nvkm_debug(subdev, "WAIT VBLANK HEAD%d\n", head_sync);
	memx_cmd(memx, MEMX_VBLANK, 1, (u32[]){ head_sync });
	memx_out(memx); /* fuc can't handle multiple */
}

void
nvkm_memx_train(struct nvkm_memx *memx)
{
	nvkm_debug(&memx->pmu->subdev, "   MEM TRAIN\n");
	if (memx->seq_mode) {
		nvkm_warn(&memx->pmu->subdev, "MEM TRAIN unsupported in SEQ mode\n");
		return;
	}
	memx_cmd(memx, MEMX_TRAIN, 0, NULL);
}

int
nvkm_memx_train_result(struct nvkm_pmu *pmu, u32 *res, int rsize)
{
	struct nvkm_device *device = pmu->subdev.device;
	u32 reply[2], base, size, i;
	int ret;

	if (pmu && pmu->initmsg_received)
		return -ENOSYS;

	ret = nvkm_pmu_send(pmu, reply, PROC_MEMX, MEMX_MSG_INFO,
			    MEMX_INFO_TRAIN, 0);
	if (ret)
		return ret;

	base = reply[0];
	size = reply[1] >> 2;
	if (size > rsize)
		return -ENOMEM;

	/* read the packet */
	nvkm_wr32(device, 0x10a1c0, 0x02000000 | base);

	for (i = 0; i < size; i++)
		res[i] = nvkm_rd32(device, 0x10a1c4);

	return 0;
}

void
nvkm_memx_block(struct nvkm_memx *memx)
{
	nvkm_debug(&memx->pmu->subdev, "   HOST BLOCKED\n");
	if (memx->seq_mode) {
		memx_seq_push(memx, 0x00030020);
		memx_seq_push(memx, 0x00000001);
		memx_seq_push(memx, 0x00000000);
		return;
	}
	memx_cmd(memx, MEMX_ENTER, 0, NULL);
}

void
nvkm_memx_unblock(struct nvkm_memx *memx)
{
	nvkm_debug(&memx->pmu->subdev, "   HOST UNBLOCKED\n");
	if (memx->seq_mode) {
		memx_seq_push(memx, 0x00030020);
		memx_seq_push(memx, 0x00000000);
		memx_seq_push(memx, 0x00000000);
		return;
	}
	memx_cmd(memx, MEMX_LEAVE, 0, NULL);
}
#endif
