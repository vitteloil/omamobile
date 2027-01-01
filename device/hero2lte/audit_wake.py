#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit one boot's hero2lte kernel journal offline. Never access registers.

Feed journalctl -k -b -o cat --no-pager on stdin. The default checks the
pin mapping only. Use --require-readback on cycles with the observer loaded.
"""

import argparse
import re
import sys

# Exynos8890 ALIVE has four eight-pin banks. The kernel's
# exynos_wkup_irq_set_wake() uses bit 2 * eint_offset + pin.
PINS = {"gpa0-5": "Home", "gpa1-6": "MAX77854", "gpa2-4": "Power",
        "gpa3-6": "S2MPS16"}
WAKE = re.compile(r"wake (enabled|disabled) for irq (\d+) \(([^)]+)\)")
IRQ = re.compile(r"PM: Triggering wakeup from IRQ (\d+)")
MASK = re.compile(r"hero2lte_wake: (enter|exit) EINT mask (0x[0-9a-f]{8})\b")


def audit(lines, require_readback=False):
    active = None
    for line in lines:
        if "PM: suspend entry (s2idle)" in line:
            if active is not None:
                yield "incomplete cycle", False
            active, frozen, reason, invalid = {}, None, None, False
            samples = []
        if active is None:
            continue
        event = WAKE.search(line)
        if event and frozen is None:
            action, irq, pin = event.groups()
            if action == "enabled":
                invalid |= irq in active and active[irq] != pin
                active[irq] = pin
            else:
                active.pop(irq, None)
        if "PM: suspend-to-idle" in line and frozen is None:
            frozen = active.copy()
        sample = MASK.search(line)
        if sample and frozen is not None:
            samples.append((sample[1], int(sample[2], 16)))
        wake = IRQ.search(line)
        if wake and frozen is not None:
            reason = wake[1]
        if "PM: suspend exit" not in line:
            continue
        active = None
        if not frozen or invalid or set(frozen.values()) != PINS.keys() or len(frozen) != len(PINS):
            yield f"unexpected or incomplete wake map {frozen}", False
            continue
        if reason not in frozen:
            yield f"unknown wake IRQ {reason}", False
            continue
        mask = 0xffffffff
        for pin in frozen.values():
            bank, offset = map(int, pin[3:].split("-"))
            mask &= ~(1 << (8 * bank + offset))
        pin = frozen[reason]
        summary = f"predicted EINT mask {mask:#010x}, IRQ {reason} {pin} ({PINS[pin]})"
        if require_readback:
            if not samples or len(samples) % 2 or any(
                phase != ("enter", "exit")[i % 2] for i, (phase, _) in enumerate(samples)
            ):
                yield f"{summary}, incomplete PMU samples", False
                continue
            values = ", ".join(f"{phase} {value:#010x}" for phase, value in samples)
            yield f"{summary}, PMU {values}", all(value == mask for _, value in samples)
        else:
            yield summary, True
    if active is not None:
        yield "incomplete cycle", False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-readback", action="store_true")
    results = list(audit(sys.stdin, parser.parse_args().require_readback))
    for index, (message, ok) in enumerate(results, 1):
        print(index, "ok" if ok else "check", message)
    if not results:
        sys.exit("No s2idle entries found")
    sys.exit(0 if all(ok for _, ok in results) else 1)
