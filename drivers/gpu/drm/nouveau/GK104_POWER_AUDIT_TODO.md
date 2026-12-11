# GK104 Nouveau power, performance, and stability audit

Priority-ordered execution checklist for the local Nouveau tree, GK104 VBIOS,
and NVIDIA Linux 390.157 RM reference. This is an investigation and validation
plan; it does not authorize unreviewed register writes.

## Scope and guardrails

- [ ] Keep **kernel dynamic reclocking out of scope**. Reclocking remains
  userspace-owned; kernel PM, gating, and diagnostic changes must not set
  clocks, voltages, or p-states or compete with the userspace reclocker.
- [ ] Keep `NvPmEnableGating=false` as the default. Do not enable new gating
  writes until their source, ordering, power-state requirements, and hardware
  validation are recorded.
- [ ] Preserve the existing known-good fault exclusions documented in
  `TODO.md`: masked SLCG `0x1b4124`, `0x17ea98`, `0x10f280`; direct SLCG
  `0x13cbe8`, `0x13cc08`, `0x419fc0`. Do not re-enable based solely on a match
  in RM. Investigate the separate repeated `0x100c10` fault in
  `gf100_fb_sysmem_flush_page_init()`.
- [ ] Treat `mmiotrace_340driver.log` as a 340-series corroborating trace only;
  it is not evidence of 390.157 behavior. Collect a fresh trace on the target
  GK104 with 390.157 before comparing trace order or values.
- [ ] Never unbind/rebind a live PCI device while ABI16 channels are active or
  while the device is runtime-suspended. Use reboot-based A/B testing, or
  unload Nouveau only from a TTY after all clients/channels are closed and the
  device is active. If those preconditions cannot be established, reboot.

## P0 — Establish a safe, reproducible baseline (no code changes)

- [ ] Record the exact target identity before testing: PCI vendor/device and
  subsystem IDs, VBIOS version/hash (`vbios_01_00_0.rom`), kernel commit/config,
  Nouveau module parameters, userspace stack, display topology, and whether
  the `390.157` module is actually loaded. Keep these with each run.
  **Pass:** the same card/VBIOS and software configuration can be identified
  unambiguously in every log. **Fail:** any run lacks identity or mixes driver
  versions.
- [ ] Save an unmodified boot baseline:
  `journalctl -k -b -o short-monotonic > journal-kernel.txt` and
  `dmesg --color=never > dmesg.txt`. Search both for
  `MMIO|FAULT|PRIVRING|devinit|FIFO|PGRAPH|Xid|timeout|suspend|resume`.
  **Pass:** faults and warnings are timestamped and attributable to the
  tested boot. **Fail:** a new unexplained MMIO/PRIVRING fault, devinit
  warning, FIFO/PGRAPH error, Xid, engine timeout, or suspend/resume failure.
- [ ] Inventory read-only debugfs/sysfs data before and after each run:
  mount debugfs if needed; record `/sys/class/drm/cardN/device/pstate`,
  `.../power/runtime_status`, `.../power/control`, available Nouveau debugfs
  entries under `/sys/kernel/debug/dri/N/`, and any `gpu_busy_detail` or
  `gpu_busy_signals` files. **Pass:** paths, units, and collection interval
  are recorded. **Fail:** compare measurements with missing or changed
  interfaces as if they were equivalent.
- [ ] Capture a trace only on a dedicated test boot/system. For ftrace, save
  `available_events`, `available_tracers`, selected events, and the trace
  buffer; use the narrowest available DRM, runtime-PM, and Nouveau events.
  For mmiotrace, record kernel version/config, tracer setup, and the complete
  boot/runtime sequence. **Pass:** every event can be aligned to a workload
  phase and boot. **Fail:** dropped events, truncated buffers, unknown GPU
  identity, or a trace from a different driver/card.
- [ ] Establish a repeatable idle/load workload and ambient temperature; log
  clocks, temperatures, fan state, and board power only where the sensors
  exist. Repeat each run at least three times. **Pass:** same workload,
  duration, display state, and measurement method across runs; report median
  and spread. **Fail:** use one-off readings or compare different workloads.

## P1 — Audit the 390.157 RM reference and existing register tables

- [ ] Analyze the local reference
  `NVIDIA-Linux-x86-390.157/kernel/nvidia/nv-kernel.o_binary` in Ghidra
  (and modeset binary only where relevant). Label GK104-specific routines,
  table boundaries, table format, call sites, and conditions; export the
  evidence with Ghidra function/address references. Use the 390.157 package's
  README/version metadata to confirm provenance.
  **Pass:** every extracted sequence is tied to a GK104 path and a call-site
  or table reference. **Fail:** infer hardware semantics from an isolated
  constant or an unlabelled disassembly.
