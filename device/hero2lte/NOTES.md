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

(Filled in after the last build and on-device verification; no identifiers or
private data.)
