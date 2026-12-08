/* SPDX-License-Identifier: MIT */
#ifndef __NVKM_FBRAM_FUC_H__
#define __NVKM_FBRAM_FUC_H__
#include <subdev/fb.h>
#include <subdev/pmu.h>

#include <linux/delay.h>

struct ramfuc {
	struct nvkm_memx *memx;
	struct nvkm_fb *fb;
	int sequence;
	bool direct_exec;        /* bypass PMU MEMX, write registers directly */
	bool irq_held;           /* direct_exec: inside block/unblock window */
	unsigned long irq_flags; /* direct_exec: saved IRQ state */
};

struct ramfuc_reg {
	int sequence;
	bool force;
	u32 addr;
	u32 stride; /* in bytes */
	u32 mask;
	u32 data;
};

static inline struct ramfuc_reg
ramfuc_stride(u32 addr, u32 stride, u32 mask)
{
	return (struct ramfuc_reg) {
		.sequence = 0,
		.addr = addr,
		.stride = stride,
		.mask = mask,
		.data = 0xdeadbeef,
	};
}

static inline struct ramfuc_reg
ramfuc_reg2(u32 addr1, u32 addr2)
{
	return (struct ramfuc_reg) {
		.sequence = 0,
		.addr = addr1,
		.stride = addr2 - addr1,
		.mask = 0x3,
		.data = 0xdeadbeef,
	};
}

static noinline struct ramfuc_reg
ramfuc_reg(u32 addr)
{
	return (struct ramfuc_reg) {
		.sequence = 0,
		.addr = addr,
		.stride = 0,
		.mask = 0x1,
		.data = 0xdeadbeef,
	};
}

static inline void ramfuc_unblock(struct ramfuc *ram);

static inline int
ramfuc_init(struct ramfuc *ram, struct nvkm_fb *fb)
{
	if (ram->direct_exec) {
		/* Direct MMIO mode: skip PMU MEMX init entirely.  IRQs are
		 * disabled later, only inside the ram_block()/ram_unblock()
		 * window, mirroring the PMU script's host-block semantics.
		 */
		ram->sequence++;
		ram->fb = fb;
		ram->memx = NULL;
		ram->irq_held = false;
		return 0;
	}

	int ret = nvkm_memx_init(fb->subdev.device->pmu, &ram->memx);
	if (ret)
		return ret;

	ram->sequence++;
	ram->fb = fb;
	return 0;
}

static inline int
ramfuc_exec(struct ramfuc *ram, bool exec)
{
	int ret = 0;
	if (ram->fb) {
		if (ram->direct_exec) {
			/* Direct mode: writes already done.  Restore IRQs
			 * if a block window was left open (error path). */
			if (ram->irq_held)
				ramfuc_unblock(ram);
			ram->fb = NULL;
		} else {
			ret = nvkm_memx_fini(&ram->memx, exec);
			ram->fb = NULL;
		}
	}
	return ret;
}

static inline u32
ramfuc_rd32(struct ramfuc *ram, struct ramfuc_reg *reg)
{
	struct nvkm_device *device = ram->fb->subdev.device;
	if (reg->sequence != ram->sequence)
		reg->data = nvkm_rd32(device, reg->addr);
	return reg->data;
}

static inline void
ramfuc_wr32(struct ramfuc *ram, struct ramfuc_reg *reg, u32 data)
{
	unsigned int mask, off = 0;

	reg->sequence = ram->sequence;
	reg->data = data;

	if (ram->direct_exec) {
		struct nvkm_device *device = ram->fb->subdev.device;
		for (mask = reg->mask; mask > 0; mask = (mask & ~1) >> 1) {
			if (mask & 1)
				nvkm_wr32(device, reg->addr+off, reg->data);
			off += reg->stride;
		}
	} else {
		for (mask = reg->mask; mask > 0; mask = (mask & ~1) >> 1) {
			if (mask & 1)
				nvkm_memx_wr32(ram->memx, reg->addr+off, reg->data);
			off += reg->stride;
		}
	}
}

static inline void
ramfuc_nuke(struct ramfuc *ram, struct ramfuc_reg *reg)
{
	reg->force = true;
}

static inline u32
ramfuc_mask(struct ramfuc *ram, struct ramfuc_reg *reg, u32 mask, u32 data)
{
	u32 temp = ramfuc_rd32(ram, reg);
	if (temp != ((temp & ~mask) | data) || reg->force) {
		ramfuc_wr32(ram, reg, (temp & ~mask) | data);
		reg->force = false;
	}
	return temp;
}

static inline void
ramfuc_wait(struct ramfuc *ram, u32 addr, u32 mask, u32 data, u32 nsec)
{
	if (ram->direct_exec) {
		struct nvkm_device *device = ram->fb->subdev.device;
		u32 timeout_us = nsec / 1000 + 1;
		u32 i;
		for (i = 0; i < timeout_us; i++) {
			if ((nvkm_rd32(device, addr) & mask) == data)
				return;
			udelay(1);
		}
		nvkm_warn(&ram->fb->subdev,
			  "ramfuc_wait timeout: 0x%06x & 0x%08x != 0x%08x after %u us\n",
			  addr, mask, data, timeout_us);
	} else {
		nvkm_memx_wait(ram->memx, addr, mask, data, nsec);
	}
}

