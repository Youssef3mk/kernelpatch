# GK104 BLCG / SLCG

- The existing BLCG GR/FB tables and PXBAR/CE auxiliary writes match
  register/value records in NVIDIA 390.157's `nv-kernel.o_binary`. The older
  K3100M trace is incomplete and from driver 340, so it is only corroborating
  evidence; the 390.157 RM is the primary source for table contents.
- The decoded RM SLCG records use `{register, value, mask}`. The shared
  initializer preserves old full writes when `mask` is zero and uses masked
  writes otherwise. Current decoded GR/PC and FB masked SLCG records match all
  RM records except the three masked accesses omitted after K3100M faults:
  `0x1b4124`, `0x17ea98`, and `0x10f280`.
- The adjacent direct-write SLCG block has 108 decoded RM records. The current
  source includes all 100 non-faulting records; it omits eight
  addresses in faulting pairs/groups: `0x13cbe8`/`0x13cbec`,
  `0x13cc08`/`0x13cc0c`, and `0x419fc0`..`0x419fcc`. The first pair was
  observed faulting at `0x13cbe8`; the latter groups faulted at
  `0x13cc08` and `0x419fc0` on the K3100M.
- The repeated `0x100c10` fault is from the existing
  `gf100_fb_sysmem_flush_page_init()` path, not a BLCG/SLCG table entry;
  investigate separately.
- Runtime validation remains: test GK104 with `NvPmEnableGating` enabled,
  capture the resulting MMIO writes, and check stability, performance, and
  temperature. Gating remains disabled by default.
