/* SPDX-License-Identifier: MIT */
#include "priv.h"

#include <core/gpuobj.h>
#include <core/object.h>

#include <nvif/class.h>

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

static void *
gk104_nvenc_dtor(struct nvkm_engine *engine)
{
	return nvkm_nvenc(engine);
}

static const struct nvkm_engine_func
gk104_nvenc = {
	.dtor = gk104_nvenc_dtor,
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
	struct nvkm_nvenc *nvenc;
	int ret;

	if (!(nvenc = *pnvenc = kzalloc(sizeof(*nvenc), GFP_KERNEL)))
		return -ENOMEM;

	ret = nvkm_engine_ctor(&gk104_nvenc, device, type, inst, true, &nvenc->engine);
	if (ret) {
		kfree(nvenc);
		*pnvenc = NULL;
	}

	return ret;
}
