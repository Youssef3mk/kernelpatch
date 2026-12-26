/* SPDX-License-Identifier: MIT */
#include "priv.h"

#include <subdev/pmu.h>
#include <nvif/class.h>

static void
gk104_msppp_init(struct nvkm_falcon *msppp)
{
	struct nvkm_device *device = msppp->engine.subdev.device;

	if (!nvkm_pmu_elpg_disallow(device->pmu, NVKM_PMU_ELPG_MS)) {
		nvkm_wr32(device, 0x086010, 0x0000ffd2);
		nvkm_wr32(device, 0x08601c, 0x0000fff2);
	}
	nvkm_pmu_elpg_allow(device->pmu, NVKM_PMU_ELPG_MS);
}

static const struct nvkm_falcon_func
gk104_msppp = {
	.init = gk104_msppp_init,
	.sclass = {
		{ -1, -1, GF100_MSPPP },
		{}
	}
};

int
gk104_msppp_new(struct nvkm_device *device, enum nvkm_subdev_type type, int inst,
		struct nvkm_engine **pengine)
{
	return nvkm_msppp_new_(&gk104_msppp, device, type, inst, pengine);
}
