/* SPDX-License-Identifier: MIT */
#ifndef __NVKM_PMU_H__
#define __NVKM_PMU_H__
#include <core/subdev.h>
#include <core/falcon.h>

struct nvkm_memory;
struct nvkm_vma;
struct nvkm_vmm;

struct nvkm_pmu {
	const struct nvkm_pmu_func *func;
	struct nvkm_subdev subdev;
	struct nvkm_falcon falcon;

	struct nvkm_falcon_qmgr *qmgr;
	struct nvkm_falcon_cmdq *hpq;
	struct nvkm_falcon_cmdq *lpq;
	struct nvkm_falcon_msgq *msgq;
	bool initmsg_received;

	struct completion wpr_ready;

	u8 *img;
	u32 img_size;
	struct nvkm_memory *img_mem;
	struct nvkm_memory *inst;
	struct nvkm_vmm *vmm;
	u16 sw_area_base;
	u16 sw_area_size;
	struct mutex seq_mutex;
	struct mutex pg_mutex;
	struct {
		bool elpg;
		bool gr_enabled;
		bool ms_enabled;
		bool ms_user_disabled;
		bool gr_dbg_hold;
		u32 gr_disallow;
		u32 ms_disallow;
		u16 gr_stat_off;
		u16 ms_stat_off;
		u8 gr_stat_size;
		u8 ms_stat_size;
		struct completion disallow_done[2];
	} pg;
	struct {
		bool enabled;
		struct completion init_done;
		u32 events;
		u8 last_dir;
		u8 last_group;
		u8 last_pct;
	} perfmon;

	struct {
		struct mutex mutex;
		u32 base;
		u32 size;
	} send;

	struct {
		u32 base;
		u32 size;

		struct work_struct work;
		wait_queue_head_t wait;
		u32 process;
		u32 message;
		u32 data[2];
	} recv;
};

int nvkm_pmu_send(struct nvkm_pmu *, u32 reply[2], u32 process,
		  u32 message, u32 data0, u32 data1);
void nvkm_pmu_pgob(struct nvkm_pmu *, bool enable);
bool nvkm_pmu_fan_controlled(struct nvkm_device *);
int nvkm_pmu_pg_cmd(struct nvkm_pmu *, u8 engine_id, u8 msg);
bool nvkm_pmu_elpg_enabled(struct nvkm_pmu *);
bool nvkm_pmu_owns_idle_counters(struct nvkm_pmu *);
u32 nvkm_pmu_inst_bind_addr(struct nvkm_pmu *);
int nvkm_pmu_vmm_map(struct nvkm_pmu *, struct nvkm_memory *, u32 size,
		     struct nvkm_vma **);
void nvkm_pmu_vmm_unmap(struct nvkm_pmu *, struct nvkm_vma **);
int nvkm_pmu_pg_eng_buf(struct nvkm_pmu *, u8 buf_idx, bool load,
			u64 dma_addr, u32 size);
struct nvkm_pmu_pg_info {
	bool elpg;
	bool enabled;
	bool dbg_hold;
	u32 disallow;
	u32 idlefilth;
	u16 stat_off;
	u8 stat_size;
	u32 stat[16];
	bool stat_valid;
};

int nvkm_pmu_pg_enable(struct nvkm_pmu *, u8 engine_id, bool enable);
int nvkm_pmu_pg_ms_enable(struct nvkm_pmu *, bool enable);
int nvkm_pmu_pg_ms_pstate(struct nvkm_pmu *, u32 mem_khz);
bool nvkm_pmu_ms_dmi_armed(struct nvkm_pmu *);
int nvkm_pmu_pg_disallow(struct nvkm_pmu *, u8 engine_id);
int nvkm_pmu_pg_allow(struct nvkm_pmu *, u8 engine_id);
void nvkm_pmu_pg_stat_log(struct nvkm_pmu *, u8 engine_id);
int nvkm_pmu_pg_info(struct nvkm_pmu *, u8 engine_id, struct nvkm_pmu_pg_info *);
int nvkm_pmu_pg_dbg_set(struct nvkm_pmu *, u8 engine_id, bool enable);
int nvkm_pmu_perfmon_query(struct nvkm_pmu *, u16 samples[7], u32 *events,
			   u8 *last_dir, u8 *last_group, u8 *last_pct);

int gt215_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gf100_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gf119_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gk104_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gk110_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gk208_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gk20a_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gm107_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gm200_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gm20b_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gp102_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);
int gp10b_pmu_new(struct nvkm_device *, enum nvkm_subdev_type, int inst, struct nvkm_pmu **);

/* interface to MEMX process running on PMU */
struct nvkm_memx;
int  nvkm_memx_init(struct nvkm_pmu *, struct nvkm_memx **);
int  nvkm_memx_fini(struct nvkm_memx **, bool exec);
void nvkm_memx_wr32(struct nvkm_memx *, u32 addr, u32 data);
void nvkm_memx_wait(struct nvkm_memx *, u32 addr, u32 mask, u32 data, u32 nsec);
void nvkm_memx_nsec(struct nvkm_memx *, u32 nsec);
void nvkm_memx_wait_vblank(struct nvkm_memx *);
void nvkm_memx_train(struct nvkm_memx *);
int  nvkm_memx_train_result(struct nvkm_pmu *, u32 *, int);
void nvkm_memx_block(struct nvkm_memx *);
void nvkm_memx_unblock(struct nvkm_memx *);
#endif
