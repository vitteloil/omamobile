#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile trusted Samsung CAL excerpts with simulated registers on the host."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


def extract(source, start, end):
    pos = source.index(start)
    return source[pos:source.index(end, pos) + len(end)]


def check(condition, message):
    if not condition:
        raise ValueError(message)


def clocks(source, header, driver):
    gates = extract(source, "static struct cmu_backup cmu_backup_topmux_list", "\n};")
    names = re.findall(r"\{\s*(\w+),\s*0x00200000,\s*NULL,", gates)
    check(len(names) == len(set(names)) == 98, "unexpected TOP gate table")
    top = extract(driver, "static const unsigned long top_clk_regs[]", "\n};")
    offsets = dict(re.findall(r"#define\s+(\w+)\s+(0x\w+)", driver))
    vendor = dict(re.findall(r"#define\s+(\w+)\s+\(\(void \*\)\(CMU_TOP_BASE \+ (0x\w+)", header))
    for name in names + ["CLK_CON_MUX_CP2AP_MIF_CLK_USER"]:
        check(re.search(rf"^\s*{name},", top, re.M), f"missing TOP cache entry {name}")
        check(int(offsets[name], 16) == int(vendor[name], 16), f"offset mismatch {name}")
    backup = extract(source, "static struct cmu_backup cmu_backup_list", "\n};")
    saved = set(re.findall(r"\{\s*(\w+),", backup))
    for domain, count in (("top", 105), ("disp0", 27)):
        cache = extract(driver, f"static const unsigned long {domain}_clk_regs[]", "\n};")
        vendor_regs = {name: int(addr, 16) for name, addr in re.findall(
            rf"#define\s+(\w+)\s+\(\(void \*\)\(CMU_{domain.upper()}_BASE \+ (0x\w+)", header)}
        status = {name: addr for name, addr in vendor_regs.items()
                  if name.startswith("CLK_STAT_MUX_") and name in offsets}
        check(len(status) == count, f"unexpected {domain} mux status count")
        for name, addr in status.items():
            check(int(offsets[name], 16) == addr, f"status offset drift {name}")
        excluded = set(status.values())
        check(not any(vendor_regs[n] in excluded for n in saved & vendor_regs.keys()),
              f"Samsung now restores {domain} status")
        for name in re.findall(r"^\s*(\w+),", cache, re.M):
            check(int(offsets[name], 16) not in excluded, f"unsafe replay of {name}")
        print(domain, "mux status offsets excluded:", count, flush=True)
    check(re.search(r"\.late_mask\s*=\s*exynos8890_top_late_mask,", driver),
          "TOP restore mask missing")
    defs = "\n".join(f"#define {key} {value}" for key, value in offsets.items())
    return "\n".join([defs, top, "static const u32 expected[] = {" + ",".join(names) + "};",
                      extract(driver, "static u32 exynos8890_top_late_mask(", "\n}")])


def restore_test(common, top):
    check("cache->late_mask = cmu->late_mask;" in common, "mask not registered")
    return top + "\n" + "\n".join(extract(common, start, "\n}") for start in (
        "void samsung_clk_restore(", "static void samsung_clk_restore_phase(",
        "static void samsung_clk_resume("))


