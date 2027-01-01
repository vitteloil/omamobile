#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import subprocess
import sys
from pathlib import Path

tool = Path(__file__).resolve().parents[1] / "device/hero2lte/audit_wake.py"
cycle = """PM: suspend entry (s2idle)
wake enabled for irq 151 (gpa3-6)
wake enabled for irq 58 (gpa2-4)
wake enabled for irq 61 (gpa0-5)
wake enabled for irq 52 (gpa1-6)
PM: suspend-to-idle
PM: Triggering wakeup from IRQ 151
PM: resume from suspend-to-idle
wake disabled for irq 151 (gpa3-6)
PM: suspend exit
"""


def check(log, status, expected, *args):
    p = subprocess.run([sys.executable, tool, *args], input=log, text=True,
                       capture_output=True)
    if p.returncode != status or expected not in p.stdout + p.stderr:
        raise AssertionError((p.returncode, p.stdout, p.stderr))


check(cycle, 0, "0xbfefbfdf, IRQ 151 gpa3-6 (S2MPS16)")
check(cycle + cycle.replace("from IRQ 151", "from IRQ 58"), 0, "gpa2-4 (Power)")
check(cycle.replace("from IRQ 151", "from IRQ 70"), 1, "unknown wake IRQ")
check(cycle.replace("gpa2-4", "gpa2-3"), 1, "unexpected")
check(cycle.replace("PM: suspend-to-idle", "wake disabled for irq 58 (gpa2-4)\nPM: suspend-to-idle"),
      1, "incomplete wake map")
check(cycle.rsplit("PM: suspend exit", 1)[0], 1, "incomplete cycle")
check("", 1, "No s2idle entries")
strict = "--require-readback"
probe = cycle.replace("PM: Triggering", """hero2lte_wake: enter EINT mask 0xbfefbfdf
hero2lte_wake: exit EINT mask 0xbfefbfdf
PM: Triggering""")
check(probe, 0, "PMU enter 0xbfefbfdf", strict)
check(probe.replace("0xbfefbfdf", "0x00000000"), 1, "PMU enter 0x00000000", strict)
check(probe.replace("exit EINT", "enter EINT"), 1, "incomplete PMU samples", strict)
check(probe + cycle, 1, "incomplete PMU samples", strict)
print("ok - hero2lte wake map and incomplete journals")
