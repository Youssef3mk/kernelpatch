/* SPDX-License-Identifier: MIT */
#include "priv.h"

#include <linux/firmware.h>

#include <core/gpuobj.h>
#include <core/memory.h>
#include <core/object.h>
#include <subdev/mc.h>
#include <subdev/pmu.h>
#include <subdev/timer.h>
#include <subdev/top.h>

#include <nvif/class.h>

#define to_gk104_nvenc(p) container_of(nvkm_nvenc(p), struct gk104_nvenc, base)

struct gk104_nvenc {
	struct nvkm_nvenc base;
	u32 addr;
	struct nvkm_memory *core;
};

static int
gk104_nvenc_cclass_bind(struct nvkm_object *object, struct nvkm_gpuobj *parent,
			int align, struct nvkm_gpuobj **pgpuobj)
{
	return nvkm_gpuobj_new(object->engine->subdev.device, 256,
			       align, true, parent, pgpuobj);
}

static const struct nvkm_object_func
gk104_nvenc_cclass = {
	.bind = gk104_nvenc_cclass_bind,
};

static int
gk104_nvenc_dma(struct gk104_nvenc *nvenc, u32 dst, u32 src, u32 cmd)
{
	struct nvkm_device *device = nvenc->base.engine.subdev.device;
	const u32 base = nvenc->addr;

	nvkm_wr32(device, base + 0x114, dst);
	nvkm_wr32(device, base + 0x11c, src);
	nvkm_wr32(device, base + 0x118, cmd);

	if (nvkm_msec(device, 2000,
		if (nvkm_rd32(device, base + 0x118) & 0x00000002)
			break;
	) < 0)
		return -ETIMEDOUT;

	return 0;
}

static void
gk104_nvenc_intr(struct nvkm_engine *engine)
{
	struct gk104_nvenc *nvenc = to_gk104_nvenc(engine);
	struct nvkm_subdev *subdev = &engine->subdev;
	struct nvkm_device *device = subdev->device;
	const u32 base = nvenc->addr;
	u32 mask = nvkm_rd32(device, base + 0x018);
	u32 stat = nvkm_rd32(device, base + 0x008) & mask;

	if (!stat)
		return;

	/* Frame/command completion interrupt raised by PVENC microcode. */
	if (stat & 0x00000080) {
		nvkm_wr32(device, base + 0x004, 0x00000080);
		stat &= ~0x00000080;
	}

	if (stat & 0x00000040) {
		nvkm_debug(subdev, "USER1 intr scratch0 %08x scratch1 %08x\n",
			   nvkm_rd32(device, base + 0x040),
			   nvkm_rd32(device, base + 0x044));
		nvkm_wr32(device, base + 0x004, 0x00000040);
		stat &= ~0x00000040;
	}

	if (stat) {
		nvkm_error(subdev, "intr %08x cpuctl %08x scratch0 %08x\n",
			   stat, nvkm_rd32(device, base + 0x100),
			   nvkm_rd32(device, base + 0x040));
		nvkm_wr32(device, base + 0x004, stat);
	}
}

static int
gk104_nvenc_fini(struct nvkm_engine *engine, enum nvkm_suspend_state suspend)
{
	struct gk104_nvenc *nvenc = to_gk104_nvenc(engine);
	struct nvkm_subdev *subdev = &engine->subdev;
	struct nvkm_device *device = subdev->device;
	const u32 base = nvenc->addr;
	int ret;

	ret = nvkm_pmu_elpg_disallow(device->pmu, NVKM_PMU_ELPG_MS);
	if (ret) {
		nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
		return ret;
	}
	nvkm_mc_intr_mask(device, subdev->type, subdev->inst, false);
	if (nvkm_mc_enabled(device, subdev->type, subdev->inst)) {
		nvkm_mask(device, base + 0x048, 0x00000003, 0x00000000);
		nvkm_wr32(device, base + 0x014, 0xffffffff);
		nvkm_mc_disable(device, subdev->type, subdev->inst);
	}
	nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);

	return 0;
}

