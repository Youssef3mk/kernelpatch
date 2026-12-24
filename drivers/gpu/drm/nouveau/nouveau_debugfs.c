/*
 * Copyright (C) 2009 Red Hat <bskeggs@redhat.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial
 * portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE COPYRIGHT OWNER(S) AND/OR ITS SUPPLIERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 * WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */

/*
 * Authors:
 *  Ben Skeggs <bskeggs@redhat.com>
 */

#include <linux/debugfs.h>
#include <drm/ttm/ttm_device.h>
#include <drm/ttm/ttm_resource.h>
#include <nvif/class.h>
#include <nvif/if0001.h>
#include <subdev/pmu.h>
#include <subdev/volt.h>
#include "nouveau_debugfs.h"
#include "nouveau_drv.h"

static int
nouveau_debugfs_vbios_image(struct seq_file *m, void *data)
{
	struct drm_info_node *node = (struct drm_info_node *) m->private;
	struct nouveau_drm *drm = nouveau_drm(node->minor->dev);
	int i;

	for (i = 0; i < drm->vbios.length; i++)
		seq_printf(m, "%c", drm->vbios.data[i]);
	return 0;
}

static int
nouveau_debugfs_strap_peek(struct seq_file *m, void *data)
{
	struct drm_info_node *node = m->private;
	struct nouveau_drm *drm = nouveau_drm(node->minor->dev);
	int ret;

	ret = pm_runtime_get_sync(drm->dev->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev->dev);
		return ret;
	}

	seq_printf(m, "0x%08x\n",
		   nvif_rd32(&drm->client.device.object, 0x101000));

	pm_runtime_mark_last_busy(drm->dev->dev);
	pm_runtime_put_autosuspend(drm->dev->dev);

	return 0;
}

static int
nouveau_debugfs_pstate_get(struct seq_file *m, void *data)
{
	struct drm_device *drm = m->private;
	struct nouveau_debugfs *debugfs = nouveau_debugfs(drm);
	struct nvif_object *ctrl;
	struct nvif_control_pstate_info_v0 info = {};
	int ret, i;

	if (!debugfs)
		return -ENODEV;

	ctrl = &debugfs->ctrl;
	ret = nvif_mthd(ctrl, NVIF_CONTROL_PSTATE_INFO, &info, sizeof(info));
	if (ret)
		return ret;

	for (i = 0; i < info.count + 1; i++) {
		const s32 state = i < info.count ? i :
			NVIF_CONTROL_PSTATE_ATTR_V0_STATE_CURRENT;
		struct nvif_control_pstate_attr_v0 attr = {
			.state = state,
			.index = 0,
		};

		ret = nvif_mthd(ctrl, NVIF_CONTROL_PSTATE_ATTR,
				&attr, sizeof(attr));
		if (ret)
			return ret;

		if (i < info.count)
			seq_printf(m, "%02x:", attr.state);
		else
			seq_printf(m, "%s:", info.pwrsrc == 0 ? "DC" :
					     info.pwrsrc == 1 ? "AC" : "--");

		attr.index = 0;
		do {
			attr.state = state;
			ret = nvif_mthd(ctrl, NVIF_CONTROL_PSTATE_ATTR,
					&attr, sizeof(attr));
			if (ret)
				return ret;

			seq_printf(m, " %s %d", attr.name, attr.min);
			if (attr.min != attr.max)
				seq_printf(m, "-%d", attr.max);
			seq_printf(m, " %s", attr.unit);
		} while (attr.index);

		if (state >= 0) {
			if (info.ustate_ac == state)
				seq_puts(m, " AC");
			if (info.ustate_dc == state)
				seq_puts(m, " DC");
			if (info.pstate == state)
				seq_puts(m, " *");
		} else {
			if (info.ustate_ac < -1)
				seq_puts(m, " AC");
			if (info.ustate_dc < -1)
				seq_puts(m, " DC");
		}

		seq_putc(m, '\n');
	}

	/* Fermi VRAM telemetry (TODO: Live VRAM Allocation Tracking).
	 * The gpuva debugfs node only lists UVMM clients, so it stays empty
	 * on pre-UVMM chips like this GF106. Report exact TTM VRAM manager
	 * usage here instead; userland parses the VRAM: line. */
	{
		struct nouveau_drm *nouveau = nouveau_drm(drm);
		struct ttm_resource_manager *man =
			ttm_manager_type(&nouveau->ttm.bdev, TTM_PL_VRAM);
		if (man) {
			u64 used = ttm_resource_manager_usage(man);
			u64 total = nouveau->client.device.info.ram_user;
			seq_printf(m, "VRAM: %llu MiB / %llu MiB used\n",
				   (unsigned long long)(used >> 20),
				   (unsigned long long)(total >> 20));
		}
	}

	return 0;
}