def build(source, pmu):
    parts = [extract(source, start, "\n};") for start in (
        "struct cmu_backup {", "enum sys_powerdown {",
        "static struct exynos_pmu_conf exynos8890_pmu_config",
        "static struct exynos_pmu_conf exynos8890_pmu_option",
        "static struct cmu_backup cmu_backup_list",
        "static struct cmu_backup cmu_backup_topmux_list")]
    parts.append(extract(source, "void set_pmu_sys_pwr_reg", "\n}"))
    parts.append(extract(source, "#define\tCENTRALSEQ_PWR_CFG", "pwrcal_writel(CENTRAL_SEQ_MIF_CONFIGURATION, tmp);\n}"))
    parts.append(extract(source, "int phycgen_ch0;", "\n}"))
    parts.append(extract(source, "static void smc_get_init_phycgen(", "\n}"))
    for name in ("syspwr_hwacg_control", "syspwr_hwacg_control_post"):
        parts.append(extract(source, "static int " + name + "(", "\n}"))
    for name in ("save_cmusfr", "restore_cmusfr", "save_topmuxgate",
                 "restore_topmuxgate", "topmux_enable", "pwrcal_syspwr_prepare",
                 "pwrcal_syspwr_post", "pwrcal_syspwr_earlywakeup"):
        parts.append(extract(source, "static void " + name + "(", "\n}"))
    body = "\n".join(parts)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    symbols = set(re.findall(r"\b[A-Z][A-Z0-9_]+\b", body))
    for i in range(4):
        name = f"SMC_PwrMgmtMode_CH{i}"
        check(re.search(rf"#define\s+{name}\s+\(\(void \*\)\(SMC{i}_BASE \+ 0x0238\)\)", source),
              f"unexpected power register for channel {i}")
        symbols.add(name)
    symbols -= {"NULL", "ARRAY_SIZE", "CENTRALSEQ_PWR_CFG", "CENTRALSEQ__MIF_PWR_CFG",
                "CP_CALL", "SLEEP"}
    # A symbolic address is a pointer into host RAM. Never map a device.
    definitions = "".join(f"#define {name} (&regs[{i}])\n"
                          for i, name in enumerate(sorted(symbols)))
    offsets = {name: int(value, 16) for name, value in re.findall(
        r"#define\s+(\w+)\s+\(\(void \*\)\(PMU_ALIVE_BASE \+ (0x\w+)\)\)", pmu)}
    memory = sorted((offsets[name], name) for name in symbols
                    if name.endswith("_SYS_PWR_REG") and ("MIF" in name or "DDRPHY" in name))
    expected = {
        0x1120: 1, 0x1124: 1, 0x1128: 3, 0x112c: 0,
        0x1130: 0, 0x1134: 1, 0x1138: 1, 0x113c: 0, 0x1160: 0,
        0x1190: 0, 0x1194: 3, 0x1198: 3, 0x119c: 0, 0x11b0: 0,
        0x11b4: 1, 0x11b8: 0, 0x11dc: 0, 0x11e4: 3, 0x11f0: 0,
        0x11f4: 3, 0x11fc: 3, 0x123c: 0, 0x1250: 1, 0x12c4: 0,
        0x1320: 0, 0x1384: 0,
    }
    check([addr for addr, _ in memory] == sorted(expected), "MIF/DDRPHY offset drift")
    checks = "".join(f"    assert(*{name} == {expected[addr]});\n" for addr, name in memory)
    return (f"static unsigned regs[{len(symbols)}];\n" + definitions + body +
            "\nstatic void check_memory(void)\n{\n" + checks + "}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cal", type=Path, help="trusted Samsung pwrcal/S5E8890 directory")
    parser.add_argument("kernel", type=Path, help="trusted development kernel checkout")
    parser.add_argument("--cmu-header", type=Path)
    args = parser.parse_args()
    source = (args.cal / "S5E8890-syspwr.c").read_text()
    header = args.cmu_header or args.cal / "S5E8890-cmusfr.h"
    driver = args.kernel / "drivers/clk/samsung/clk-exynos8890.c"
    top = clocks(source, header.read_text(), driver.read_text())
    generated = build(source, (args.cal / "S5E8890-pmusfr.h").read_text())
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        (path / "cal.h").write_text(generated)
        common = driver.with_name("clk.c").read_text()
        (path / "restore.h").write_text(restore_test(common, top))
        for test in ("simulate.c", "restore.c"):
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", tmp,
                            str(Path(__file__).with_name(test)), "-o", str(path / "test")],
                           check=True)
            subprocess.run([str(path / "test")], cwd=tmp, check=True)


if __name__ == "__main__":
    main()
