# GK104 BLCG / SLCG

- BLCG GR and FB tables were already present and match the corresponding
  register/value pairs in NVIDIA 390.157's `nv-kernel.o_binary`.
- SLCG data in that RM object uses `{register, value, mask}` records. The
  shared clock-gating initializer now preserves old full writes when `mask`
  is zero and uses masked writes otherwise. GK104 GR/performance-counter and
  FB/LTC SLCG records are wired into the existing packs.
- Runtime validation remains: test GK104 with `NvPmEnableGating` enabled,
  capture the resulting MMIO writes, and check stability, performance, and
  temperature. Gating remains disabled by default.
