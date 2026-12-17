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
- GR clock gating now follows the 390/340 trace order: the GR BLCG tables,
  the GR SLCG auxiliary table (`gk104_clkgate_slcg_init_aux_0`), then
  `0x13c810/0x13c814`, then `0x13cbe8/0x13cbec`, with `0x400100 = 0xffffffff`
  written afterward by GR init. The trace order inside
  `gk104_clkgate_slcg_init_aux_0` ends at `0x4089d4` before
  `0x13c810/0x13c814` and `0x13cbe8/0x13cbec`.
- `gk104_clkgate_blcg_init_aux_0` (`0x0884e8 = 0x44`,
  `0x08e000 = 0x4142`) was removed from the GR BLCG pack. Those are
  PPCI/PCIe initialization writes, not PGRAPH clock gating.
- The auxiliary SLCG registers `0x13cbe8 = 0x10a40000` and
  `0x13cbec = 0xff053977` belong to the GR SLCG auxiliary table, not FB.
  `gk104_fb_clkgate_slcg_init_aux_0` was removed from the FB subdev so FB
  matches the baseline tables again. Having `0x13cbe8` in FB caused the boot
  `MMIO write of 10a40000 FAULT at 13cbe8 [ PRIVRING ]` because FB init runs
  before the GR/PXBAR initialization.
- `0x13cc08` and `0x419fc0` remain omitted because they were reported
  faulting and have no corresponding write in this trace.
- The runtime trace showed GR SLCG auxiliary writes
  `0x13c810 = 0x10a40000` and `0x13c814 = 0xff053977`, included in the GR
  SLCG auxiliary table in trace order.
- For the trace-only hardware test, 29 table entries with no write in this
  capture were removed, including all 21 masked entries. The remaining
  expanded table addresses all have trace writes with matching values.
- The resume display-encoder error
  `devinit: 0x00006de8[0]: script needs OR link` was caused by
  `nv50_devinit_init()` storing the boolean `outp.sorconf.link == 2` in
  `init.link`. `init_link()` expects the raw DCB link value (returns
  `init->link == 2`), so single-link outputs (`sorconf.link == 1`) triggered
  the error and dual-link outputs got the wrong offset. It now stores
  `init.link = outp.sorconf.link`, giving offset `0` for single-link and
  `0x80` for dual-link at `R[0x6061c140]`.
- The `0x100c10` write fault of `0x00c23f90` comes from
  `gf100_fb_sysmem_flush_page_init()` (`flush_page_addr >> 8`) during the
  resume init path, not from a BLCG/SLCG table entry. The post-resume
  `0x000048` read `TIMEOUT` fault and the `0x100c10` `PRIVRING` write fault
  are still under investigation; no literal host read of `0x48` exists in
  the driver, VBIOS init scripts, or the reference traces.
- Runtime validation reported by the K3100M owner: `NvPmEnableGating` and the
  GK104 BLCG/SLCG patch have been tested in daily use and are stable.
  Video encode (NVENC) and video decode work well with the patched driver.
  At the lowest clock state, reported idle power changed from 15.5–16 W
  before the patch to 12.2–15 W after it, varying with load. Some extracted
  MMIO writes produced warnings without visible crashes and were removed; do
  not restore them without further evidence.

## Engine review against the GK104 traces

Two captures are used: `decode_and_x11_desktop_mmiotrace.log` (NVIDIA 340,
desktop/decode) and `nvenc_mmiotrace.txt` (NVIDIA 390.157, NVENC). Both are
PCI device `10de:11b6`. Addresses below are BAR0 offsets; trace addresses are
`0xf4000000 + offset`.

- GR (`0x400000`): the existing BLCG/SLCG tables match the init writes in both
  captures, including the auxiliary SLCG registers.
- PBUS (`0x001000`): both captures write `NV_PBUS_EXT_CG` (`0x001c00`) as
  `0x42` right after the bus interrupt setup and before the BAR registers.
  This is PBUS's own idle clock gating (`IDLE_CG_DLY_CNT = 2`,
  `IDLE_CG_EN = 1`), not a PGRAPH auxiliary register.  It is now programmed by
  `gf100_bus_init()` when clock gating is enabled, for the same
  GK104/106/107 chipset range as the FIFO gating.
- FB (`0x100000`): the existing BLCG/SLCG tables match the init writes,
  including `0x100d10 = 0xc244`, `0x100d30 = 0xc242`, `0x100c98 = 0x242` and
  the `0x17e0xx` broadcast entries.