- [ ] Extract and normalize RM `{reg,value}` and `{mask,reg,value}` records,
  including write width, repetition/count, ordering, polling/delay, branch
  condition, engine/subdevice, and required power/clock state. Separately
  record GR/PGRAPH engine bring-up, FB/LTC, CE instances, therm/idle gating,
  and relevant devinit/BIOS programming. Keep original order; do not sort away
  sequencing information.
  **Pass:** each record has source offset/function and decoded tuple.
  **Fail:** unresolved width/mask semantics, missing sequence context, or
  values guessed from another chipset.
- [ ] Diff the normalized RM export against the checked-out source:
  `nvkm/engine/gr/gf100.c`, `nvkm/engine/gr/gk104.c`,
  `nvkm/subdev/fb/gk104.c`, `nvkm/subdev/therm/gk104.c`, and shared helpers
  they call. Include the `NvPmEnableGating` gate and the order in which
  `clkgate_init`, `clkgate_enable`, and `clkgate_fini` execute.
  **Pass:** every difference is classified as intentional, unsupported,
  board-/fuse-dependent, already fault-excluded, or requiring evidence.
  **Fail:** unexplained delta or a supposedly matching table that drops
  ordering, masks, or repeated writes.
- [ ] Reconcile the current known comparison from `TODO.md`: 108 decoded
  direct-write SLCG records and the existing BLCG/FB/CE/PXBAR entries. Verify
  the reported omissions and fault addresses against the actual 390.157
  binary and source revision before relying on them; do not use the 340 trace
  as proof. **Pass:** a reviewed diff artifact accounts for every record,
  including the three masked and three direct-write exclusions above.
- [ ] Identify per-write preconditions: engine powered/awake, GR reset or
  initialized, PRIVRING routing/privilege state, BAR/MMIO aperture, parent
  clock state, and whether a write is legal before/after engine init or during
  teardown. Correlate with 390.157 call order and fresh mmiotrace where
  available. **Pass:** each proposed write has an explicit, evidenced safe
  phase. **Fail:** ordering is guessed or depends on a device state Nouveau
  does not guarantee.
- [ ] Record VBIOS/devinit dependencies from the local ROM and correlate
  scripts/conditions to the RM call flow. **Pass:** board-specific data and
  script preconditions are distinguished from GK104-wide constants.
  **Fail:** transplant an RM write that is conditional on another board,
  strap, fuse, or firmware path.

## P2 — Isolate faults and guarantee teardown safety

- [ ] Classify every existing and newly captured MMIO/PRIVRING fault by boot,
  timestamp, address, access direction/width, requesting engine, gating state,
  and nearest preceding operation in ftrace/mmiotrace. Specifically isolate
  the `0x100c10` sysmem flush path from the clock-gating packs.
  **Pass:** each fault has a reproducible trigger or is marked unlocalized
  with the failing test stopped. **Fail:** repeated experiments continue
  after a GPU hang or unexplained PRIVRING fault.
- [ ] For each candidate entry that faults, first disable or guard only that
  entry behind `NvPmEnableGating=false` by default; do not weaken PRIVRING
  protections or mask the error. Require evidence for any retry or alternate
  sequence. **Pass:** the suspect write disappears from the gated trace and
  the fault does not recur in the same workload. **Fail:** the fault moves,
  hangs persist, or the guard also suppresses unrelated initialization.
- [ ] Audit enable/fini symmetry and lifecycle paths (normal unload, failed
  init, runtime suspend/resume, system suspend/resume). Check engine presence
  and CE instance masks before touching engine state. **Pass:** every enabled
  path has a valid safe fini/restore path; absent engines are skipped; no
  writes occur after power-down or during inaccessible MMIO.
- [ ] Use only controlled reloads: close render/compute clients and display
  clients, verify no ABI16 channels remain, verify runtime status is `active`,
  switch to a TTY if unloading the display driver, then unload/load. Prefer a
  clean reboot between A/B parameter states. Record the exact method.
  **Pass:** no active channels or runtime-suspended device at unbind; clean
  teardown/reprobe and no new kernel errors. **Fail:** any precondition is
  unknown or teardown generates faults.

## P3 — Validate runtime PM and gated clocking (still no kernel reclocking)

- [ ] Verify runtime-PM transitions across idle, render/compute load, client
  close, and suspend/resume. Record `runtime_status`, runtime-PM counters
  where exported, debugfs state, pstate readout, and dmesg/journal timestamps.
  **Pass:** transitions complete without errors, and PM does not write/change
  clocks or p-states behind userspace. **Fail:** a PM transition stalls,
  conflicts with userspace pstate requests, or access occurs while suspended.
- [ ] Verify `pstate` is observed, not kernel-driven. Capture the pstate/clock
  state before/during/after a userspace reclock workload in both gating modes.
  **Pass:** userspace remains sole owner and requested states continue to
  work; gating changes do not introduce a clock/pstate policy. **Fail:** any
  new kernel clock/voltage/pstate programming or regression in userspace
  reclocking.