static ssize_t
nouveau_debugfs_pstate_set(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *offp)
{
	struct seq_file *m = file->private_data;
	struct drm_device *drm = m->private;
	struct nouveau_debugfs *debugfs = nouveau_debugfs(drm);
	struct nvif_control_pstate_user_v0 args = { .pwrsrc = -EINVAL };
	char buf[32] = {}, *tmp, *cur = buf;
	long value, ret;

	if (!debugfs)
		return -ENODEV;

	if (len >= sizeof(buf))
		return -EINVAL;

	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;

	if ((tmp = strchr(buf, '\n')))
		*tmp = '\0';

	if (!strncasecmp(cur, "dc:", 3)) {
		args.pwrsrc = 0;
		cur += 3;
	} else
	if (!strncasecmp(cur, "ac:", 3)) {
		args.pwrsrc = 1;
		cur += 3;
	}

	if (!strcasecmp(cur, "none"))
		args.ustate = NVIF_CONTROL_PSTATE_USER_V0_STATE_UNKNOWN;
	else
	if (!strcasecmp(cur, "auto"))
		args.ustate = NVIF_CONTROL_PSTATE_USER_V0_STATE_PERFMON;
	else {
		ret = kstrtol(cur, 16, &value);
		if (ret)
			return ret;
		args.ustate = value;
	}

	ret = pm_runtime_get_sync(drm->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev);
		return ret;
	}

	ret = nvif_mthd(&debugfs->ctrl, NVIF_CONTROL_PSTATE_USER,
			&args, sizeof(args));
	pm_runtime_put_autosuspend(drm->dev);
	if (ret < 0)
		return ret;

	return len;
}

static int
nouveau_debugfs_pstate_open(struct inode *inode, struct file *file)
{
	return single_open(file, nouveau_debugfs_pstate_get, inode->i_private);
}

static struct nvkm_pstate *
nouveau_debugfs_cstate_pstate(struct nvkm_clk *clk)
{
	struct nvkm_pstate *pstate;
	int idx = 0;

	if (!clk || clk->pstate < 0)
		return NULL;

	list_for_each_entry(pstate, &clk->states, head) {
		if (idx++ == clk->pstate)
			return pstate;
	}

	return NULL;
}

static u32
nouveau_debugfs_cstate_core(struct nvkm_clk *clk, struct nvkm_cstate *cstate)
{
	const struct nvkm_domain *domain;

	for (domain = clk->domains; domain->name != nv_clk_src_max; domain++) {
		if (domain->mname && !strcmp(domain->mname, "core")) {
			u32 freq = cstate->domain[domain->name];

			return freq / (domain->mdiv ? domain->mdiv : 1000);
		}
	}

	return cstate->domain[nv_clk_src_core] / 1000;
}

static int
nouveau_debugfs_cstate_get(struct seq_file *m, void *data)
{
	struct drm_device *drm = m->private;
	struct nouveau_drm *nouveau = nouveau_drm(drm);
	struct nvkm_clk *clk = nvxx_clk(nouveau);
	struct nvkm_pstate *pstate;
	struct nvkm_cstate *cstate;
	struct nvkm_volt *volt;
	int ret;

	if (!clk)
		return -ENODEV;

	ret = pm_runtime_get_sync(drm->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev);
		return ret;
	}

	seq_printf(m, "mode: %s\n",
		   clk->cstate_req == NVKM_CLK_CSTATE_AUTO ? "auto" : "manual");
	if (clk->cstate_req != NVKM_CLK_CSTATE_AUTO)
		seq_printf(m, "requested: %d\n", clk->cstate_req);

	pstate = nouveau_debugfs_cstate_pstate(clk);
	if (!pstate) {
		seq_puts(m, "pstate: none\n");
		goto out;
	}

	seq_printf(m, "pstate: %02x\n", pstate->pstate);
	volt = nvxx_volt(nouveau);
	list_for_each_entry(cstate, &pstate->list, head) {
		int uv = volt ? nvkm_volt_map(volt, cstate->voltage,
					      clk->temp) : -ENODEV;

		seq_printf(m, "%s cstate %u: core %u MHz voltage ",
			   cstate == clk->cstate ? "*" : " ",
			   cstate->id,
			   nouveau_debugfs_cstate_core(clk, cstate));
		if (uv >= 0)
			seq_printf(m, "%d.%03d mV\n", uv / 1000, uv % 1000);
		else
			seq_puts(m, "unknown\n");
	}