- FIFO (`0x002000`, runq `0x040000`-`0x044000`): both captures program three
  clock-gating registers that Nouveau did not:
  - `0x0026a0` (`CHSW_BLKCG`) = `0x0000c242`
  - `0x0026a4` (`RLP_BLKCG`)  = `0x0000c242`
  - `0x040130 + runq * 0x2000` (`PSUBFIFO UNK130_JOE`) = `0x0000c242`
  These are now applied during FIFO init for GK104/GK106/GK107, gated by
  `NvPmEnableGating`. GK110 shares this FIFO code but is excluded until its
  values are validated. The RM runq sequence also clears the
  LBREQ/LBDAT_TIMEOUT bits in `0x04013c` and `0x04010c` (`0xfffff6ff` instead
  of Nouveau's `0xfffffeff`). That difference is left alone here: it disables
  diagnostic interrupt sources and is not needed for clock gating. `0x002528`
  (`INTR_EN_NRHOST`) is also deliberately not programmed because Nouveau has
  no handler for that vector.
- CE (`0x104000`-`0x106000`): the captures contain no CE init table, only
  CE-specific interrupt/idle registers. CE is bound through FIFO; there is no
  separate CE gating block to restore.
- NVENC (`0x1c2000`): `gk104_nvenc_init()` matches the trace writes exactly
  (`0x040`, `0x084`, `0x014`, `0xf28`, `0x010/0x01c`, ...). No change.
- VLD/PPDEC/PPPP (`0x084000`-`0x086000`): no BLCG/SLCG writes in either
  capture. Decode programming is intentionally untouched.
- PDISP (`0x610000`): the init sequence matches `gf119_disp_init()`; the
  remaining writes are runtime supervisor/modeset writes. No missing gating
  registers.
- PXBAR (`0x13b000`): `0x13c054/0x13c0d4/0x13c154/0x13c1d4` toggle
  `1 -> 0 -> 1` during init and again around modeset activity. These are
  dynamic partition controls, not static BLCG, and are not programmed.

A scan of all init-window writes with the common gating values
(`0x42/0x44/0x45/0x7f/0x242/0xc242/0xc244/0x4046`) found hits only in GR, FB,
FIFO, PBUS, PXBAR and PPCI/auxiliary ranges already covered by the existing
tables. PBUS `NV_PBUS_EXT_CG` (`0x001c00`) was the one uncovered hit and is now
programmed in bus init; FIFO was the only engine with a missing static gating
block.

## Sysfs telemetry

Registered on the PCI device (for example
`/sys/class/drm/card0/device/`):

- `gpu_busy_percent` - peak of GR/FB/VDEC/CE/VENC; now includes NVENC.
- `gpu_busy_detail` - `gr:%u fb:%u vdec:%u ce:%u venc:%u`.
- `video_decode_percent` - `PVLD | PPDEC | PPPP` busy percentage.
- `video_encode_percent` - `PVENC0` busy percentage.
- `mem_info_vram_total`, `mem_info_vram_used`.

The implementation uses the PDaemon PPWR counters at `0x10a504`-`0x10a55c`.
Counter 0 is a free-running reference (mode 3); counters 1..5 are busy
counters (mode 2) with masks GR `0x1`, FB `0x80`, VDEC `0x70`, CE `0x380000`
(`PCOPY0/1/2`) and VENC `0x20000` (`PVENC0`, confirmed by both traces). RM
programs `0x380001` for GR and all three copy engines in one slot; the driver
keeps them separate. Values are
percentages over the interval since the previous read. The first read and any
read after more than 5 seconds of idle or resume return 0 while re-priming, so
monitoring tools should sample at most once per second. The counters are
31-bit and wrap after roughly 5.3-10.6 seconds depending on the PPWR clock,
which is why the re-prime window is deliberately short; extending it requires
a wrap-safe 64-bit extension.

Decode sampling only observes the existing decode engines; it does not alter
decode programming.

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
- [ ] Test the new FIFO and PBUS `EXT_CG` gating writes with
  `NvPmEnableGating` on the K3100M: idle power, suspend/resume,
  context-switch stability, and long-run encode/decode. Video encode and
  decode are reported working well; suspend/resume still needs the remaining
  fault investigation above.
- [ ] Confirm `video_encode_percent` and `video_decode_percent` show
  activity during the now-working encode/decode workloads and stay at 0 when
  the engines are idle.
- [ ] Decide whether cumulative busy-time nodes are needed in addition to the
  instantaneous percentages.
