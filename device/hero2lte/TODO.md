# Galaxy S7 edge (hero2lte) TODO

Updated 2027-01-01. Use the WSL development checkout as the working copy.
See [test evidence](NOTES.md#build-and-test-results) and the [port and recovery plan](PORT-PLAN.md).
Keep this fork's coordination notes out of upstream PRs.

## Current hardware tests

- [x] 60-minute USB s2idle passed on `134ab6009` (1 h 00 min 09 s).
  Six successes, zero failures. See [results](NOTES.md#build-and-test-results).
- [x] Battery test on 2027-01-01. Screen-off idle 319 mA, s2idle 199 mA.
  RTC wake succeeded on battery (7/7 overall). See [measurements](NOTES.md#build-and-test-results).
- [x] Traced CPU idle and ran four battery cycles. 12 successful wakes overall.
  217 mA at 234/1248 MHz, about 176 mA at 234/208 MHz. Limits restored.
- [x] Wi-Fi/PCIe ABCCBA test complete. 18 successful wakes total. See
  [measurements](NOTES.md#build-and-test-results). Radio off alone saved little.
- [x] Check wake pin mapping against the journal with audit_wake.py.
- [x] Observe EINT mask on the phone without writes. RTC and Power both
  woke s2idle (20 successes total). Hardware mask zero at both boundaries.
- [x] Compile and simulate EINT save, verify and rollback on kernel branch
  hero2lte-deep-wake at e8bbf9395. No deployment or deep sleep test.
- [x] Cross-check the Samsung SYS_SLEEP index and firmware entry convention.
  The generic CPU idle helper would pass a null resume address.
- [x] Exclude 132 mux status offsets (ba1666c22) and test Samsung CAL on
  the host. See [retention limits](PORT-PLAN.md#clock-replay-and-memory-retention-offline-only).
- [x] Stage TOP gate restore after the main CMU pass (e4beeab12). Host tests
  cover CAL order and distinguish SICD PHY clock control from SYS_SLEEP.
- [x] Prepare and verify 98 TOP gates on the development branch (a320e8604).
  Test aborts and [Samsung firmware handoff](PORT-PLAN.md#top-preparation-and-samsung-firmware-handoff)
  on the host. Superseded for the seven remaining gates by the next change.
- [x] Handle six camera gates, guard modem sharing and check eight TOP PLLs
  in 480fa6307. See [host-only limits](PORT-PLAN.md#camera-gates-modem-sharing-and-top-plls).
- [x] Simulate [enable-only PLL recovery and display power checks](PORT-PLAN.md#pll-enable-recovery-and-display-power-checks)
  on d83555383. No hardware run or domain power-up.
- [x] Trace [screen wake and PLL frequency recovery](PORT-PLAN.md#screen-wake-and-pll-frequency-recovery)
  and simulate isolated restores and DRM failures through fbeb5dc90.
- [x] Establish DISP0 Q-channel and gate ownership, the verified
  power-up path and active PLL lock-loss recovery on 39f3f74b7. See
  [DISP0 power-up and PLL restarts](PORT-PLAN.md#disp0-power-up-and-active-pll-restarts).
  Host simulation only.
- [x] Implement the entry-side Q-channel parking, resolve the vendor
  mux bit 27 as CAL's oscillator marker on a4708d729, and pin the
  SYS_SLEEP evidence for sequencer-owned DISP0 power-down, MIF
  retention and internal wake masks. See
  [entry parking and table evidence](PORT-PLAN.md#entry-parking-and-sys_sleep-table-evidence).
  Host simulation only.
- [ ] Verify actual DISP0 power-up, link timing and first frame on the
  phone after a deep wake.
- [ ] Confirm the inferred MEMORY_MIF_TOP and CENTRAL_SEQ_MIF_OPTION
  bit meanings with PMU status readback across a real deep wake.
  Keep deep disabled until
  [the retention and recovery gates](PORT-PLAN.md#before-attempting-deep-sleep) pass.
- [ ] Prototype PCIe suspend/resume with error recovery on a separate development
  branch. Test link training, Wi-Fi reconnect and energy including transitions.
- [ ] Validate the local opp-suspend candidate on the development
  kernel after approval. Repeat longer runs at fixed suspend frequencies.
  Investigate DRAM and SoC retention separately from PCIe.
  Do not disable shared clocks or change live memory PLLs to test a guess.
- [ ] Repeat sleep cycles and verify Wi-Fi and USB recovery. Check service
  watchdog policy and RCU workaround before proposing general use.
- [ ] Verify desktop brightness on the native panel, power-key wake and GPU
  stability over repeated blank/unblank cycles.
- [ ] Check charging limits and thermal protections using safe operating conditions.

## Official kernel contribution

- [x] Prepare `omamobile-hero2lte-initial` at `b3e7dd889` on
  [#493](https://github.com/omamobile/linux-omamobile/pull/493) at `e2816cad4`.
  Three local commits cover the binding, shared layout and Edge board.
- [x] Verify 22 Exynos DT builds and binding checks. S7 DTB unchanged.
- [ ] **Blocked on test method** — validate the minimal series alone. No UFS
  or USB in that tree. Resolve the touchscreen IRQ and watchdog handoff first.
  Generic kexec refuses samsung-v0. No automatic flash or reboot.
- [ ] After #493 lands, rebase onto the official branch, check credits and
  public attribution, obtain human sign-offs, rerun kernel-pr-check with
  --merge and review the PR text with the owner before publishing.
- [ ] Separately discuss single-slot support with the Omamobile maintainers
  before proposing the device package and installer policy.

## Coordination with H0R1Z0N

- [ ] [#3](https://github.com/H0R1Z0N/linux-omamobile/issues/3) — the Edge
  preflight question was posted on 2027-01-01; the Edge kexec test itself
  is still not run. Watchdog patch `6e09b69c9` and pinctrl patch `25d346fe8`
  apply to the respective source trees (checked again before posting).
  Awaiting H0R1Z0N's reply on how the standalone S7 test handled the touch
  IRQ and the watchdog handoff.
- [x] Share S2MPS16 RTC wake results after testing. Posted as
  [#12](https://github.com/H0R1Z0N/linux-omamobile/issues/12) on 2027-01-01
  with a details comment, kept separate from
  [#9 CPU idle](https://github.com/H0R1Z0N/linux-omamobile/issues/9).
  Credit Ivaylo Ivanov for the RTC driver.
- [x] Posted the PCIe sleep measurements on
  [#5](https://github.com/H0R1Z0N/linux-omamobile/issues/5) on 2027-01-01.
- [x] USB tuning and touchscreen retry integrated in herolte-shared.
  [#1](https://github.com/H0R1Z0N/linux-omamobile/issues/1) still awaits S7 results.
- [x] Shared charging, SPI audio, keys and display findings on the
  [issue board](https://github.com/H0R1Z0N/linux-omamobile/issues).
  Recheck replies before posting more.

## Verified milestones

- [x] Development kernel on hardware, native display and GPU, USB, Wi-Fi and touch.
- [x] Four short sleeps and one 29 min 54 s sleep with RTC wake on USB.
- [x] Incremental build skill tested. All 7,504 objects reused on an unchanged
  integrated build. Image, DTB, config and Module.symvers hashes unchanged.
