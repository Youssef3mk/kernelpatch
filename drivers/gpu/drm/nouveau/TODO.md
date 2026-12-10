# GK104 BLCG / SLCG

- The existing BLCG GR/FB tables and PXBAR/CE auxiliary writes match
  register/value records in NVIDIA 390.157's `nv-kernel.o_binary`. The older
  K3100M trace does not show `0x10aa70`; its `0x08e000` value (`0x4142`) also
  differs from the 390.157 table value (`0x42`), so these need runtime review.
- The decoded RM SLCG records use `{register, value, mask}`. The shared
  initializer preserves old full writes when `mask` is zero and uses masked
  writes otherwise. The current GR/performance-counter pack covers 21 of 22
  decoded RM records; the FB/LTC pack covers 4 of 5.
- Omitted the `0x1b4124` GR/performance-counter write and `0x17ea98` FB/LTC
  masked write after GK104 runtime logs reported PRIVRING faults on those
  accesses. Re-evaluate only with register-level evidence for this board.
- Added the RM's adjacent direct-write SLCG block. The K3100M mmiotrace confirms
  102 of its 108 addresses are written, although several written values differ
  from the 390.157 table; six unobserved entries
  (`0x13cc08`/`0x13cc0c` and `0x419fc0`..`0x419fcc`) remain omitted pending
  topology-specific evidence.
- Runtime validation remains: test GK104 with `NvPmEnableGating` enabled,
  capture the resulting MMIO writes, and check stability, performance, and
  temperature. Gating remains disabled by default.
