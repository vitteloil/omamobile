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
