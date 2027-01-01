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


def check(log, status, expected):
    p = subprocess.run([sys.executable, tool], input=log, text=True,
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
print("ok - hero2lte wake map and incomplete journals")