- [ ] Trace GR, FB/LTC, CE0/CE1/CE2, and therm gating pack ownership and hook
  order. Confirm each pack is gated by `NvPmEnableGating`, default false,
  across init/enable/fini and all suspend/resume paths. Test only entries
  cleared by the P1 review; retain fault exclusions until separately proven.
  **Pass:** disabled mode emits no optional gating writes; enabled mode emits
  only reviewed writes in the documented order; rollback restores safe RUN
  state. **Fail:** gating runs when disabled, an unreviewed entry executes,
  or fini runs too late.
- [ ] Run reboot-based A/B with identical workload and `NvPmEnableGating=false`
  versus `true`, with at least three idle and three sustained-load samples
  per mode. Capture dmesg/journal, ftrace/MMIO evidence, pstate/clocks,
  temperature/fan, and board power where exposed. **Pass:** no new fault,
  hang, rendering/compute error, or userspace reclocking regression; report
  median and spread for power/temperature and identify a measurable benefit
  or neutral result. **Fail:** instability, worse thermals/power outside
  measurement spread, or unverifiable sensor data. Keep default false unless
  all checks pass and the evidence is reviewed.

## P4 — Busy-signal correctness and submission/sync cost

- [ ] Validate `gpu_busy_detail` and `gpu_busy_signals` at idle and under
  isolated GR, FB/memory, VDEC, and each present/bound CE workload. Capture
  raw idle maps and armed engine masks from the new `gpu_busy_signals` sysfs
  attribute (`mask`, `ctrl`, and `count` for the reference slot and four
  engine slots). The GK104 CE selector now includes CE0-2 (`0x00380000`),
  matching the three-engine Nouveau topology and a three-bit CE mask in the
  390.157 RM code that writes PPWR idle-map registers. Sample counters before,
  during, and after each workload; correlate with ftrace and the known engine
  topology. The diagnostic and mask are implemented but still require GK104
  hardware validation.
  **Pass:** the relevant engine becomes busy during its workload, returns
  idle after completion, absent/unbound engines are not counted, and idle
  maps agree with independent trace evidence. **Fail:** false idle/busy,
  counter underflow/wrap, missing bound CE instance, or unexplained
  disagreement. Do not tune the signal based only on aggregate utilization.
- [ ] Profile `DRM_NOUVEAU_EXEC`, `DRM_NOUVEAU_VM_BIND`, and userspace/NVK
  syncobj wait/churn. Discover available events first through
  `/sys/kernel/tracing/available_events`; capture only present events, plus
  function/tracepoint data for ioctl duration and waits. Pair with a fixed
  workload and userspace frame/submit timings.
  **Pass:** attribute time to kernel ioctl/VM binding, GPU execution, or
  userspace/WSI/sync waits with repeatable traces. **Fail:** infer kernel
  bottlenecks from FPS alone or compare unlike workloads. Patch only after a
  trace identifies a kernel-side hot path.
- [ ] Preserve baseline traces and results before any overhead optimization.
  **Pass:** change improves the identified kernel metric without new
  faults, stalls, busy-signal errors, or userspace sync regressions.
  **Fail:** metric improvement is within run-to-run noise or merely shifts
  cost to WSI/userspace.

## P5 — Evaluate Color & Z / framebuffer compression without destabilizing

- [ ] Audit `nvkm/subdev/fb/ramgk104.c`, `nvkm/subdev/fb/gk104.c`, shared
  MMU/PTE code, and legacy GEM plus UVMM/NVK mapping paths. Document large
  page selection, PTE kind/compression tags, eligibility constraints,
  alignment, clear/compression metadata handling, and RM 390.157/VBIOS
  conditions. **Pass:** each tested allocation's mapping and eligibility
  are attributable to source and logged diagnostics. **Fail:** infer
  compression solely from frame rate or reuse a kind/page-size assumption
  from another architecture.
- [ ] Compare equivalent compressed-eligible and uncompressed workloads in
  legacy GEM and UVMM/NVK, with stable clocks and identical content. Collect
  available memory/bandwidth counters, ftrace submission cost, temperature,
  fan, board power, and dmesg/journal. **Pass:** demonstrate bandwidth or
  power/thermal change beyond measurement spread with correct output and no
  faults. **Fail:** visual corruption, memory/VM errors, PRIVRING/MMIO faults,
  hangs, or a result not distinguishable from noise.
- [ ] Change page-size/PTE-kind behavior only after a focused reproducible
  failure or measured regression; use small isolated patches and run both
  legacy GEM and UVMM/NVK tests. **Pass:** output correctness, mapping
  stability, and the measured target all improve or remain non-regressed.
  **Fail:** any corruption or instability; revert the candidate patch and
  retain the previous known-good mapping.

## Completion gate

- [ ] Attach the RM-to-source diff, Ghidra references, VBIOS identity,
  trace/log artifacts, A/B measurements, and per-test pass/fail results.
- [ ] Keep gating disabled by default unless the complete P0–P3 evidence
  passes. Leave unsupported or faulting register writes excluded.
- [ ] Confirm no kernel dynamic reclocking was introduced and userspace
  reclocking remains operational in the final A/B run.