out:
	pm_runtime_mark_last_busy(drm->dev);
	pm_runtime_put_autosuspend(drm->dev);
	return 0;
}

static ssize_t
nouveau_debugfs_cstate_set(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *offp)
{
	struct seq_file *m = file->private_data;
	struct drm_device *drm = m->private;
	struct nouveau_drm *nouveau = nouveau_drm(drm);
	struct nvkm_clk *clk = nvxx_clk(nouveau);
	char buf[32] = {}, *cur;
	long value;
	int req, ret;

	if (!clk)
		return -ENODEV;

	if (len >= sizeof(buf))
		return -EINVAL;

	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;

	cur = strstrip(buf);
	if (!*cur)
		return -EINVAL;

	if (!strcasecmp(cur, "auto"))
		req = NVKM_CLK_CSTATE_AUTO;
	else {
		ret = kstrtol(cur, 10, &value);
		if (ret)
			return ret;
		if (value < 0 || value > 255)
			return -EINVAL;
		req = value;
	}

	ret = pm_runtime_get_sync(drm->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev);
		return ret;
	}

	ret = nvkm_clk_cstate(clk, req);
	pm_runtime_mark_last_busy(drm->dev);
	pm_runtime_put_autosuspend(drm->dev);
	if (ret < 0)
		return ret;

	return len;
}

static int
nouveau_debugfs_cstate_open(struct inode *inode, struct file *file)
{
	return single_open(file, nouveau_debugfs_cstate_get, inode->i_private);
}

static void
nouveau_debugfs_gpuva_regions(struct seq_file *m, struct nouveau_uvmm *uvmm)
{
	MA_STATE(mas, &uvmm->region_mt, 0, 0);
	struct nouveau_uvma_region *reg;

	seq_puts  (m, " VA regions  | start              | range              | end                \n");
	seq_puts  (m, "----------------------------------------------------------------------------\n");
	mas_for_each(&mas, reg, ULONG_MAX)
		seq_printf(m, "             | 0x%016llx | 0x%016llx | 0x%016llx\n",
			   reg->va.addr, reg->va.range, reg->va.addr + reg->va.range);
}

static int
nouveau_debugfs_gpuva(struct seq_file *m, void *data)
{
	struct drm_info_node *node = (struct drm_info_node *) m->private;
	struct nouveau_drm *drm = nouveau_drm(node->minor->dev);
	struct nouveau_cli *cli;

	mutex_lock(&drm->clients_lock);
	list_for_each_entry(cli, &drm->clients, head) {
		struct nouveau_uvmm *uvmm = nouveau_cli_uvmm(cli);

		if (!uvmm)
			continue;

		nouveau_uvmm_lock(uvmm);
		drm_debugfs_gpuva_info(m, &uvmm->base);
		seq_puts(m, "\n");
		nouveau_debugfs_gpuva_regions(m, uvmm);
		nouveau_uvmm_unlock(uvmm);
	}
	mutex_unlock(&drm->clients_lock);

	return 0;
}

static const struct file_operations nouveau_pstate_fops = {
	.owner = THIS_MODULE,
	.open = nouveau_debugfs_pstate_open,
	.read = seq_read,
	.write = nouveau_debugfs_pstate_set,
	.release = single_release,
};

static const struct file_operations nouveau_cstate_fops = {
	.owner = THIS_MODULE,
	.open = nouveau_debugfs_cstate_open,
	.read = seq_read,
	.write = nouveau_debugfs_cstate_set,
	.release = single_release,
};

