# hero2lte port plan (Samsung Galaxy S7 edge, SM-G935F)

For current work see [TODO.md](TODO.md) and [test results](NOTES.md#build-and-test-results). The first-light description below is historical. The write policy still applies.

Single-slot Exynos 8890 phone with Samsung S-Boot. This port uses a
header-v0 `BOOT` image produced by uniLoader (`herolte_defconfig`), mainline
linux-omamobile kernel with simple-framebuffer display, USB device mode,
internal UFS root on `USERDATA`, MAX77854 MUIC USB routing and the S6SA552
touchscreen.

## Write policy

Until a single-slot `CONTRIBUTING.md` §3.1 entry is agreed with the
maintainers, the generic `flash`, `push`, `kexec`, `fastboot` and installer
paths refuse `BOOT_METHOD=samsung-v0`. Only these two partitions may be
written by hand in Download Mode with Heimdall:

- `BOOT` (`sda5`, 40 MiB): uniLoader boot image.
- `USERDATA` (`sda18`): Omamobile ext4 root (`omamobile-root`).

Never write `EFS`, `RADIO`, `CPEFS`, `BOTA*`, `PARAM`, `PERSISTENT`,
`PERSDATA`, `STEADY`, `DNT`, `TOMBSTONES`, `HIDDEN`, `CP_DEBUG`, `SYSTEM`,
`CACHE`, `OTA`, `RECOVERY`, any raw LUN, or the bootloader. Backups live
outside the repository; do not commit partition images or identifiers.

## Manual Heimdall runbook

1. Confirm the verified backup (`SHA256SUMS` outside the repo) and the PIT:
   `heimdall detect` then `heimdall print-pit --no-reboot`.
2. Enter Download Mode: power off, hold Volume Down + Home + Power, then
   Volume Up at the warning. Forced restart: hold Power + Volume Down ~7 s.
3. Write only the intended artifact(s) from a Windows-local staging folder
   (`C:\omamobile-flash`):
   - first light, Android `USERDATA` untouched:
     `heimdall flash --BOOT C:/omamobile-flash/boot.img`
   - after first-light checks pass:
     `heimdall flash --BOOT C:/omamobile-flash/boot.img --USERDATA C:/omamobile-flash/root.img`
4. Way back: restore the backed-up LineageOS `BOOT` via
   `heimdall flash --BOOT C:/omamobile-flash/backup/BOOT.img`.
   That does not restore the previous Android data; `USERDATA` now holds the
   Omamobile root after the final install.

## Boot chain

S-Boot loads a header-v0 Android boot image from `BOOT`. The image kernel is
the flat `uniLoader` binary (built from `ivoszbg/uniLoader`
`ebfce2a040b120ff16d232f30978816c8c9c1317` with upstream `herolte_defconfig`,
`TEXT_BASE=0x87000000`, `PAYLOAD_ENTRY=0x90000000`,
`RAMDISK_ENTRY=0x84000000`). `device/hero2lte/build-boot` embeds `blob/Image`,
`blob/dtb` and `blob/ramdisk` into a private copy, builds uniLoader and packs
it with an empty external ramdisk and pagesize 2048. The kernel command line
is in the board DTS `/chosen/bootargs`; uniLoader only patches the initrd
start/end properties in the embedded DTB.

## First light and root policy

`device/hero2lte/device.conf` sets `UFS_RW="userdata"`,
`INITRAMFS_ROOT_LABEL=omamobile-root`, `INITRAMFS_USB_RECOVERY=no` and
`USB_GADGET=rndis` (Windows lacks a generic CDC NCM driver; NCM remains the
default for Linux hosts). The initramfs refuses to mount Android's unlabelled
`USERDATA` and stays in the initramfs shell for the BOOT-only first-light
gate. After touch, USB/SSH, UFS and the storage guard are verified, the Arch
root is flashed to `USERDATA`.

## Single-slot CONTRIBUTING.md §3.1 checklist/request

Request: approve hero2lte as a single-slot Samsung S-Boot development target
with `BOOT_METHOD=samsung-v0`, writing `BOOT` and `USERDATA` only, with the
manual Download Mode Heimdall runbook above and a verified off-repo backup as
the way back. No A/B slots, no fastboot, no generic `flash`/`push`/installer
path until maintainers agree the entry.

## Deep sleep investigation (development kernel 134ab6009)

Only s2idle is available. The Exynos 8890 device tree uses the legacy
`arm,psci` interface. In `drivers/firmware/psci/psci.c` this selects
`psci_0_1_init`, which does not probe SYSTEM_SUSPEND. Firmware support
therefore remains unknown. Changing the compatible alone cannot establish
that the firmware will restore the board.

### Check the wake paths offline

Capture one boot with PM debug messages enabled, including entry, the
suspend-to-idle marker, wake IRQ and exit. On the host run

```sh
python3 device/hero2lte/audit_wake.py < kernel-journal.txt
```

The input is the output of `journalctl -k -b -o cat --no-pager` on the
phone. Keep the unfiltered journal private. The audit checks the four
current ALIVE sources per cycle. It uses dynamically assigned IRQ numbers.
An incomplete journal or another pin set needs investigation.

The ALIVE bank offsets in `drivers/pinctrl/samsung/pinctrl-exynos-arm64.c`
and `exynos_wkup_irq_set_wake()` in `pinctrl-exynos.c` imply bits 5 (Home),
14 (MAX77854), 20 (Power) and 30 (S2MPS16, including RTC) in an active-low
wake mask. The exynos7 fallback uses PMU offset 0x060c. The 8890 ALIVE
descriptor lacks suspend/resume and retention data. The generic setter
requires a PMU regmap from retention data. A predicted mask is neither
readback nor evidence that a wake survives power loss.

### First EINT stage (hero2lte-deep-wake, e8bbf9395)

The current PSCI debugfs version is hard-coded by psci_0_1_get_version().
It says nothing about whether firmware accepts system suspend. See the
[measured mask and independent Power wake](NOTES.md#build-and-test-results).

The temporary observer in wake-probe/ reads one register via exynos-pmu
at module load and the s2idle machine_suspend trace boundaries. It does
not program the PMU. Build externally against the exact running kernel
with Kbuild M set to the absolute wake-probe directory and MO to a scratch
output. No boot-time installation. Use only a filtered journal containing
complete probe cycles with the following strict comparison.

```sh
python3 device/hero2lte/audit_wake.py --require-readback < probe-cycles.log
bash device/hero2lte/wake-probe/test-mask.sh "$HOME/omamobile-kernel/wt-deep-wake"
```

On the original kernel the comparison should report a mismatch. The host
test simulates an unsuccessful restore and expects a diagnostic. The
candidate saves the old EINT mask at syscore suspend for PM_SUSPEND_MEM
only, checks the requested Power and PMIC lines, verifies the write and
restores the saved mask on failure or resume. It does not register platform
suspend ops. Do not select pm_test=core as a write-free test of that path.
The development display worktree remains on the original kernel.

### Firmware entry and internal masks (source comparison only)

In Samsung's GPL universal8890 tree (8890dev, cm-14.1_old_201707),
`include/soc/samsung/exynos-powermode.h` places SYS_SLEEP at index 8.
The matching `arch/arm64/boot/dts/exynos8890.dtsi` entries are 0x50077e7e,
0xffff00ff and 0xffff00ff. The vendor exynos-powermode.c programs them
after the external mask and before cal_pm_enter(). These are reference
values only. Their compatibility with our interrupt routing is unverified.

Samsung's arch/arm64/kernel/psci.c customized finisher packs affinity 3,
type 0 and ID 0 (0x03000000) and passes the physical cpu_resume entry.
On our kernel, drivers/firmware/psci/psci.c psci_cpu_suspend_enter()
treats the clear type bit as retention and passes a zero resume address.
Do not use the generic cpuidle helper or add this value as a CPU idle
state. A future platform entry must preserve the CPU context, supply a
valid physical resume address, and unwind both an early return and a real
resume. No firmware call was issued in this investigation.

### Clock replay and memory retention (offline only)

Kernel branch `hero2lte-deep-wake`, worktree `wt-deep-wake`, output
`out-deep-wake`. The branch has no platform suspend backend.

The [Samsung CAL sources maintained by 8890dev](https://github.com/8890dev/android_kernel_samsung_universal8890/tree/cm-14.1_old_201707/drivers/soc/samsung/pwrcal/S5E8890)
provide the reference sequence. Compare S5E8890-syspwr.c with both SFR
headers and Ivaylo Ivanov's Exynos8890 clock driver. From the project root,
use **trusted** local CAL and kernel trees. The test compiles and
executes extracted C functions on the host. It needs Python 3 and a C11
compiler. No device or privileges are required.

```sh
python3 device/hero2lte/retention/audit.py "$CAL_DIR" "$KERNEL_DIR"
```

- The generic Samsung syscore callback replays entire saved words. Kernel
  ba1666c22 excludes mux status from TOP and DISP0. Samsung saves 98 TOP
  muxes with mask 0xffdfffff and restores bit 21
  separately **after** the main replay. Seven more gates are enabled outside
  that split list, including CP2AP_MIF_CLK_USER. Check ownership before
  programming them. Equal offsets alone do not prove access rights.
- CAL tests the low nibble of DISP0_STATUS against 0xf at both boundaries.
  A domain off at save has no valid snapshot even if powered on at resume.
  Resolve power-domain access before touching that CMU in syscore.
- SYS_SLEEP programs MIF and DDRPHY retention and power fields to 3 while
  PAD_RETENTION_MIF is 0. The sequence also programs CENTRAL_SEQ_MIF_OPTION
  and WAKEUP_MASK_MIF, clears MEMORY_TOP_OPTION bit 4 and clears MIF
  sequencer configuration bit 16. Both exit paths set those bits again.
  These are vendor target states, not a rollback of arbitrary prior values.
  Normal resume may release pads. Early wake takes a separate path.
- The harness models symbolic registers without timing or aliasing. It
  runs CAL HWACG code. LPI, pad release, idle clock-down and firmware
  are stubbed.
  Modem audio is off. No proof yet of DREX self-refresh, PLL lock, regulator
  sequencing or firmware restoring usable RAM before cpu_resume. Establish
  that contract before implementing any MIF writes. Do not run a device test.

### TOP replay and the RAM resume boundary

On hero2lte-deep-wake at e4beeab12 the syscore MMIO restore helper
preserves the current bit 21 on the 98 selected muxes for PM_SUSPEND_MEM.
After all Samsung clock caches have replayed it merges the saved gate bits
in CAL order with fresh reads. Other bits may change between passes.
This covers the restore side only. If firmware returns with a gate already
closed, preserving its value cannot open it. Resolve pre-entry gate setup,
PLL stability, power checks and the firmware handoff before a device test.

In the same Samsung tree, pwrcal-rae.h MAP_IDX uses bits 27:16 and
pwrcal-rae.c uses bits 15:0 as the register offset. NSL (bit 31) affects
locking, not the Linux register address. It confers no access permission.

**What the memory code establishes**

- In S5E8890-syspwr.c the SICD family changes PHYCGEN (bit 6 of each
  SMC_PwrMgmtMode at channel offset 0x238). The SYS_SLEEP paths tested
  here make zero writes to those four registers. The SICD positive control
  exercises all four and restores their prior values on both exits.
- S5E8890-drampara.c loads PwrMgmtTiming0..3 from the ECT timing data
  for two frequency timing sets. Its payback_sref field is a declaration.
  S5E8890-dfs.c handles frequency switches. The suspend prepare hook in
  drivers/devfreq/exynos/exynos8890_bus_mif.c selects a suspend frequency
  with a modem audio exception. None establishes a self-refresh request
  or acknowledgement for SYS_SLEEP.
- Samsung exynos-pm.c hands control to cpu_suspend. Our arm64
  arch/arm64/kernel/sleep.S cpu_resume needs executable code and page
  tables, then _cpu_resume reads sleep_save_stash and the saved stack
  before the C syscore callbacks. RAM must already be readable. Do not
  try to bring DRAM out of self-refresh in the late clock callback.
- Still missing is evidence from the matching platform firmware or PMU
  sequencer specification for entry acknowledgement, rollback before
  power loss, and restoration of all channels before the resume vector.
  The host model cannot observe these transitions. No DREX writes added.

### TOP preparation and Samsung firmware handoff

Development commit a320e8604 prepares TOP after all Samsung syscore
clock snapshots for hero2lte PM_SUSPEND_MEM only. The first 98 writes in
CAL topmux_enable() follow address order, unlike the late gate restore.
The helper skips gates already open, verifies newly set bits and rechecks
the complete group. If a check fails it clears attempted enables in
reverse order using fresh reads. A stuck gate is logged and suspend fails.
Syscore skips a failing callback during unwind, so the clock callback
also replays any earlier changes before returning an error.

At a320e8604 the entry helper only reads the four ISP sensor, two PROMISE and one
CP2AP_MIF gates. It returns -EBUSY if any is closed, unlike Samsung CAL
which sets all seven. This can prevent entry on a real board. The prior
full-register restore of these seven remains a separate ownership concern.
A set bit does not prove a running clock or stable PLL.

**What crosses the firmware boundary**

In the [8890dev Samsung tree](https://github.com/8890dev/android_kernel_samsung_universal8890/tree/cm-14.1_old_201707/arch/arm64/kernel),
suspend.c flushes the CPU context and the pointer to DRAM. sleep.S reads
sleep_save_sp, the physical context, saved stack pointer and identity map
before enabling the MMU. The Samsung kernel expects readable memory at
the resume vector. Its source cannot show whether the PMU or secure
firmware enters self-refresh, how it checks all channels, or how it
recovers after a partial transition.

- The Samsung system sleep index 132 selects the custom PSCI finisher.
  Both device trees specify SMC function 0xc4000001. The host test checks
  packed state 0x03000000, a physical resume token and zero context ID.
- A direct return of zero from the finisher becomes -EOPNOTSUPP in Samsung
  sleep.S and our arm64 suspend.c. A successful resume returns zero through
  the separate resume path. Samsung passes early_wakeup to
  exynos_wakeup_sys_powerdown() to choose CAL abort or normal exit.
- Reproduce with trusted local trees. The optional vendor argument adds
  PSCI C excerpts with a stub conduit and static checks of both ARM64
  suspend implementations. No assembly, firmware or SMC is executed.

```sh
python3 device/hero2lte/retention/audit.py \
  "$VENDOR/drivers/soc/samsung/pwrcal/S5E8890" "$KERNEL_DIR" --vendor "$VENDOR"
```

Keep platform entry disabled pending positive evidence of the PMU/firmware
memory contract. Do not infer it from a zero SMC return, a gate readback,
or a successful s2idle wake.

### Camera gates, modem sharing and TOP PLLs

Development kernel 480fa6307 supersedes the seven-gate prerequisite of
a320e8604 for hero2lte suspend to RAM. No platform suspend backend is enabled.
Use the host command above with the matching Samsung S5E8890-cmu.c,
S5E8890-dfs.c and S5E8890-pll.c in the CAL directory. The optional vendor
check compares the parent tables and PLL fields against those sources.

- Samsung CAL and Ivaylo Ivanov's clock driver expose four ISP sensor muxes
  with oscclk as their only documented parent and two PROMISE muxes with
  BUS0..2 as parents. Reject unknown selections. Prepare their bit 21 gates
  after the first 98, verify all 104 and unwind in reverse on failure. The
  six camera words still restore in the main pass, as in the CAL table.
- CP2AP_MIF_CLK_USER can source the modem. CAL's
  enable_cppll_sharing_bus012_disable() uses AP/CP arbitration, switches
  PSCDC and MIF, and disables BUS0..2. Linux lacks this handshake. Require
  the CP2AP gate open on oscclk, reject CP or reserved selections at the
  six CCORE consumers, PSCDC and MIF, and skip CP2AP writes on resume.
  These sampled conditions do not prevent concurrent modem activity.
- In the TOP block, BUS0..3 must be enabled. An inactive MFC, ISP, AUD or
  G3D PLL is accepted only when its direct mux does not select it. For each
  enabled PLL require two equal CON0 reads with bits 31 and 29 set before
  and after preparation and on resume. The 20,000-iteration cap bounds
  polling on the host and in syscore. It is not a calibrated time interval.
  Status reads do not measure frequency or jitter. The separate MIF,
  CPU, display and PCIe PLLs are outside this check.
- On hero2lte mem resume the TOP dump prefix contains the PLL registers
  and CP2AP. Skip writes to this prefix. Compare PLL control words to the
  snapshot while checking the live lock bit separately. This assumes
  firmware retained or restored the controls. A mismatch or timeout stops
  the remaining Samsung clock replay and emits a critical diagnostic.
  Syscore resume returns void, so other callbacks may still run. This is
  not a working recovery procedure. Prove the handoff and a recovery
  strategy before any deep test. The CP2AP dump entry moved earlier for all
  Exynos8890 users, including the ordinary full replay outside this guard.

### PLL enable recovery and display power checks

Kernel d83555383 on hero2lte-deep-wake extends 480fa6307 for mem suspend.
The reference is [Samsung CAL via 8890dev](https://github.com/8890dev/android_kernel_samsung_universal8890/tree/cm-14.1_old_201707/drivers/soc/samsung/pwrcal).
Use the same host command as above with pwrcal-cmu.c in the parent of the
S5E8890 directory. The test compiles trusted kernel and CAL excerpts only.

**Limited PLL recovery**

S5E8890-pll.c sets CON0 bit 31 and waits for bit 29. S5E8890-cmu.c and
pwrcal-cmu.c describe the mux status as one-hot at bits 13:12. For the
eight TOP PLLs and DISP0 PLL, require a previously enabled, locked PLL,
a retained nonzero lock count and unchanged controls apart from enable
and lock status. Both the mux request and active status must indicate
oscclk. Check the entire CMU prefix before enabling candidates, recheck
each candidate and wait for stable lock before replaying muxes. No rate
programming or disable/re-enable cycle is attempted. CP sharing still
blocks TOP recovery. MIF and CPU PLLs remain outside this path.

If a write is rejected, lock times out or controls differ, Samsung cache
replay stops. A previously restarted PLL may remain enabled. Other syscore
callbacks may still run. There is no system-level recovery for these
cases. No deep test until a recovery strategy and firmware RAM guarantees
are established.

**Display domain access**

- The board DT instantiates DISP0 for DECON0 and DSIM0. DISP1 has a
  driver descriptor but no CMU node on this board. No new node was added.
- S5E8890-pmusfr.h and S5E8890-pmu.c give the PMU status offsets 0x4084
  and 0x41a4. Use the existing non-sleeping PMU regmap. Never force power.
  At save, a low nibble of 0 skips the domain and 0xf permits access.
  A partial state, missing regmap or read error aborts entry. At resume
  require a current snapshot and power on. Otherwise skip that CMU.
  A sampled status cannot rule out power loss during a register sequence.
- Exclude 24 DISP0 gate status words and 26 DISP1 gate or mux status
  words from generic replay across Exynos8890. The board-specific guards
  apply to mem suspend. Boot setup and s2idle are unchanged.
- Samsung's disp0_prev/post and disp1_prev/post also handle Q-channels,
  manual gates and dynamic clock control. The new checks implement no
  domain power-up or panel reset. Validate those sequences and the DECON,
  DSIM and panel resume order before relying on screen recovery.

### Screen wake and PLL frequency recovery

Local hero2lte-deep-wake commits a72ce9163, f6aefb86f and fbeb5dc90.
This extends the earlier enable-only experiment. The DRM changes also
affect ordinary display startup, including common DSIM error paths.

- Check all PLLs in each bank before writing. Recheck each stopped PLL
  with both mux request and hardware status on the oscillator. Restore a
  zero lock timer, P/M/S and the two supported control bits, plus the
  audio PLL fraction. Require the saved timer to match P times 150
  (audio 3000) for lost parameters. Read back writes and require lock
  twice for a saved enabled PLL before mux replay. A late failure can
  leave earlier PLLs programmed. There is no cross-bank rollback.
- Reject a changed running PLL, persistent unlock, unknown control drift,
  ambiguous mux or conflicting nonzero timer. We still need a validated
  recovery path for those cases. The eight TOP PLLs and DISP0 PLL
  exclude the DSIM PHY PLL, which DSIM programs during link startup.
- Samsung CAL in S5E8890-pmu.c sets Q-channel bits before DISP0 power
  down and adjusts muxes. On power-up pwrcal-pmu.c checks PMU status
  before disp0_post(1). That hook writes DRCG 0x3f, clears manual gate
  controls including secure entries, then sets QCH and QSTATE controls.
  The audit checks source order only. We do not write those controls.
  Determine firmware ownership and confirm domain readiness before
  attempting any of this on the board.

Expected native DRM path for a normal wake from the driver sources

1. Exynos completes mode restore. The RPM commit tail enables DECON
   before bridges and planes. DECON obtains clocks, sets VCLK, resets
   and starts black unless taking over boot scanout.
2. Bridge pre-enable prepares the S6E3HF4 panel first (VDD3, enable
   GPIO, VCI and reset), then DSIM resumes supplies, clocks and PHY.
   Check the link PLL and all four data lanes, wait 20–21 ms and
   request the high-speed clock.
3. DSIM enables output. Panel enable sends DSC parameters, exits sleep,
   waits 120 ms, enables tearing-effect signalling, sets brightness,
   waits 34 ms and sends display-on. Plane commit follows.

A failed DECON clock call or reset blocks subsequent plane access and
completes a pending event without a frame. A failed DSIM startup blocks
its output and transfers. These void callbacks cannot cancel the whole
commit. Independent failures can still leave the panel dark. Verify
actual link timing, first frame and a second cycle on hardware before
relying on recovery. This trace does not cover simpledrm.

Based on Samsung CAL as preserved by 8890dev, Ivaylo Ivanov's clock
work and the display work of Wilson Ying and vitteloil.

### DISP0 power-up and active PLL restarts

Kernel 39f3f74b7 on hero2lte-deep-wake. Host simulation only; the
platform suspend backend is still absent and deep sleep stays disabled.

**Q-channel and gate ownership.** The vendor disp0_prev/disp0_post
hooks run inside CAL, called by blkpwr_disable/blkpwr_enable in the
vendor PMU driver: the kernel, not the firmware, owns the DISP0
Q-channel, manual-gate and DRCG writes around a power transition. The
PMU sequencer owns only DISP0_CONFIGURATION/STATUS. This kernel
already programs the QCH and QSTATE registers to QCH_DIS/0 for every
CMU at boot in exynos8890_init_clocks, and disp0_clk_regs contains
all QCH_CTRL_*, QSTATE_CTRL_* and CG_CTRL_MAN_* words, so the
snapshot replay restores that boot contract after a power cycle. The
replay deliberately does not write the vendor disp0_post values
(HWACG_QCH_ENABLE 0x000F1001, QSTATE 0x3, DRCG 0x3f); the harness
pins both the vendor constants and their absence from the driver.
DISP0_DRCG_EN lives in SYSREG_DISP0, outside every CMU cache, and
keeps its hardware default, the state this board boots with.

**Power-up path.** samsung_clk_replay gained an optional power_on
hook, attempted only when a saved CMU reports power off on mem
resume. exynos8890_disp0_power_on mirrors the vendor sequence
through the always-on non-sleeping PMU regmap: DISP0_OPTION (0x4088)
= 0x2 with readback, DISP0_CONFIGURATION (0x4080) low nibble set to
0xF with readback, then DISP0_STATUS (0x4084) polled until 0xF within
the vendor's 10000-iteration bound. Any failure, including a partial
state rejected earlier by power_state, leaves the CMU skipped with a
diagnostic; the screen stays dark but the rest of the replay runs.
Power-up alone does not prove link timing or a first frame; those
still need a hardware wake test.

**Active PLL recovery.** exynos8890_restore_pll now classifies each
TOP and DISP0 PLL on mem resume:

| Live state | Snapshot | Isolated on oscclk | Action |
|---|---|---|---|
| stopped | valid | yes | reprogram, enable if saved enabled (as before) |
| enabled, intact, locked | valid | not checked | accept after the stability wait |
| enabled, intact, never locks | valid | yes | verified disable, re-enable, wait |
| enabled, known fields drifted | valid | yes | verified disable, reprogram, re-enable, wait |
| enabled, any drift | valid | no | reject: a consumer may be on the PLL |
| any | drift outside P/M/S, bit 26, bit 5, audio K | any | reject: analogue settings are never guessed |
| any | enabled but unlocked, or a conflicting timer | any | reject |

Every write is read back; the disable step is verified before any
reprogramming; both recovery passes re-check isolation immediately
before the enable. The entry side is unchanged: top_plls still
refuses suspend on an unlocked PLL instead of restarting one live.
A restart is a sampled guarantee: the mux status can change between
the check and the write.

Remaining before any deep test: hardware validation of power-up, link
timing and first frame. The board DT has no DISP0 genpd; if power_on
fails, later DRM resume could still touch the unpowered CMU, which
the decon8890 enabled guards only partly cover.

### Entry parking and SYS_SLEEP table evidence

Kernel a4708d729 on hero2lte-deep-wake. Host simulation only.

**Bit 27 resolved.** pwrcal_mux_set_src() in the vendor CAL sets bit
27 of a user mux when selecting source 0 and clears it when selecting
source 1; user muxes return without polling the status word. The
disp0_prev(0) pair (select bit 12 to 0, bit 27 to 1) is therefore the
vendor's ordinary switch-to-oscillator sequence. No unknown control
bit remains in the DISP0 parking path.

**Entry parking.** exynos8890_disp0_prepare mirrors disp0_prev(0) for
hero2lte mem suspend: arm the Q-channel handshake (bit 0) on the same
twenty controllers, then park the same twenty-seven user muxes on
oscclk, in vendor order, after the DISP0 snapshot was taken and while
the display stack is already suspended. Every write is read back, the
group is rechecked against a late drop, and any failure unwinds in
reverse order from the recorded prior words and vetoes the suspend.
The harness pins the kernel tables against S5E8890-pmu.c by name,
order and offset, and exercises all forty-seven writes, every single
rejected write with its full unwind, and the recheck.

**SYS_SLEEP table evidence (DREX and internal wake routing).** The
pmu_config/pmu_option tables in S5E8890-syspwr.c, SYS_SLEEP column
(index 8, enum pinned by the harness):

- DISP0_SYS_PWR_REG = 0x0: the sequencer powers the domain off during
  SYS_SLEEP. Entry parking and the resume power_on hook are both
  required; nothing else brings DISP0 back.
- MIF/DDRPHY: MEMORY_MIF_TOP = 3, RETENTION_DDRPHY = 3,
  PWR_DDRPHY = 3, LOGIC_RESET_DDRPHY = 0, DDRPHY_CLKSTOP = 0,
  DDRPHY_DLL_CLK = 0, DDRPHY_ISO = 1 and PAD_ISOLATION_MIF = 1, while
  PAD_RETENTION_MIF = 0 and PAD_RETENTION_LPDDR4 = 0. The PHY keeps
  power and retention with its pads isolated; no DRAM pad retention is
  programmed. Together with the zero SMC_PwrMgmtMode writes in the
  SYS_SLEEP path, DRAM self-refresh entry and exit are owned by the
  PMU central sequencer (CENTRAL_SEQ_OPTION = 0xFF0002,
  CENTRAL_SEQ_MIF_OPTION = 0x10, armed by set_pmu_central_seq and
  set_pmu_central_seq_mif), not by Linux and not by CAL register
  writes. This is source-level evidence, not a specification: the bit
  meanings of MEMORY_MIF_TOP = 3 and MIF_OPTION bit 4 stay inferred,
  and PAD_RETENTION_MIF_OPTION bit 29 (automatic wakeup, armed at
  init) is the only documented wake-side automation. Confirmation on
  hardware needs PMU status readback across a real deep wake.
- Internal wake routing: the vendor sets WAKEUP_MASK bit 30 at entry
  of every sleep mode and clears it on both exits, and programs
  WAKEUP_MASK_MIF = 0x13 for SYS_SLEEP. This board's two measured
  wake sources (Power on GPA2-4 and the S2MPS16 alarm on GPA3-6) are
  external EINTs covered by the staged EINT mask; no internal source
  of this board appears in the vendor masks beyond the sequencer-side
  MIF bits. The harness pins all of these values.

### Before attempting deep sleep

1. Trace the computed mask and verify the PMU mapping without writing it.
   Check source-specific wake events, including Power and the PMIC alarm.
   Validate the other three internal wake masks against the matching
   Samsung board source. Do not copy a fixed mask from a log.
2. Prove PCIe link teardown and recovery separately from interrupt wake.
   Check UFS link recovery, USB PHY, watchdog and clock restoration. The
   filesystem depends on UFS. Any storage error stops this investigation.
3. Compare Samsung's `drivers/soc/samsung/exynos-pm.c` and
   `exynos-powermode.c` SYS_SLEEP preparation and early-wake unwind with
   this board's PMU, DRAM retention and clock dependencies. Resolve the
   firmware entry method before adding a platform suspend backend.
4. Keep deep sleep disabled until a separately reviewed recovery procedure
   and explicit hardware test approval. An RTC alarm alone is insufficient
   if the external interrupt controller loses its state.

## Historical limitations at first light

No DECON/DSIM panel driver or brightness control (simple-framebuffer only);
GPU uses llvmpipe (no Panfrost userspace); no Wi-Fi/BT, modem, audio,
cameras, sensors, charging control or suspend/resume. Generic installer and
OTA paths are intentionally refused.