static int
gk104_nvenc_init(struct nvkm_engine *engine)
{
	struct gk104_nvenc *nvenc = to_gk104_nvenc(engine);
	struct nvkm_subdev *subdev = &engine->subdev;
	struct nvkm_device *device = subdev->device;
	const u32 base = nvenc->addr;
	int ret, i;

	if (!nvenc->core) {
		nvkm_error(subdev, "firmware not loaded\n");
		return -ENOENT;
	}

	ret = nvkm_pmu_elpg_disallow(device->pmu, NVKM_PMU_ELPG_MS);
	if (ret) {
		nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
		return ret;
	}

	if (nvkm_mc_enabled(device, subdev->type, subdev->inst)) {
		nvkm_mask(device, base + 0x048, 0x00000003, 0x00000000);
		nvkm_wr32(device, base + 0x014, 0xffffffff);
	}

	nvkm_mc_reset(device, subdev->type, subdev->inst);

	if (nvkm_msec(device, 2000,
		if (!(nvkm_rd32(device, base + 0x10c) & 0x00000006))
			break;
	) < 0) {
		nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
		return -ETIMEDOUT;
	}

	nvkm_wr32(device, base + 0x040, 0x00000000);
	nvkm_wr32(device, base + 0x084, nvkm_rd32(device, 0x000000));
	nvkm_wr32(device, base + 0x014, 0xffffffff);
	nvkm_wr32(device, base + 0xf28, 0x0007c242);

	nvkm_wr32(device, base + 0x010, 0x0000fff2);
	nvkm_wr32(device, base + 0x01c, 0x0000fff2);
	nvkm_mask(device, base + 0x618, 0x00000004, 0x00000004);
	nvkm_wr32(device, base + 0x10c, 0x00000001);
	nvkm_wr32(device, base + 0x110, nvkm_memory_addr(nvenc->core) >> 8);

	/* Upload resident DMEM (0xb200..0xb2ff) and resident IMEM (0x000..0x3ff). */
	ret = gk104_nvenc_dma(nvenc, 0x00000000, 0x0000b200, 0x00006600);
	if (ret) {
		nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
		return ret;
	}

	for (i = 0; i < 0x400; i += 0x100) {
		ret = gk104_nvenc_dma(nvenc, i, i, 0x00006610);
		if (ret) {
			nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
			return ret;
		}
	}

	nvkm_wr32(device, base + 0x104, 0x00000000);
	nvkm_wr32(device, base + 0x100, 0x00000002);
	nvkm_wr32(device, base + 0x048, 0x00000003);
	nvkm_mc_intr_mask(device, subdev->type, subdev->inst, true);
	nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
	return 0;
}

static int
gk104_nvenc_oneinit(struct nvkm_engine *engine)
{
	struct gk104_nvenc *nvenc = to_gk104_nvenc(engine);
	struct nvkm_subdev *subdev = &engine->subdev;
	struct nvkm_device *device = subdev->device;
	const struct firmware *fw = NULL;
	char name[32];
	u32 i;
	int ret;

	nvenc->addr = nvkm_top_addr(device, subdev->type, subdev->inst);
	if (!nvenc->addr)
		nvenc->addr = 0x1c2000;

	snprintf(name, sizeof(name), "nouveau/nv%02x_fuc%03x",
		 device->chipset, nvenc->addr >> 12);
	ret = request_firmware(&fw, name, device->dev);
	if (ret) {
		nvkm_warn(subdev, "unable to load firmware %s (%d)\n", name, ret);
		return ret;
	}

	if (fw->size < 0xb400) {
		nvkm_error(subdev, "firmware %s too small (%zu bytes)\n",
			   name, fw->size);
		release_firmware(fw);
		return -EINVAL;
	}

	ret = nvkm_memory_new(device, NVKM_MEM_TARGET_INST,
			      ALIGN(fw->size, 256), 256, false, &nvenc->core);
	if (ret) {
		release_firmware(fw);
		return ret;
	}

	nvkm_kmap(nvenc->core);
	for (i = 0; i + 4 <= fw->size; i += 4)
		nvkm_wo32(nvenc->core, i, *(const u32 *)(fw->data + i));
	if (i < fw->size) {
		u32 tail = 0;

		memcpy(&tail, fw->data + i, fw->size - i);
		nvkm_wo32(nvenc->core, i, tail);
	}
	nvkm_done(nvenc->core);

	release_firmware(fw);
	return 0;
}

static void *
gk104_nvenc_dtor(struct nvkm_engine *engine)
{
	struct gk104_nvenc *nvenc = to_gk104_nvenc(engine);

	nvkm_memory_unref(&nvenc->core);
	return nvenc;
}

static const struct nvkm_engine_func
gk104_nvenc_func = {
	.dtor = gk104_nvenc_dtor,
	.oneinit = gk104_nvenc_oneinit,
	.init = gk104_nvenc_init,
	.fini = gk104_nvenc_fini,
	.intr = gk104_nvenc_intr,
	.cclass = &gk104_nvenc_cclass,
	.sclass = {
		{ -1, -1, GK104_NVENC },
		{}
	},
};

int
gk104_nvenc_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
		struct nvkm_nvenc **pnvenc)
{
	struct gk104_nvenc *nvenc;
	int ret;

	if (!(nvenc = kzalloc(sizeof(*nvenc), GFP_KERNEL)))
		return -ENOMEM;

	*pnvenc = &nvenc->base;
	ret = nvkm_engine_ctor(&gk104_nvenc_func, device, type, inst, true,
			       &nvenc->base.engine);
	if (ret) {
		kfree(nvenc);
		*pnvenc = NULL;
	}

	return ret;
}

MODULE_FIRMWARE("nouveau/nve4_fuc1c2");