static int
nouveau_debugfs_elpg_get(struct seq_file *m, void *data)
{
	struct drm_device *drm = m->private;
	struct nouveau_drm *nouveau = nouveau_drm(drm);
	struct nvkm_device *device = nvxx_device(nouveau);
	struct nvkm_pmu *pmu = device ? device->pmu : NULL;
	u32 pmu_state = 0, hw_stat = 0;
	int ret;

	if (!pmu)
		return -ENODEV;

	ret = pm_runtime_get_sync(drm->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev);
		return ret;
	}

	seq_printf(m, "supported: %d\n", pmu->elpg.supported);
	seq_printf(m, "enabled: %d\n", pmu->elpg.enabled);
	seq_printf(m, "initialized: %d\n", pmu->elpg.initialized);
	seq_printf(m, "refcnt: %d\n", pmu->elpg.refcnt);

	if (pmu->elpg.initialized) {
		if (!nvkm_pmu_elpg_stat(pmu, &pmu_state, &hw_stat)) {
			seq_printf(m, "pmu_allowed: %u\n", pmu_state & 1);
			seq_printf(m, "pmu_gated: %u\n", (pmu_state >> 1) & 1);
			seq_printf(m, "pmu_hw_gated: %u\n", (pmu_state >> 2) & 1);
			seq_printf(m, "pmu_ms_allowed: %u\n", (pmu_state >> 3) & 1);
			seq_printf(m, "pmu_ms_gated: %u\n", (pmu_state >> 4) & 1);
			seq_printf(m, "pmu_abort_cnt: %u\n", pmu_state >> 8);
			seq_printf(m, "pmu_gate_cnt: %u\n", hw_stat);
		}
		seq_printf(m, "pg_stat0: 0x%08x\n", nvkm_rd32(device, 0x10aaa8));
		seq_printf(m, "pg_idlefilth0: 0x%08x\n", nvkm_rd32(device, 0x10a6c0));
		seq_printf(m, "pg_ppuidlefilth0: 0x%08x\n", nvkm_rd32(device, 0x10a6e8));
		seq_printf(m, "pg_idle_cnt0: 0x%08x\n", nvkm_rd32(device, 0x10a710));
		seq_printf(m, "pg_intren0: 0x%08x\n", nvkm_rd32(device, 0x10a760));
		seq_printf(m, "pg_intrstat0: 0x%08x\n", nvkm_rd32(device, 0x10aa80));
		seq_printf(m, "pg_psw_ctrl: 0x%08x\n", nvkm_rd32(device, 0x10a790));
		seq_printf(m, "idle_status0: 0x%08x\n", nvkm_rd32(device, 0x10a500));
		seq_printf(m, "idle_mask_supp0: 0x%08x 0x%08x\n",
			   nvkm_rd32(device, 0x10a9f0),
			   nvkm_rd32(device, 0x10a9f4));
		seq_printf(m, "idle_ctrl_supp0: 0x%08x\n", nvkm_rd32(device, 0x10aa30));
		seq_printf(m, "pgraph_status: 0x%08x\n", nvkm_rd32(device, 0x400700));
		seq_printf(m, "fecs_idle: 0x%08x gpccs_idle: 0x%08x\n",
			   nvkm_rd32(device, 0x40910c),
			   nvkm_rd32(device, 0x41a10c));
		seq_printf(m, "pg_stat4: 0x%08x\n", nvkm_rd32(device, 0x10aab8));
		seq_printf(m, "pg_idlefilth4: 0x%08x\n", nvkm_rd32(device, 0x10a6d0));
		seq_printf(m, "counter6_gr_ce: 0x%08x\n", nvkm_rd32(device, 0x10a568));
		seq_printf(m, "counter7_total: 0x%08x\n", nvkm_rd32(device, 0x10a578));
	}

	pm_runtime_mark_last_busy(drm->dev);
	pm_runtime_put_autosuspend(drm->dev);
	return 0;
}

