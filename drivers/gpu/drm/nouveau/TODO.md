# GK104 BLCG / SLCG

- The existing BLCG GR/FB tables and PXBAR/CE auxiliary writes were decoded
  from NVIDIA 390.157's `nv-kernel.o_binary`. The older K3100M trace is
  incomplete and from driver 340. The supplied 390.157 `mmiotrace.log` is
  from PCI device `10de:11b6` and provides runtime evidence; it showed
  `0x08e000` written as `0x4142` rather than the decoded constant `0x42`.
- The decoded RM SLCG records use `{register, value, mask}`. The shared
  initializer preserves old full writes when `mask` is zero and uses masked
  writes otherwise. Runtime trace comparison found GR SLCG auxiliary values
  that differed from the decoded table constants; the observed 390 values are
  now used for the writes captured in the trace.
- The adjacent direct-write SLCG block has 108 decoded RM records. The 390
  trace confirms `0x13cbe8 = 0x10a40000`, now restored in the FB SLCG auxiliary
  table. `0x13cc08` and `0x419fc0` remain omitted because they were reported
  faulting and have no corresponding write in this trace.
- The runtime trace also showed GR SLCG auxiliary writes
  `0x13c810 = 0x10a40000` and `0x13c814 = 0xff053977`, now added to the source.
- For the trace-only hardware test, 29 table entries with no write in this
  capture were removed, including all 21 masked entries. The remaining 183
  expanded table addresses all have trace writes with matching values.
- The repeated `0x100c10` fault is from the existing
  `gf100_fb_sysmem_flush_page_init()` path, not a BLCG/SLCG table entry;
  investigate separately.
- Runtime validation reported by the K3100M owner: `NvPmEnableGating` and the
  GK104 BLCG/SLCG patch have been tested in daily use and are stable. At the
  lowest clock state, reported idle power changed from 15.5–16 W before the
  patch to 12.2–15 W after it, varying with load. Some extracted MMIO writes
  produced warnings without visible crashes and were removed; do not restore
  them without further evidence.

## Remaining power-management follow-up

- [ ] Compare Nouveau and NVIDIA 390 power under matching display, AC/battery,
  workload, P-state, and measurement conditions; record effective clocks,
  PCIe link speed, temperature, and fan speed.
- [ ] Investigate the remaining 12.2–15 W draw at the lowest state and identify
  which clocks, link state, or workload account for the variation.
- [ ] Test the trace-only BLCG/SLCG tables for stability, power, and Nouveau
  warnings; the removed entries may belong to paths not exercised in this
  capture.
- [ ] Verify GK104 thermal downclock and fan response at the VBIOS thresholds;
  distinguish Nouveau software actions from hardware thermal safeguards.
