#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile trusted Samsung CAL excerpts with simulated registers on the host."""

import argparse
import os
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


def clock_sources(cal, driver):
    cmu = (cal / "S5E8890-cmu.c").read_text()
    pll = (cal / "S5E8890-pll.c").read_text()
    dfs = (cal / "S5E8890-dfs.c").read_text()
    for name in ("BUS0", "BUS1", "BUS2", "BUS3", "MFC", "ISP", "AUD", "G3D", "DISP"):
        check(re.search(rf"CLK_STAT_MUX_{name}_PLL,\s*12,\s*2,", cmu),
              f"unexpected status field for {name}")
    check("mux_stat == (1 << src)" in (cal.parent / "pwrcal-cmu.c").read_text(),
          "CAL mux status encoding changed")
    for family in ("141XX", "1431X"):
        for field, bit in (("ENABLE", 31), ("LOCKED", 29)):
            check(re.search(rf"#define\s+PLL{family}_{field}\s+{bit}\b", pll),
                  "PLL fields changed")
    parents = {name.upper(): re.findall(r"CLK\((\w+)\)", body)
               for name, body in re.findall(r"\*top_mux_(\w+)_p\[\]\s*=\s*\{([^}]+)", cmu)}
    routes = {name: src.index("TOP_MUX_CP2AP_MIF_CLK_USER") for name, src in parents.items()
              if "TOP_MUX_CP2AP_MIF_CLK_USER" in src}
    guarded = {name: int(index) for name, index in re.findall(
        r"\{ CLK_CON_MUX_(\w+), [37], (\d+) \}", driver)}
    check(len(routes) == 8 and routes == guarded, "CP route guards differ from CAL")
    for i in range(4):
        check(parents[f"SCLK_ISP_SENSOR{i}"] == ["OSCCLK"], "sensor parent changed")
    for name in ("SCLK_PROMISE_INT", "SCLK_PROMISE_DISP"):
        check(parents[name] == [f"TOP_MUX_SCLK_BUS{i}_PLL" for i in range(3)],
              "PROMISE parent changed")
    check(parents["CP2AP_MIF_CLK_USER"] == ["OSCCLK", "I_CP2AP_MIF_CLK"],
          "modem source changed")
    sharing = extract(dfs, "void enable_cppll_sharing_bus012_disable(", "\n}")
    check("pwrcal_mux_set_src(CLK(TOP_MUX_CP2AP_MIF_CLK_USER), 1)" in sharing and
          all(f"pwrcal_pll_disable(CLK(BUS{i}_PLL))" in sharing for i in range(3)),
          "modem sharing sequence changed")
    print("PASS: Samsung parent tables, modem sharing and PLL bit definitions", flush=True)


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
    for domain, count in (("top", 105), ("disp0", 51), ("disp1", 26)):
        cache = extract(driver, f"static const unsigned long {domain}_clk_regs[]", "\n};")
        vendor_regs = {name: int(addr, 16) for name, addr in re.findall(
            rf"#define\s+(\w+)\s+\(\(void \*\)\(CMU_{domain.upper()}_BASE \+ (0x\w+)", header)}
        status = {name: addr for name, addr in vendor_regs.items()
                  if (name.startswith("CLK_STAT_MUX_") or
                      (domain != "top" and name.startswith("CG_CTRL_STAT_"))) and name in offsets}
        check(len(status) == count, f"unexpected {domain} mux status count")
        for name, addr in status.items():
            check(int(offsets[name], 16) == addr, f"status offset drift {name}")
        excluded = set(status.values())
        check(not any(vendor_regs[n] in excluded for n in saved & vendor_regs.keys()),
              f"Samsung now restores {domain} status")
        for name in re.findall(r"^\s*(\w+),", cache, re.M):
            check(int(offsets[name], 16) not in excluded, f"unsafe replay of {name}")
        print(domain, "status offsets excluded:", count, flush=True)
    check(re.search(r"\.late_mask\s*=\s*exynos8890_top_late_mask,", driver),
          "TOP restore mask missing")
    entry = extract(source, "static void topmux_enable(", "\n}")
    enabled = re.findall(r"pwrcal_setbit\((\w+),\s*21,\s*1\)", entry)
    check(len(enabled) == len(set(enabled)) == 105 and set(enabled[:98]) == set(names),
          "unexpected CAL entry sequence")
    for name in enabled:
        check(int(offsets[name], 16) == int(vendor[name], 16), f"entry offset drift {name}")
        check(re.search(rf"^\s*{name},", top, re.M), f"missing {name}")
    check(re.search(r"\.prepare_sleep\s*=\s*exynos8890_top_prepare,", driver),
          "TOP preparation missing")
    check(re.search(r"\.resume_start\s*=\s*exynos8890_top_resume_start,", driver),
          "TOP resume check missing")
    for index in (0, 1):
        info = extract(driver, f"static const struct samsung_cmu_info disp{index}_cmu_info", "\n};")
        check(re.search(rf"\.power_state\s*=\s*exynos8890_disp{index}_power,", info),
              "display power check missing")
        if not index:
            check("exynos8890_disp0_resume_start" in info, "display PLL hook missing")
            check(re.search(r"\.power_on\s*=\s*exynos8890_disp0_power_on,", info),
                  "DISP0 power-up hook missing")
            check(re.search(r"\.prepare_sleep\s*=\s*exynos8890_disp0_prepare,", info),
                  "DISP0 parking hook missing")
        else:
            check("power_on" not in info and "prepare_sleep" not in info,
                  "DISP1 has no CMU node to park or power up")
    defs = "\n".join(f"#define {key} {value}" for key, value in offsets.items())
    defs += "\n" + "\n".join(re.findall(r"^#define TOP_PLL_.*$", driver, re.M))
    defs += "\n" + "\n".join(re.findall(r"^#define DISP0_(?:PMU|MUX)_.*$", driver, re.M))
    defs += "\n" + "\n".join(re.findall(r"^#define QCH_EN_MASK.*$", driver, re.M))
    disp = [extract(driver, f"static const unsigned long disp{i}_clk_regs[]", "\n};")
            for i in (0, 1)]
    # Snapshot replay, not the vendor disp0_post values, owns Q-channel state.
    check(all(name in disp[0] for name in
              ("QCH_CTRL_DECON0", "QCH_CTRL_DSIM0", "QSTATE_CTRL_DECON0",
               "QSTATE_CTRL_DSIM0", "QSTATE_CTRL_MIPI_DPHY_M4S0",
               "CG_CTRL_MAN_OSCCLK")),
          "DISP0 snapshot no longer covers the Q-channel and gate controls")
    check("HWACG_QCH_ENABLE" not in driver and "0x000F1001" not in driver and
          "0x000f1001" not in driver and "DISP0_DRCG_EN" not in driver,
          "vendor HWACG or DRCG programming leaked into the clock driver")
    ordered(driver, "static int exynos8890_disp0_power_on(",
            "DISP0_PMU_OPTION", "DISP0_PMU_CONFIG", "DISP0_PMU_STATUS")
    power_on = extract(driver, "static int exynos8890_disp0_power_on(", "\n}")
    check("DISP0_PMU_POLL_LIMIT" in power_on and "cpu_relax()" in power_on,
          "unbounded DISP0 power-up poll")
    return "\n".join([defs, top, *disp, "static const u32 expected[] = {" + ",".join(names) + "};",
                      "static const u32 enable[] = {" + ",".join(enabled) + "};",
                      extract(driver, "static u32 exynos8890_top_late_mask(", "\n}"),
                      extract(driver, "static bool exynos8890_top_ap_only(", "\n}"),
                      extract(driver, "static int exynos8890_wait_pll(", "\n}"),
                      extract(driver, "static bool exynos8890_pll_on_osc(", "\n}"),
                      extract(driver, "static int exynos8890_restore_pll(", "\n}"),
                      extract(driver, "static int exynos8890_resume_plls(", "\n}"),
                      extract(driver, "static int exynos8890_display_power(", "\n}"),
                      extract(driver, "static int exynos8890_disp0_power(", "\n}"),
                      extract(driver, "static int exynos8890_disp1_power(", "\n}"),
                      extract(driver, "static int exynos8890_disp0_power_on(", "\n}"),
                      extract(driver, "static const u16 disp0_qch_park[]", "};"),
                      extract(driver, "static const u16 disp0_mux_park[]", "};"),
                      extract(driver, "static int exynos8890_disp0_prepare(", "\n}"),
                      extract(driver, "static int exynos8890_disp0_resume_start(", "\n}"),
                      extract(driver, "static int exynos8890_top_plls(", "\n}"),
                      extract(driver, "static int exynos8890_top_resume_start(", "\n}"),
                      extract(driver, "static bool exynos8890_top_camera_ready(", "\n}"),
                      extract(driver, "static u32 exynos8890_next_gate(", "\n}"),
                      extract(driver, "static int exynos8890_top_prepare(", "\n}")])