static ssize_t
nouveau_debugfs_elpg_set(struct file *file, const char __user *ubuf,
			 size_t len, loff_t *offp)
{
	struct seq_file *m = file->private_data;
	struct drm_device *drm = m->private;
	struct nouveau_drm *nouveau = nouveau_drm(drm);
	struct nvkm_device *device = nvxx_device(nouveau);
	struct nvkm_pmu *pmu = device ? device->pmu : NULL;
	char buf[32];
	int ret;

	if (!pmu || !pmu->elpg.initialized)
		return -ENODEV;
	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';

	ret = pm_runtime_get_sync(drm->dev);
	if (ret < 0 && ret != -EACCES) {
		pm_runtime_put_autosuspend(drm->dev);
		return ret;
	}

	if (!strncmp(buf, "allow", 5))
		ret = nvkm_pmu_elpg_allow(pmu);
	else if (!strncmp(buf, "disallow", 8))
		ret = nvkm_pmu_elpg_disallow(pmu);
	else if (!strncmp(buf, "gate", 4))
		ret = nvkm_pmu_elpg_gate(pmu);
	else if (!strncmp(buf, "ungate", 6))
		ret = nvkm_pmu_elpg_ungate(pmu);
	else
		ret = -EINVAL;

	pm_runtime_mark_last_busy(drm->dev);
	pm_runtime_put_autosuspend(drm->dev);
	return ret ? ret : len;
}

static int
nouveau_debugfs_elpg_open(struct inode *inode, struct file *file)
{
	return single_open(file, nouveau_debugfs_elpg_get, inode->i_private);
}

static const struct file_operations nouveau_elpg_fops = {
	.owner = THIS_MODULE,
	.open = nouveau_debugfs_elpg_open,
	.read = seq_read,
	.write = nouveau_debugfs_elpg_set,
	.release = single_release,
};

static struct drm_info_list nouveau_debugfs_list[] = {
	{ "vbios.rom",  nouveau_debugfs_vbios_image, 0, NULL },
	{ "strap_peek", nouveau_debugfs_strap_peek, 0, NULL },
	DRM_DEBUGFS_GPUVA_INFO(nouveau_debugfs_gpuva, NULL),
};
#define NOUVEAU_DEBUGFS_ENTRIES ARRAY_SIZE(nouveau_debugfs_list)

static const struct nouveau_debugfs_files {
	const char *name;
	const struct file_operations *fops;
} nouveau_debugfs_files[] = {
	{"pstate", &nouveau_pstate_fops},
	{"cstate", &nouveau_cstate_fops},
	{"elpg", &nouveau_elpg_fops},
};

void
nouveau_drm_debugfs_init(struct drm_minor *minor)
{
	struct nouveau_drm *drm = nouveau_drm(minor->dev);
	struct dentry *dentry;
	int i;

	for (i = 0; i < ARRAY_SIZE(nouveau_debugfs_files); i++) {
		debugfs_create_file(nouveau_debugfs_files[i].name,
				    S_IRUGO | S_IWUSR,
				    minor->debugfs_root, minor->dev,
				    nouveau_debugfs_files[i].fops);
	}

	drm_debugfs_create_files(nouveau_debugfs_list,
				 NOUVEAU_DEBUGFS_ENTRIES,
				 minor->debugfs_root, minor);

	/* Set the size of the vbios since we know it, and it's confusing to
	 * userspace if it wants to seek() but the file has a length of 0
	 */
	dentry = debugfs_lookup("vbios.rom", minor->debugfs_root);
	if (!dentry)
		return;

	d_inode(dentry)->i_size = drm->vbios.length;
	dput(dentry);
}

int
nouveau_debugfs_init(struct nouveau_drm *drm)
{
	drm->debugfs = kzalloc_obj(*drm->debugfs);
	if (!drm->debugfs)
		return -ENOMEM;

	return nvif_object_ctor(&drm->client.device.object, "debugfsCtrl", 0,
				NVIF_CLASS_CONTROL, NULL, 0,
				&drm->debugfs->ctrl);
}

void
nouveau_debugfs_fini(struct nouveau_drm *drm)
{
	if (drm->debugfs && drm->debugfs->ctrl.priv)
		nvif_object_dtor(&drm->debugfs->ctrl);

	kfree(drm->debugfs);
	drm->debugfs = NULL;
}

void
nouveau_module_debugfs_init(void)
{
	nouveau_debugfs_root = debugfs_create_dir("nouveau", NULL);
}

void
nouveau_module_debugfs_fini(void)
{
	debugfs_remove(nouveau_debugfs_root);
}
