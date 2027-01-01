---
name: omamobile-kernel-build
description: Use for Omamobile kernel and device-tree development, especially hero2lte on WSL, to select a minimal target, reuse Kbuild objects and ccache, measure rebuilds, and keep release and PR checks isolated.
---

# Incremental Omamobile kernel builds

Read the local AGENTS.md first. Run from the Omamobile checkout on Linux. On Windows, use the matching WSL checkout on the Linux filesystem. Compare the branches and local changes before assuming a Windows clone is current.

## Identify a compatible build

Inspect the running kernel version if available, the source commit and status, and the previous build's `source` symlink, `.config`, `toolchain.txt` and `include/config/kernel.release`. A dirty tree can have the same release as a different build. Confirm the device fragment, compiler and output belong together. Keep the same absolute source path and one persistent, exclusive `O=` directory per worktree, config family and toolchain. Never copy individual objects across outputs or run two builders in the same output.

Example for the existing S7 edge display tree, only after confirming the pair:

```bash
export DEVICE=hero2lte KERNEL_BASE="$HOME/omamobile-kernel"
export KERNEL_DIR="$KERNEL_BASE/wt-clocks" KERNEL_OUT="$KERNEL_BASE/out-display"
readlink -f "$KERNEL_OUT/source"
git -C "$KERNEL_DIR" status -sb
cat "$KERNEL_OUT"/{include/config/kernel.release,toolchain.txt}
build=.agents/skills/omamobile-kernel-build/scripts/build
"$build" drivers/rtc/rtc-s5m.o exynos/exynos8890-hero2lte.dtb
```

The example targets are independent. Pass only what changed. The helper uses `bin/omamobile kernel-run`, the project's compiler and reproducible environment, and JOBS from the repo config. Keep paths under a mounted KERNEL_BASE and use canonical absolute paths. Its lock covers other helper invocations only. Confirm that no other build is running.

## Pick the shortest correct loop

- Documentation or userspace only: skip the kernel. Run the affected tests or packaging stages.
- DTS or DTSI: pass the affected vendor/board.dtb targets from the Makefile. Include every consumer of a shared include. Validate changed bindings and run the complete PR gate separately.
- Driver or header: compile affected path/file.o targets first. A successful object compile does not test linking, module dependencies or boot.
- Integrated development kernel: pass `Image.gz modules` plus the device DTB and any required overlays. Before packaging confirm the release and staged modules agree. Run `bin/omamobile modules`, `initramfs` and `images` as needed in dependency order with the device's usual inputs. Repackage for a changed release even when few files changed.
- Fresh output, changed configuration inputs (defconfig, fragments, Kconfig), uncertain provenance or toolchain change: use `bin/omamobile kernel` with the correct pair first. It merges the project and device fragments. The helper cannot infer which fragments produced an existing config. Do not run clean, mrproper, defconfig or a full image pipeline for each edit.
- PR validation: run `tools/kernel-pr-check -C "$KERNEL_DIR" --build "$separate_scratch" "$base" HEAD` with a dedicated scratch directory outside both trees. It replaces sources and generated DT data to compare against the base. Never point it at development outputs. Keep release builds separate and follow the release toolchain rules.

## Check the savings

Keep `.cmd`, dependency files, generated headers and `.o` files together. Kbuild decides what is stale. The helper puts a temporary clang shim in the container PATH so recorded compiler commands stay stable. If installed, ccache stores results in `.omamobile-ccache` next to the output, shared by sibling outputs, with a 5 GB limit. It does not cache linking, DTC or image packing. Do not relax dependency checks for more hits.

Time the same target twice with unchanged inputs. Check the target timestamps and the CC, LD and DTC lines. Compare ccache counter **deltas** across containers, including misses. Compiler probes also count. To test recovery, move a single object aside only in a disposable output, rebuild and compare with `cmp`. If everything rebuilds, inspect the saved .cmd, source path, config, compiler version, generated headers and timestamps before discarding anything.

Building does not authorize flashing, pushing, booting or restarting a phone.
