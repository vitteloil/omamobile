# hero2lte notes (SM-G935F)

## Hardware facts read from the device (2026-12-27)

- Product `hero2ltexx`, model `SM-G935F`, bootloader `G935FXXU1DQJ1`,
  verified boot state `green`, warranty bit 0. Serial and account identifiers
  are intentionally not recorded here.
- SoC Exynos 8890 (`samsung,exynos8890`, `samsung,UNIVERSAL8890`), memory
  ranges `0x80000000-0xfe3fffff` and `0x880000000-0x8ffffffff`.
- UFS controller at `155a0000.ufs`, main LUN `sda` with 18 GPT partitions
  using uppercase names: `BOTA0` `sda1`, `BOTA1` `sda2`, `EFS` `sda3`,
  `PARAM` `sda4`, `BOOT` `sda5` (40 MiB), `RECOVERY` `sda6`, `OTA` `sda7`,
  `RADIO` `sda8`, `TOMBSTONES` `sda9`, `DNT` `sda10`, `PERSISTENT` `sda11`,
  `STEADY` `sda12`, `PERSDATA` `sda13`, `SYSTEM` `sda14`, `CACHE` `sda15`,
  `HIDDEN` `sda16`, `CP_DEBUG` `sda17`, `USERDATA` `sda18` (~25 GiB).
  Raw LUNs `sdb`, `sdc`, `sdd` exist; `CPEFS` is `sdd1`.
- Display: 1440x2560 panel; bootloader framebuffer at `0xe2a00000`,
  stride 5760 bytes, format `a8r8g8b8`. `SIMPLEFB_TRIG_CON="0x13960070 0x10"`
  (DECON trigger control; inherited from Exynos-Theseus/herolte work) is
  `[unverified on hero2lte — confirm first]` until `devmem 0x13960070` is read
  on this phone after boot.
- Touchscreen: `sec_touchscreen` on `14e10000.hsi2c` at `4-0048`, driver
  `sec_ts`, module id `SE0501349903`; only I²C address `0x48` is present, so
  the Samsung S6SA552 controller is used (STM FTS7 at `0x49` is not ported).
- GPIO keys: Power `gpa2-4`, Volume Down `gpa0-4`, Volume Up `gpa0-3`,
  Home `gpa0-5` (pull-up). Touch interrupt `gpa1-0`; MAX77854 interrupt
  `gpa1-6`; TSP_ID `gpe7-1`; HSI2C7 pins on `gpf1`.
- MAX77854 companion PMIC: top-level `0x66` (HSI2C1), MUIC `0x25`, fuel
  gauge `0x36`; MUIC interrupt source 3 of the top-level block.

## Backup and way back

