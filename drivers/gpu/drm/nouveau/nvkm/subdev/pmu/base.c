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
#include "priv.h"

#include <core/firmware.h>
#include <core/memory.h>
#include <subdev/mmu.h>
#include <subdev/timer.h>

bool
nvkm_pmu_fan_controlled(struct nvkm_device *device)
{
	struct nvkm_pmu *pmu = device->pmu;

	/* Internal PMU FW does not currently control fans in any way,
	 * allow SW control of fans instead.
	 */
	if (pmu && (pmu->func->code.size || pmu->ext.active))
		return false;

	/* Default (board-loaded, or VBIOS PMU/PREOS) PMU FW on Fermi
	 * and newer automatically control the fan speed, which would
	 * interfere with SW control.
	 */
	return (device->chipset >= 0xc0);
}

void
nvkm_pmu_pgob(struct nvkm_pmu *pmu, bool enable)
{
	if (pmu && pmu->func->pgob)
		pmu->func->pgob(pmu, enable);
}

bool
nvkm_pmu_elpg_enabled(struct nvkm_pmu *pmu)
{
	return pmu && pmu->ext.active && pmu->func->elpg_allow;
}

static int
__nvkm_pmu_elpg_allow(struct nvkm_pmu *pmu, int engine)
{
	int ret = 0;

	if (pmu->elpg.disallow_cnt[engine] > 0)
		pmu->elpg.disallow_cnt[engine]--;
	if (pmu->elpg.faulted[engine])
		return -EIO;
	if (pmu->elpg.disallow_cnt[engine] == 0 && pmu->elpg.initialized[engine]) {
		if (engine != NVKM_PMU_ELPG_GR || pmu->elpg.gr_bound)
			ret = pmu->func->elpg_allow(pmu, engine);
	}
	return ret;
}

static int
__nvkm_pmu_elpg_disallow(struct nvkm_pmu *pmu, int engine)
{
	int ret = 0;

	if (pmu->elpg.faulted[engine]) {
		pmu->elpg.disallow_cnt[engine]++;
		return -EIO;
	}

	if (pmu->elpg.disallow_cnt[engine] == 0 && pmu->elpg.initialized[engine]) {
		if (engine != NVKM_PMU_ELPG_GR || pmu->elpg.gr_bound) {
			ret = pmu->func->elpg_disallow(pmu, engine);
			if (ret)
				pmu->elpg.faulted[engine] = true;
		}
	}
	pmu->elpg.disallow_cnt[engine]++;
	return ret;
}

int
nvkm_pmu_elpg_allow(struct nvkm_pmu *pmu, int engine)
{
	int ret;

	if (!nvkm_pmu_elpg_enabled(pmu))
		return 0;
	if (engine != NVKM_PMU_ELPG_GR && engine != NVKM_PMU_ELPG_MS)
		return -EINVAL;

	mutex_lock(&pmu->elpg.mutex);
	ret = __nvkm_pmu_elpg_allow(pmu, engine);
	mutex_unlock(&pmu->elpg.mutex);
	return ret;
}

int
nvkm_pmu_elpg_disallow(struct nvkm_pmu *pmu, int engine)
{
	int ret;

	if (!nvkm_pmu_elpg_enabled(pmu))
		return 0;
	if (engine != NVKM_PMU_ELPG_GR && engine != NVKM_PMU_ELPG_MS)
		return -EINVAL;

	mutex_lock(&pmu->elpg.mutex);
	ret = __nvkm_pmu_elpg_disallow(pmu, engine);
	mutex_unlock(&pmu->elpg.mutex);
	return ret;
}

int
nvkm_pmu_elpg_user_set(struct nvkm_pmu *pmu, int engine, bool allow)
{
	int ret = 0;

	if (!nvkm_pmu_elpg_enabled(pmu))
		return -ENODEV;
	if (engine != NVKM_PMU_ELPG_GR && engine != NVKM_PMU_ELPG_MS)
		return -EINVAL;

	mutex_lock(&pmu->elpg.mutex);
	if (allow && pmu->elpg.user_disallow[engine]) {
		pmu->elpg.user_disallow[engine] = false;
		ret = __nvkm_pmu_elpg_allow(pmu, engine);
	} else if (!allow && !pmu->elpg.user_disallow[engine]) {
		ret = __nvkm_pmu_elpg_disallow(pmu, engine);
		if (ret)
			__nvkm_pmu_elpg_allow(pmu, engine);
		else
			pmu->elpg.user_disallow[engine] = true;
	}
	mutex_unlock(&pmu->elpg.mutex);
	return ret;
}

int
nvkm_pmu_elpg_stat(struct nvkm_pmu *pmu, int engine, u32 *pg_stat,
		   u32 *idle_cnt, u32 *intr_stat)
{
	struct nvkm_device *device;

	if (!pmu || (engine != NVKM_PMU_ELPG_GR && engine != NVKM_PMU_ELPG_MS))
		return -EINVAL;

	device = pmu->subdev.device;
	if (pg_stat)
		*pg_stat = nvkm_rd32(device, 0x10aaa8 + engine * 4);
	if (idle_cnt)
		*idle_cnt = nvkm_rd32(device, 0x10a710 + engine * 4);
	if (intr_stat)
		*intr_stat = nvkm_rd32(device, 0x10aa80 + engine * 4);
	return 0;
}