static inline void
ramfuc_nsec(struct ramfuc *ram, u32 nsec)
{
	if (ram->direct_exec) {
		if (nsec <= 10000)
			ndelay(nsec);
		else
			udelay(nsec / 1000);
	} else {
		nvkm_memx_nsec(ram->memx, nsec);
	}
}

static inline void
ramfuc_wait_vblank(struct ramfuc *ram)
{
	if (ram->direct_exec) {
		/* PDAEMON INPUT (0x10a7c4) is not host-readable on Fermi;
		 * poll head-0 raster line against armed vblank start. */
		struct nvkm_device *device = ram->fb->subdev.device;
		u32 vblanks = nvkm_rd32(device, 0x610af4) >> 16;
		u32 i, vline;

		if (!vblanks || vblanks > 0x3fff)
			return;
		for (i = 0; i < 45000; i++) {
			vline = nvkm_rd32(device, 0x616340) & 0xffff;
			if (vline < vblanks)
				break;
			udelay(1);
		}
		for (; i < 45000; i++) {
			vline = nvkm_rd32(device, 0x616340) & 0xffff;
			if (vline >= vblanks)
				return;
			udelay(1);
		}
		nvkm_warn(&ram->fb->subdev, "ramfuc_wait_vblank timeout\n");
	} else {
		nvkm_memx_wait_vblank(ram->memx);
	}
}

static inline void
ramfuc_train(struct ramfuc *ram)
{
	if (!ram->direct_exec)
		nvkm_memx_train(ram->memx);
	/* In direct mode, training is skipped — would require
	 * a separate direct implementation if needed.
	 */
}

static inline int
ramfuc_train_result(struct nvkm_fb *fb, u32 *result, u32 rsize)
{
	return nvkm_memx_train_result(fb->subdev.device->pmu, result, rsize);
}

static inline void
ramfuc_block(struct ramfuc *ram)
{
	if (ram->direct_exec) {
		/* Best effort only: the host cannot assert FB_PAUSE
		 * (0x10a7e0 PRIVRING-faults), so engines may still touch
		 * VRAM.  Gate engine->FB paths like memx_func_enter does
		 * and keep the CPU off VRAM with IRQs disabled. */
		struct nvkm_device *device = ram->fb->subdev.device;

		if (ram->irq_held)
			return;
		nvkm_mask(device, 0x001620, 0x00000aa2, 0x00000000);
		nvkm_mask(device, 0x001620, 0x00000001, 0x00000000);
		nvkm_mask(device, 0x0026f0, 0x00000001, 0x00000000);
		local_irq_save(ram->irq_flags);
		ram->irq_held = true;
	} else {
		nvkm_memx_block(ram->memx);
	}
}

static inline void
ramfuc_unblock(struct ramfuc *ram)
{
	if (ram->direct_exec) {
		struct nvkm_device *device = ram->fb->subdev.device;

		if (!ram->irq_held)
			return;
		local_irq_restore(ram->irq_flags);
		ram->irq_held = false;
		nvkm_mask(device, 0x0026f0, 0x00000001, 0x00000001);
		nvkm_mask(device, 0x001620, 0x00000001, 0x00000001);
		nvkm_mask(device, 0x001620, 0x00000aa2, 0x00000aa2);
	} else {
		nvkm_memx_unblock(ram->memx);
	}
}

#define ram_init(s,p)        ramfuc_init(&(s)->base, (p))
#define ram_exec(s,e)        ramfuc_exec(&(s)->base, (e))
#define ram_have(s,r)        ((s)->r_##r.addr != 0x000000)
#define ram_rd32(s,r)        ramfuc_rd32(&(s)->base, &(s)->r_##r)
#define ram_wr32(s,r,d)      ramfuc_wr32(&(s)->base, &(s)->r_##r, (d))
#define ram_nuke(s,r)        ramfuc_nuke(&(s)->base, &(s)->r_##r)
#define ram_mask(s,r,m,d)    ramfuc_mask(&(s)->base, &(s)->r_##r, (m), (d))
#define ram_wait(s,r,m,d,n)  ramfuc_wait(&(s)->base, (r), (m), (d), (n))
#define ram_nsec(s,n)        ramfuc_nsec(&(s)->base, (n))
#define ram_wait_vblank(s)   ramfuc_wait_vblank(&(s)->base)
#define ram_train(s)         ramfuc_train(&(s)->base)
#define ram_train_result(s,r,l) ramfuc_train_result((s), (r), (l))
#define ram_block(s)         ramfuc_block(&(s)->base)
#define ram_unblock(s)       ramfuc_unblock(&(s)->base)
#endif
