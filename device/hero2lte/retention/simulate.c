// SPDX-License-Identifier: GPL-2.0-only
/* Host-only Samsung S5E8890 CAL test. See PORT-PLAN.md for attribution. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define ARRAY_SIZE(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define pr_info(...) ((void)0)
#define pwrcal_readl(p) (*(unsigned *)(p))
#define pwrcal_writel(p, v) (pwrcal_readl(p) = (v))
#define pwrcal_getf(p, s, m) ((pwrcal_readl(p) >> (s)) & (m))
#define pwrcal_getbit(p, s) pwrcal_getf(p, s, 1)
#define pwrcal_setbit(p, s, v) pwrcal_setf(p, s, 1u, v)

static unsigned mif_writes, pad_releases;
static void *mif_mux;
static unsigned history[3];

static void pwrcal_setf(void *p, unsigned shift, unsigned mask, unsigned value)
{
    unsigned next = (pwrcal_readl(p) & ~(mask << shift)) | ((value & mask) << shift);

    if (p == mif_mux) {
        assert(mif_writes < 3);
        history[mif_writes++] = next;
    }
    pwrcal_writel(p, next);
}

/* No modem audio. Stub out hardware actions beyond the tested sequence. */
static unsigned mif_use_cp_pll, dfsmif_paraset;
struct exynos_pmu_conf { void *reg; unsigned val[9]; };
#define is_cp_aud_enabled() 0
#define enable_cppll_sharing_bus012_disable() assert(0)
#define disable_cppll_sharing_bus012_enable() assert(0)
#define smc_set_phycgen(x) assert(0)
#define disable_armidleclockdown() ((void)0)
#define enable_armidleclockdown() ((void)0)
#define syspwr_hwacg_control(x) ((void)0)
#define syspwr_hwacg_control_post(x) ((void)0)
#define set_pmu_lpi_mask() ((void)0)
#define set_pmu_pad_retention_release() (++pad_releases)

#include "cal.h"

static void cycle(bool early, bool before, bool after, unsigned orig)
{
    const unsigned gate = 1u << 21;
    unsigned *disp = DISP_PLL_LOCK;

    memset(regs, 0xa5, sizeof(regs));
    mif_mux = CLK_CON_MUX_SCLK_BUS_PLL_MIF;
    mif_writes = pad_releases = 0;
    *DISP0_STATUS = before ? 15 : 0;
    *disp = orig;
    *CENTRAL_SEQ_MIF_CONFIGURATION = 0x10007;
    *MEMORY_TOP_OPTION = 0x15;
    for (int i = 0; i < ARRAY_SIZE(cmu_backup_topmux_list); i++)
        pwrcal_writel(cmu_backup_topmux_list[i].sfr, orig);

    pwrcal_syspwr_prepare(syspwr_sleep);
    check_memory();
    assert(*CENTRAL_SEQ_MIF_OPTION == 0x10 && *WAKEUP_MASK_MIF == 0x13);
    assert(*CENTRAL_SEQ_MIF_CONFIGURATION == 7 && *MEMORY_TOP_OPTION == 5);
    assert(mif_writes == 1 && history[0] == (orig | gate));
    *DISP0_STATUS = after ? 15 : 0;
    *disp = 0;
    if (early) {
        pwrcal_syspwr_earlywakeup(syspwr_sleep);
    } else {
        /* Simulate lost mux configuration with gates still enabled. */
        for (int i = 0; i < ARRAY_SIZE(cmu_backup_topmux_list); i++)
            pwrcal_writel(cmu_backup_topmux_list[i].sfr, gate);
        *CENTRAL_SEQ_CONFIGURATION |= 1u << 16;
        pwrcal_syspwr_post(syspwr_sleep);
    }
    assert(pad_releases == !early);
    assert(*CENTRAL_SEQ_MIF_CONFIGURATION == 0x10007 && *MEMORY_TOP_OPTION == 0x15);
    assert(*disp == (before && after ? orig : 0));
    assert(mif_writes == 3 && history[1] == (orig | gate) && history[2] == orig);
    for (int i = 0; i < ARRAY_SIZE(cmu_backup_topmux_list); i++)
        assert(pwrcal_readl(cmu_backup_topmux_list[i].sfr) == orig);
}

int main(void)
{
    assert(syspwr_sleep == 8);
    for (int i = 15; i >= 0; i--)
        cycle(i & 4, i & 2, i & 1, (i & 8) ? 0x201234 : 0x1234);
    puts("PASS: 16 simulated paths, 98 TOP gates, 26 MIF/DDRPHY power fields");
}