static void
nvkm_pmu_recv(struct work_struct *work)
{
	struct nvkm_pmu *pmu = container_of(work, typeof(*pmu), recv.work);
	return pmu->func->recv(pmu);
}

int
nvkm_pmu_send(struct nvkm_pmu *pmu, u32 reply[2],
	      u32 process, u32 message, u32 data0, u32 data1)
{
	if (!pmu || !pmu->func->send)
		return -ENODEV;
	return pmu->func->send(pmu, reply, process, message, data0, data1);
}

static void
nvkm_pmu_intr(struct nvkm_subdev *subdev)
{
	struct nvkm_pmu *pmu = nvkm_pmu(subdev);
	if (!pmu->func->intr)
		return;
	pmu->func->intr(pmu);
}

static int
nvkm_pmu_fini(struct nvkm_subdev *subdev, enum nvkm_suspend_state suspend)
{
	struct nvkm_pmu *pmu = nvkm_pmu(subdev);

	if (!subdev->use.enabled)
		return 0;

	if (pmu->func->fini)
		pmu->func->fini(pmu);

	return 0;
}

static int
nvkm_pmu_init(struct nvkm_subdev *subdev)
{
	struct nvkm_pmu *pmu = nvkm_pmu(subdev);

	if (!pmu->func->init)
		return 0;

	return pmu->func->init(pmu);
}

static void *
nvkm_pmu_dtor(struct nvkm_subdev *subdev)
{
	struct nvkm_pmu *pmu = nvkm_pmu(subdev);
	nvkm_falcon_msgq_del(&pmu->msgq);
	nvkm_falcon_cmdq_del(&pmu->lpq);
	nvkm_falcon_cmdq_del(&pmu->hpq);
	nvkm_falcon_qmgr_del(&pmu->qmgr);
	nvkm_falcon_dtor(&pmu->falcon);
	if (pmu->ext.vmm) {
		if (pmu->ext.surf_vma)
			nvkm_vmm_put(pmu->ext.vmm, &pmu->ext.surf_vma);
		if (pmu->ext.vma)
			nvkm_vmm_put(pmu->ext.vmm, &pmu->ext.vma);
		if (pmu->ext.inst)
			nvkm_vmm_part(pmu->ext.vmm, pmu->ext.inst);
		nvkm_vmm_unref(&pmu->ext.vmm);
	}
	nvkm_memory_unref(&pmu->ext.surf);
	nvkm_memory_unref(&pmu->ext.ucode);
	nvkm_memory_unref(&pmu->ext.inst);
	nvkm_blob_dtor(&pmu->ext.fw);
	mutex_destroy(&pmu->elpg.mutex);
	mutex_destroy(&pmu->send.mutex);
	return nvkm_pmu(subdev);
}

static const struct nvkm_subdev_func
nvkm_pmu = {
	.dtor = nvkm_pmu_dtor,
	.init = nvkm_pmu_init,
	.fini = nvkm_pmu_fini,
	.intr = nvkm_pmu_intr,
};

int
nvkm_pmu_ctor(const struct nvkm_pmu_fwif *fwif, struct nvkm_device *device,
	      enum nvkm_subdev_type type, int inst, struct nvkm_pmu *pmu)
{
	int ret;

	nvkm_subdev_ctor(&nvkm_pmu, device, type, inst, &pmu->subdev);

	mutex_init(&pmu->send.mutex);
	mutex_init(&pmu->elpg.mutex);
	for (ret = 0; ret < ARRAY_SIZE(pmu->elpg.disallow_done); ret++)
		init_completion(&pmu->elpg.disallow_done[ret]);

	INIT_WORK(&pmu->recv.work, nvkm_pmu_recv);
	init_waitqueue_head(&pmu->recv.wait);

	fwif = nvkm_firmware_load(&pmu->subdev, fwif, "Pmu", pmu);
	if (IS_ERR(fwif))
		return PTR_ERR(fwif);

	pmu->func = fwif->func;

	ret = nvkm_falcon_ctor(pmu->func->flcn, &pmu->subdev, pmu->subdev.name,
			       0x10a000, &pmu->falcon);
	if (ret)
		return ret;

	if ((ret = nvkm_falcon_qmgr_new(&pmu->falcon, &pmu->qmgr)) ||
	    (ret = nvkm_falcon_cmdq_new(pmu->qmgr, "hpq", &pmu->hpq)) ||
	    (ret = nvkm_falcon_cmdq_new(pmu->qmgr, "lpq", &pmu->lpq)) ||
	    (ret = nvkm_falcon_msgq_new(pmu->qmgr, "msgq", &pmu->msgq)))
		return ret;

	init_completion(&pmu->wpr_ready);
	return 0;
}

int
nvkm_pmu_new_(const struct nvkm_pmu_fwif *fwif, struct nvkm_device *device,
	      enum nvkm_subdev_type type, int inst, struct nvkm_pmu **ppmu)
{
	struct nvkm_pmu *pmu;
	if (!(pmu = *ppmu = kzalloc_obj(*pmu)))
		return -ENOMEM;
	return nvkm_pmu_ctor(fwif, device, type, inst, *ppmu);
}
