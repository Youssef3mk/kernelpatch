# GK104 BLCG / SLCG

- The existing BLCG GR/FB tables and PXBAR/CE auxiliary writes match
  register/value records in NVIDIA 390.157's `nv-kernel.o_binary`. The older
  K3100M trace is incomplete and from driver 340, so it is only corroborating
  evidence; the 390.157 RM is the primary source for table contents.
- The decoded RM SLCG records use `{register, value, mask}`. The shared
  initializer preserves old full writes when `mask` is zero and uses masked
  writes otherwise. Current GR/performance-counter records match 21 of 22 RM
  records; FB/LTC records match 3 of 5 after omitting `0x17ea98` and
  `0x10f280`, which faulted on the K3100M.
- Also omitted the `0x1b4124` GR/performance-counter write and the
  `0x13cbe8`/`0x13cbec` FB/LTC writes after K3100M runtime PRIVRING faults.
  The repeated `0x100c10` fault is from the existing
  `gf100_fb_sysmem_flush_page_init()` path, not a BLCG/SLCG table entry;
  investigate separately.
- Added the RM's adjacent direct-write SLCG block. The K3100M mmiotrace confirms
  102 of its 108 addresses are written. All six addresses absent from that
  older trace are now included based on the 390.157 RM table. The
  `0x13cbe8`/`0x13cbec` pair remains excluded because the newer K3100M Nouveau
  log recorded a PRIVRING fault at `0x13cbe8`.
- Runtime validation remains: test GK104 with `NvPmEnableGating` enabled,
  capture the resulting MMIO writes, and check stability, performance, and
  temperature. Gating remains disabled by default.