def restore_test(common, top):
    check("cache->power_state = cmu->power_state;" in common, "power check not registered")
    check("cache->power_on = cmu->power_on;" in common, "power-on hook not registered")
    check("cache->power_on()" in
          extract(common, "static void samsung_clk_replay(bool unwind)\n{", "\n}"),
          "replay does not attempt DISP0 power-up")
    check("cache->resume_start = cmu->resume_start;" in common, "resume check not registered")
    check("cache->prepare_sleep = cmu->prepare_sleep;" in common, "preparation not registered")
    check("cache->late_mask = cmu->late_mask;" in common, "mask not registered")
    return top + "\n" + "\n".join(extract(common, start, "\n}") for start in (
        "void samsung_clk_save(", "void samsung_clk_restore(", "static int samsung_clk_restore_phase(",
        "static void samsung_clk_replay(bool unwind)\n{", "static int samsung_clk_suspend(",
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
    check(offsets["DISP0_STATUS"] == 0x4084 and offsets["DISP1_STATUS"] == 0x41a4,
          "unexpected PMU display offsets")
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


def handoff(vendor, kernel):
    """Check trusted source excerpts. The firmware itself is never executed."""
    arch = vendor / "arch/arm64"
    psci = (arch / "kernel/psci.c").read_text()
    sleep = (arch / "kernel/sleep.S").read_text()
    pm = (vendor / "drivers/soc/samsung/exynos-pm.c").read_text()
    check("psci_index = PSCI_SYSTEM_SLEEP;" in pm and
          "early_wakeup = cpu_suspend(psci_index);" in pm, "sleep dispatch changed")
    for tree in (vendor, kernel):
        dt = tree / "arch/arm64/boot/dts"
        if tree == kernel:
            dt /= "exynos"
        node = extract((dt / "exynos8890.dtsi").read_text(), "psci {", "};")
        check('method = "smc"' in node and "cpu_suspend = <0xc4000001>" in node.lower(),
              "PSCI transport changed")
    context = extract((arch / "kernel/suspend.c").read_text(),
                      "void notrace __cpu_suspend_save(", "\n}")
    for obj in ("ptr", "save_ptr"):
        check(f"__flush_dcache_area({obj}, sizeof(*{obj}))" in context, "context flush changed")
    resume = extract(sleep, "ENTRY(cpu_resume)", "ENDPROC(cpu_resume)")
    pos = 0
    for step in ("sleep_save_sp", "SLEEP_SAVE_SP_PHYS", "CPU_CTX_SP", "sleep_idmap_phys",
                 "bl cpu_do_resume", "b cpu_resume_mmu"):
        pos = " ".join(resume.split()).index(step, pos) + len(step)
    normal = " ".join(extract(sleep, "cpu_resume_after_mmu:", "ENDPROC(cpu_resume_after_mmu)").split())
    check("mov x0, #0" in normal, "resume return changed")
    abort = " ".join(sleep.split())
    check("cmp x0, #0 mov x3, #-EOPNOTSUPP csel x0, x3, x0, eq" in abort,
          "direct finisher return changed")
    current = (kernel / "arch/arm64/kernel/suspend.c").read_text()
    check("if (!ret) ret = -EOPNOTSUPP;" in " ".join(current.split()),
          "kernel finisher semantics changed")
    return "\n".join([(vendor / "include/uapi/linux/psci.h").read_text(),
                      (arch / "include/asm/psci.h").read_text(),
                      extract(psci, "struct psci_power_state {", "\n};"),
                      extract(psci, "struct psci_operations {", "static struct psci_operations psci_ops;"),
                      extract(psci, "static int psci_to_linux_errno(", "\n}"),
                      extract(psci, "static u32 psci_power_state_pack(", "\n}"),
                      extract(psci, "static int psci_cpu_suspend(", "\n}"),
                      extract(psci, "static int psci_suspend_customized_finisher(", "\n}")])


def ordered(src, fn, *steps):
    body = extract(src, fn, "\n}")
    pos = 0
    for step in steps:
        pos = body.index(step, pos) + len(step)


def display_power(cal):
    pmu = (cal / "S5E8890-pmu.c").read_text()
    common = (cal.parent / "pwrcal-pmu.c").read_text()
    ordered(common, "static int blkpwr_enable(", "pd->prev(1)", "pd->config(1)",
            "pwrcal_setf(", "pwrcal_getf(", "sfrvalue == pd->status_mask",
            "if (pd->post && !ret)", "pd->post(1)")
    ordered(pmu, "static void disp0_prev(", "if (enable == 0)",
            "QCH_CTRL_DECON0, 0, 1", "QCH_CTRL_DSIM0, 0, 1", "CLK_CON_MUX_DISP_PLL,")
    ordered(pmu, "static void disp0_post(", "if (enable == 1)", "DISP0_DRCG_EN, 0x3f",
            "CG_CTRL_MAN_SCLK_DECON0_VCLK0,", "CG_CTRL_MAN_PHYCLK_MIPIDPHY0,",
            "CG_CTRL_MAN_OSCCLK,", "QCH_CTRL_DECON0,", "QCH_CTRL_DSIM0,",
            "QSTATE_CTRL_DSIM0,", "QSTATE_CTRL_DECON0,", "QSTATE_CTRL_MIPI_DPHY_M4S0,")
    check("pwrcal_setf(DISP0_OPTION, 0, 0xFFFFFFFF, 0x2)" in pmu,
          "vendor DISP0 option write changed")
    check("timeout > 10000" in common, "vendor power poll bound changed")
    cmusfr = (cal / "S5E8890-cmusfr.h").read_text()
    check(re.search(r"#define\s+HWACG_QCH_ENABLE\s+\(0x000F1001\)", cmusfr) and
          re.search(r"#define\s+HWACG_QSTATE_CLOCK_ENABLE\s+\(0x00000003\)", cmusfr),
          "vendor HWACG constants changed")
    check(re.search(r"#define\s+DISP0_DRCG_EN\s+"
                    r"\(\(void \*\)\(SYSREG_DISP0_BASE \+ 0x0200\)\)", cmusfr),
          "vendor DISP0 DRCG register changed")
    print("PASS: Samsung DISP0 status check and Q-channel ordering in source")


def disp0_entry(cal, driver, header):
    """Pin the kernel parking tables against the vendor disp0_prev(0)."""
    pmu = (cal / "S5E8890-pmu.c").read_text()
    prev = extract(pmu, "static void disp0_prev(", "\n}")
    qch = re.findall(r"pwrcal_setbit\((QCH_CTRL_\w+), 0, 1\)", prev)
    sel = re.findall(r"pwrcal_setbit\((CLK_CON_MUX_\w+),\s*12,\s*0\)", prev)
    hold = re.findall(r"pwrcal_setbit\((CLK_CON_MUX_\w+),\s*27,\s*1\)", prev)
    check(len(qch) == 20 and len(sel) == 27 and sel == hold,
          "vendor disp0_prev parking lists changed")
    ordered(pmu, "static void disp0_prev(", "QCH_CTRL_AXI_LH_ASYNC_MI_DISP0SFR",
            "QCH_CTRL_LH_ASYNC_SI_TOP_DISP", "CLK_CON_MUX_DISP_PLL,")
    vendor = dict(re.findall(
        r"#define\s+(\w+)\s+\(\(void \*\)\(CMU_DISP0_BASE \+ (0x\w+)(?:\s*\+\s*NSL)?\)\)",
        header))
    offsets = dict(re.findall(r"#define\s+(\w+)\s+(0x\w+)", driver))
    for table, names in (("disp0_qch_park", qch), ("disp0_mux_park", sel)):
        body = extract(driver, f"static const u16 {table}[]", "};")
        check(re.findall(r"^\s+(\w+),", body, re.M) == names,
              f"{table} differs from vendor disp0_prev")
        for name in names:
            check(int(offsets[name], 16) == int(vendor[name], 16),
                  f"parking offset drift {name}")
    cmu = (cal.parent / "pwrcal-cmu.c").read_text()
    ordered(cmu, "int pwrcal_mux_set_src(", "27, 0", "pwrcal_setf(", "27, 1")
    check("user_mux_type" in cmu, "vendor mux types changed")
    print("PASS: vendor disp0_prev parking order and the CAL bit-27 oscillator marker")


def deep_evidence(cal):
    """Pin the SYS_SLEEP PMU table entries the retention narrative relies on."""
    source = (cal / "S5E8890-syspwr.c").read_text()
    modes = re.findall(r"syspwr_\w+", extract(source, "enum sys_powerdown {", "};"))
    check(modes.index("syspwr_sleep") == 8, "SYS_SLEEP index changed")

    def sleep_value(name):
        m = re.search(r"\{\s*" + name + r",\s*\{([^}]*)\}\s*\},", source)
        check(m, f"{name} row missing")
        vals = [int(v, 0) for v in m.group(1).split(",")]
        check(len(vals) == 9, f"{name} column count changed")
        return vals[8]

    expected = {
        "DISP0_SYS_PWR_REG": 0x0,
        "MEMORY_MIF_TOP_SYS_PWR_REG": 0x3,
        "RETENTION_DDRPHY_SYS_PWR_REG": 0x3,
        "PWR_DDRPHY_SYS_PWR_REG": 0x3,
        "LOGIC_RESET_DDRPHY_SYS_PWR_REG": 0x0,
        "DDRPHY_CLKSTOP_SYS_PWR_REG": 0x0,
        "DDRPHY_DLL_CLK_SYS_PWR_REG": 0x0,
        "DDRPHY_ISO_SYS_PWR_REG": 0x1,
        "PAD_RETENTION_MIF_SYS_PWR_REG": 0x0,
        "PAD_RETENTION_LPDDR4_SYS_PWR_REG": 0x0,
        "PAD_ISOLATION_MIF_SYS_PWR_REG": 0x1,
        "PAD_ISOLATION_SYS_PWR_REG": 0x1,
        "CLKSTOP_CMU_MIF_SYS_PWR_REG": 0x1,
        "CLKRUN_CMU_MIF_SYS_PWR_REG": 0x1,
        "RETENTION_CMU_MIF_SYS_PWR_REG": 0x3,
        "RESET_CMU_MIF_SYS_PWR_REG": 0x0,
        "TCXO_SYS_PWR_REG": 0x0,
        "PMU_SYNC_CTRL": 0x1,
        "CENTRAL_SEQ_OPTION": 0xFF0002,
        "CENTRAL_SEQ_OPTION1": 0x0,
        "CENTRAL_SEQ_MIF_OPTION": 0x10,
        "WAKEUP_MASK_MIF": 0x13,
    }
    for name, value in expected.items():
        check(sleep_value(name) == value, f"SYS_SLEEP value of {name} changed")
    check("pwrcal_setbit(WAKEUP_MASK, 30, 1)" in source and
          "pwrcal_setbit(WAKEUP_MASK, 30, 0)" in source,
          "internal WAKEUP_MASK bit 30 handling changed")
    check("pwrcal_setbit(MEMORY_TOP_OPTION, 4, 0)" in source and
          "pwrcal_setbit(MEMORY_TOP_OPTION, 4, 1)" in source,
          "MEMORY_TOP_OPTION bit 4 handling changed")
    check(re.search(r"#define\s+PAD_AUTOMATIC_WAKEUP\s+\(0x1 << 29\)", source),
          "MIF automatic wakeup bit changed")
    ordered(source, "static void pwrcal_syspwr_init(", "automatic_wakeup_init()")
    print("PASS: SYS_SLEEP tables: sequencer powers DISP0 off and retains MIF")


def screen(kernel):
    drm = kernel / "drivers/gpu/drm"
    panel = (drm / "panel/panel-samsung-s6e3hf4.c").read_text()
    dsim = (drm / "bridge/samsung-dsim.c").read_text()
    decon = (drm / "exynos/exynos8890_drm_decon.c").read_text()
    helpers = (drm / "drm_atomic_helper.c").read_text()
    header = (kernel / "include/drm/bridge/samsung-dsim.h").read_text()

    ordered(helpers, "void drm_atomic_helper_commit_modeset_enables(",
            "commit_crtc_enable(", "commit_encoder_bridge_pre_enable(",
            "commit_encoder_bridge_enable(")
    ordered(helpers, "void drm_atomic_helper_commit_tail_rpm(",
            "commit_modeset_enables(", "commit_planes(")
    ordered(panel, "static int s6e3hf4_prepare(", "s6e3hf4_power_on(", "s6e3hf4_reset(")
    ordered(panel, "static int s6e3hf4_power_on(", "regulator_enable(ctx->vdd3)",
            "ctx->enable_gpio, 1", "regulator_enable(ctx->vci)")
    ordered(panel, "static int s6e3hf4_init(", "picture_parameter_set_multi(",
            "exit_sleep_mode_multi(", "msleep(&dsi, 120)", "MIPI_DCS_SET_TEAR_ON")
    ordered(panel, "static int s6e3hf4_enable(", "s6e3hf4_init(", "s6e3hf4_set_level(",
            "msleep(&dsi, 34)", "set_display_on_multi(", "ctx->enabled = true")
    ordered(dsim, "static int samsung_dsim_exynos8890_init(", "exynos8890_set_pll(",
            "exynos8890_lanes_ready(", "usleep_range(20000", "tx_req_hsclk_bit",
            "DSIM_STATE_INITIALIZED", "err_stop:", "exynos8890_stop(", "disable_irq(")
    for name in ("atomic_begin", "update_plane", "disable_plane"):
        ordered(decon, "static void decon8890_" + name + "(", "if (!ctx->enabled)", "return;")
    check("dsi->lanes = 4;" in panel and "prepare_prev_first = true" not in panel,
          "recheck panel pre-enable order and lane count")
    defs = re.findall(r"^#define DSIM_(?:STOP_STATE_\w+|TX_READY_HS_CLK|STATE_\w+).*",
                      dsim + "\n" + header, re.M)
    return "\n".join(defs + [extract(dsim, "static bool samsung_dsim_exynos8890_lanes_ready(", "\n}"),
                             extract(dsim, "static int samsung_dsim_resume(", "\n}")] +
                     [extract(dsim, "static void samsung_dsim_atomic_" + name + "(", "\n}")
                      for name in ("pre_enable", "enable", "disable", "post_disable")] +
                     [extract(decon, "static void decon8890_atomic_" + name + "(", "\n}")
                      for name in ("enable", "disable", "flush")])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cal", type=Path, help="trusted Samsung pwrcal/S5E8890 directory")
    parser.add_argument("kernel", type=Path, help="trusted development kernel checkout")
    parser.add_argument("--cmu-header", type=Path)
    parser.add_argument("--vendor", type=Path, help="trusted Samsung tree for PSCI handoff checks")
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
        (path / "screen.h").write_text(screen(args.kernel))
        tests = ["simulate.c", "restore.c", "screen.c"]
        if args.vendor:
            clock_sources(args.cal, driver.read_text())
            display_power(args.cal)
            disp0_entry(args.cal, driver.read_text(), header.read_text())
            deep_evidence(args.cal)
            (path / "handoff.h").write_text(handoff(args.vendor, args.kernel))
            tests.append("handoff.c")
        cflags = os.environ.get("RETENTION_CFLAGS", "").split()
        for test in tests:
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", *cflags, "-I", tmp,
                            str(Path(__file__).with_name(test)), "-o", str(path / "test")],
                           check=True)
            subprocess.run([str(path / "test")], cwd=tmp, check=True)


if __name__ == "__main__":
    main()