The verified read-only backup was taken before any write, outside the repo
at `$HOME/omamobile-reference/hero2lte-backup-20261227/` (partitions except
`USERDATA`, raw LUNs `sdb`/`sdc`/`sdd`, phone-vs-host SHA-256 checked and
`SHA256SUMS` verified). `BOOT` and `RECOVERY` copies for Heimdall are staged
at `C:\omamobile-flash\backup\`. Record that `USERDATA` was
excluded and will be overwritten when the Arch root is installed.

## Buttons

- Download Mode: phone off, hold Volume Down + Home + Power, then Volume Up
  at the warning.
- Forced restart: hold Power + Volume Down about 7 s.
- No fastboot on this bootloader; no A/B slots.

## Build and test results

See [TODO.md](TODO.md) for active tests and outstanding work.

### 2027-01-01 — Development kernel 7.3.0-rc6-omamobile-push1-gd19d9a0332c7

USB connected. The S2MPS16 RTC woke the phone from s2idle after 29 min 54 s
(11:16:12 to 11:46:06 UTC, IRQ 49). Same boot, successes 4 to 5, failures 0.
USB networking, SSH and Wi-Fi returned. RCU stall detection resumed after
30 seconds. Two frozen root user units reported stop errors during resume
but were running and thawed on inspection. Wi-Fi Direct logged an unsupported
registration. No failed units. This does not measure battery drain.

The one-hour run on the same kernel entered s2idle at 11:49:09 UTC and
woke at 12:49:18 UTC via IRQ 49 (1 h 00 min 09 s). Same boot, successes
5 to 6, failures 0. USB responded within 11 seconds, SSH and Wi-Fi returned.
The same transient systemd and Wi-Fi Direct errors recurred. Both user units
were active and thawed, no failed units or watchdog timeout. The RCU timer
ran at 12:49:48 and suppression was 0 at 12:49:54. USB remained connected.
The fuel gauge exposes charge_now, capacity and temp for the battery test.

### 2027-01-01 — Battery drain on 7.3.0-rc6-omamobile-push1-gd19d9a0332c7

USB unplugged throughout. After 90 s settling, measured the MAX170xx QH
charge_counter delta divided by elapsed hours. Display disabled at each
sample. Wi-Fi enabled, with connectivity interrupted by sleep. Times UTC.

| Phase | Interval | Counter (µAh) | Mean | Capacity | Temperature |
|---|---|---|---|---|---|
| Screen off, awake | 13:06:07–13:26:10 | 3872500 → 3766000 | 318.7 mA | 98 → 95% | 29.5 → 30.0 °C |
| s2idle including entry | 13:26:10–13:46:16 | 3766000 → 3699500 | 198.5 mA | 95 → 92% | 30.0 → 28.4 °C |

The kernel entered s2idle at 13:26:11 and woke on PMIC IRQ 49 at 13:46:16.
Same boot, seven successes and no failures. Wi-Fi reconnected and RCU stall
detection resumed. Current fell by 37.7% in this single sequential comparison.
Awake samples were taken once per minute, sleep samples only at the boundaries.
Radio state and temperature can affect this result. No runtime extrapolation.

### 2027-01-01 — Suspend frequencies on development kernel d19d9a033

One USB trace recorded 65.7 s in machine_suspend. CPUs 1–7 each logged
65.7 s of s2idle residency. CPU0 has its PSCI state disabled. It spent
67.58 s of the 68 s observation in WFI. The two clusters retained 962
and 520 MHz as their cpufreq settings. This is not a measurement of busy
cycles. The device tree has no opp-suspend, so cpufreq-dt stops the
governors without requesting a specific operating point.

Four battery runs, display disabled, RTC wake on IRQ 49. Temporary scaling
maxima only in B, restored on wake. QH deltas include the entry transition.
Frequencies are the dominant policy states in time_in_state, little/big.

| Run | MHz | Seconds | QH drop (mAh) | Mean (mA) |
|---|---|---:|---:|---:|
| A1 normal | 234/1248 | 307 | 18.5 | 216.9 |
| B1 capped | 234/208 | 307 | 15 | 175.9 |
| B2 capped | 234/208 | 308 | 15 | 175.3 |
| A2 normal | 234/208 | 307 | 15 | 175.9 |

Only A1 retained the higher big-cluster setting. A2 matched the capped runs.
The 41 mA spread is not a guaranteed saving. The battery cooled from 30.1
to 28.2 °C. These runs do not isolate the remaining steady draw.
A candidate with opp-suspend at 234/208 MHz compiled and passed targeted
OPP schema validation. Only these two flags changed in the decoded DTB.
The phone still runs the original kernel. No direct clock or rail changes.

### 2027-01-01 — Wi-Fi and PCIe in s2idle, development kernel d19d9a033

Six 307-second measurement windows on battery, in A B C C B A order.
Display disabled, CPU policy states verified at 234/208 MHz during all
six sleeps. QH deltas include entry. Radio and PCIe changes happened
outside each window. Battery temperature fell from 29.8 to 27.7 °C.

| State before sleep | wlan_en users | QH drop (mAh) | Mean (mA) |
|---|---:|---|---:|
| A Wi-Fi connected | 1 | 15.0, 15.5 | 178.8 |
| B NetworkManager radio off | 1 | 15.0, 15.0 | 175.9 |
| C Radio off, PCIe host detached | 0 | 13.5, 13.0 | 155.4 |

One gauge step (0.5 mAh) is 5.9 mA over this interval. A versus B is
inconclusive. C used about 23 mA less than A. This includes host and endpoint
effects together. It excludes reconnection costs. The host remove path stops
the link, changes the PHY muxes and disables the endpoint regulator. It does
not fully power down the PHY. Both sides already advertised ASPM L0s/L1
enabled. Do not treat driver removal as a production suspend policy.

The control run after rebinding reconnected and reached 181.8 mA. The
original CPU limits, Wi-Fi and RCU monitoring were restored. Kernel counters
advanced from 12 to 18 successes with no failures. The offline wake audit
found all four expected pins in all 18 cycles, with IRQ 49 on GPA3-6 every
time. The inferred EINT mask 0xbfefbfdf has not been read back from hardware.
No deep sleep was attempted.

### 2027-01-01 — PMU readback and separate Power wake

Kernel 7.3.0-rc6-omamobile-push1-gd19d9a0332c7, USB connected. Temporary
hero2lte_wake module, one read per sample through the kernel PMU regmap.
The external wake mask (0x060c) was 0 while awake, at entry and at exit
in both cycles. GPA0-5, GPA1-6, GPA2-4 and GPA3-6 imply 0xbfefbfdf in
software. Zero means no bits masked in the observed word. This does not
prove the PMU is using that word in s2idle or explain the residual current.

- 15:41:17–15:41:49 UTC, s2idle, alarm woke on IRQ 49 (S2MPS16).
- 15:42:28–15:42:46 UTC, s2idle, Power woke on IRQ 58. Backup alarm cancelled.

Same boot, successes 18 to 20, zero failures, no failed units. RCU monitoring
restored. Probe unloaded and temporary module removed. The out-of-tree taint
bit remains until reboot. No hardware writes from the probe. No flash.

The development kernel candidate aa4f2c943 compiled for arm64 with W=1.
Strict checkpatch without sign-off and fake-regmap tests passed. No register
writes or suspend-to-RAM transitions from this candidate have run on hardware.

### 2027-01-01 — Clock and memory retention model, host only

Kernel 2a139dfbb removes 105 TOP and 27 DISP0 mux status entries from the
generic suspend cache. The clock and pinctrl objects built with W=1 using
the display configuration. Strict checkpatch passed. The [CAL harness](retention/audit.py)
passed 16 combinations of exit path, DISP0 power before and after, and
initial gate state. It checked the 98 split TOP gates and 26 MIF/DDRPHY
SYS_PWR values. Negative controls rejected the old kernel list, a zeroed
DDRPHY retention value and omitted early-wake gate restore. These results
cover reference code on a host. No flash, deep wake or power measurement.
See the [remaining dependencies](PORT-PLAN.md#clock-replay-and-memory-retention-offline-only).

### 2027-01-01 — TOP restore order and RAM boundary, host only

Kernel 8fe024d01 passed strict checkpatch and W=1 object builds for the
common, Exynos ARM64 and Exynos8890 clock drivers. The host harness compiles
excerpts from both trusted trees. Eight kernel cases checked replay across
two simulated caches, including a change between passes. Sixteen CAL sleep
cases and two SICD controls passed. Negative controls caught the wrong gate
bit, missing late pass and a spurious write to channel 2. No hardware run.
See [RAM prerequisites](PORT-PLAN.md#top-replay-and-the-ram-resume-boundary).

### 2027-01-01 — TOP entry and firmware interface, host only

Kernel b984faaae passed strict checkpatch and W=1 clock object builds.
The harness passed 113 simulated entry cases, including all 98 possible
single rejected enables, all seven blocked prerequisites, mixed initial
states and a stuck rollback bit. The latter was detected, not repaired.
Eight replay cases, 16 CAL sleep cases and two SICD controls still pass.
Five stub PSCI replies checked Samsung argument packing and error mapping.
Faults in the rollback write, cache unwind and firmware affinity were
detected. No phone run, firmware call or proof of physical RAM retention.
See [handoff evidence](PORT-PLAN.md#top-preparation-and-samsung-firmware-handoff).

### 2027-01-01 — Camera gates, CP2AP and PLL checks, host only

fdce1dec8 passed strict checkpatch and W=1 builds of the common, Exynos
ARM64 and Exynos8890 clock objects. Host tests exercised all 104 rejected
enables, six invalid camera selectors, CP2AP and its eight consumer routes,
delayed or missing lock on eight TOP PLLs, a lock loss during preparation,
and changed control words on resume. Negative controls caught the wrong
lock bit, omitted control comparison and ignored CP selection. The CAL
and PSCI stub checks also passed. No phone run or stability measurement.
See [remaining risks](PORT-PLAN.md#camera-gates-modem-sharing-and-top-plls).

### 2027-01-01 — PLL enable recovery and display power, host only

b7fd3b91c passed strict checkpatch and W=1 clock object builds. A second
host run passed with AddressSanitizer and UndefinedBehaviorSanitizer. The host
suite simulated eight TOP PLL restarts and one DISP0 PLL restart. It tested
rejected writes, lock timeout, conflicting mux status and two simultaneous
faults. The display checks covered all 16 combinations of power at save
and restore for two domains, partial states, missing PMU and read errors.
Negative controls caught an ignored mux status, missing batch lock-count
check, incorrect power mask handling and stale replay. See the [limits](PORT-PLAN.md#pll-enable-recovery-and-display-power-checks).
No firmware entry, PMU write, flash or physical screen test.

### 2027-01-01 — Screen wake and PLL frequency recovery, host only

25e752081, e3dd77b29 and ca30e3a30 passed strict checkpatch and targeted
incremental ARM64 W=1 builds. Host tests passed normally and with ASan
and UBSan. They simulated nine frequency restores, 28 ignored writes,
48 DSI status combinations, failed power and reset callbacks and a
successful retry. Two temporary regressions exposed acceptance of one
ready data lane and a duplicate clock unwind. The source checks include
Samsung DISP0 power sequencing and panel delays. No flash, phone test
or deep sleep. See [scope and remaining risks](PORT-PLAN.md#screen-wake-and-pll-frequency-recovery).

### 2027-01-01 — DISP0 power-up and PLL restarts, host only

Kernel 92b197110 passed strict checkpatch and a targeted incremental
ARM64 W=1 build of the Samsung clock objects. The host suite passed
normally and under ASan/UBSan. New cases: a full DISP0 power-up cycle
(OPTION then CONFIG then the bounded STATUS poll) ending in a
stopped-PLL frequency restore and the Q-channel snapshot replay;
power-up timeout, rejected OPTION and CONFIG writes, PMU read errors
and partial states all keep the CMU untouched; an ambiguous PLL vetoes
replay after a successful power-up; eleven restart scenarios cover
enabled-unlocked and drifted isolated PLLs, consumer and unknown-field
vetoes, dropped disable and enable writes, lock timeout, a
firmware-enabled PLL recovered back to stopped and the audio CON2
veto; plus the DISP PLL restart while the domain stays up. Five
temporary regressions (inverted isolation veto, unverified disable,
zeroed poll limit, wrong OPTION register, removed replay hook) were
all detected. No flash, phone test or deep sleep. See
[scope and limits](PORT-PLAN.md#disp0-power-up-and-active-pll-restarts).

### 2027-01-01 — Entry parking and SYS_SLEEP evidence, host only

Kernel e4cba1a5b passed strict checkpatch and a targeted incremental
ARM64 W=1 build. The host suite passed normally and under ASan/UBSan.
New source checks pin the kernel parking tables to the vendor
disp0_prev(0) by name, order and offset, pin the CAL bit-27
oscillator-marker convention, and pin twenty-two SYS_SLEEP PMU table
values including the DISP0 power-down and the MIF/DDRPHY retention
fields. New simulations cover the 47-write parking sequence, all 47
single-write rejections with their full reverse unwinds, a silently
unparked word caught by the recheck, the board gate and the hook
wiring through the suspend flow. Five temporary regressions (swapped
table order, unverified Q-channel writes, removed recheck, removed
prepare hook, oscillator marker moved to bit 26) were all detected.
No flash, phone test or deep sleep. See
[evidence and limits](PORT-PLAN.md#entry-parking-and-sys_sleep-table-evidence).

### 2027-01-01 — Issue board updates

Posted the pending drafts on H0R1Z0N's issue board: the Edge preflight
question on [#3](https://github.com/H0R1Z0N/linux-omamobile/issues/3#issuecomment-8288097189),
the PCIe sleep measurements on
[#5](https://github.com/H0R1Z0N/linux-omamobile/issues/5#issuecomment-8288097498),
and a new [#12](https://github.com/H0R1Z0N/linux-omamobile/issues/12)
for the S2MPS16 RTC wake from s2idle with a details comment. Both
patch-apply source checks for #3 were repeated before posting. The
personal-data check on every posted text was clean. No code change.

### 2027-01-01 — Branches on the forks

Pushed after a personal-data pass. Kernel `vitteloil/linux-omamobile`:
`hero2lte-deep-wake` (tip e4cba1a5b) and `omamobile-hero2lte-initial`
(b3e7dd889). A pre-push identity rewrite moved 51 commits from a
personal address to the GitHub noreply identity, so earlier local
copies of these notes may cite pre-rewrite ids (134ab6009 ->
d19d9a033, 39f3f74b7 -> 92b197110, a4708d729 -> e4cba1a5b); the notes
above were updated to the rewritten ids, and the branch tree matches
the pre-rewrite a4708d729. After the rewrite the branch shares 101
commits with the public `hero2lte` branch. Device
`vitteloil/omamobile`: `hero2lte-dev` (9e733c16), the 18 commits after
the public `hero2lte` branch rebased onto it, with the flash staging
path neutral (`C:\omamobile-flash`). Older local snapshot branches stay
local.

### 2027-01-01 — Minimal Edge branch b3e7dd889

Built 22 Exynos DTs with W=1 and dtbs_check without new warnings. Samsung
dt_binding_check passed. S7 DTB identical to e2816cad4. The only remaining
kernel-pr-check failure was missing human sign-offs. No hardware run on this branch.
