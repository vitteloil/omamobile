// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the development kernel's actual restore paths with fake MMIO. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint16_t u16;
typedef uint8_t u8;
static int critical, delay, lose_lock;
static unsigned *delayed;
#define cpu_relax() ((void)0)
#define pr_crit(...) (++critical)
static bool board, entering, drop_first, stuck;
static int reject, opened, errors, preset;
#define of_machine_is_compatible(s) (board && !strcmp(s, "samsung,hero2lte"))
#define regmap_read(...) assert(0)
#define WARN_ON_ONCE(x) (x)
#define pr_err(...) (++errors)

typedef uint32_t u32;
#define U32_MAX UINT32_MAX
#define BIT(n) (1u << (n))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define PM_SUSPEND_MEM 3
#define __iomem
#define __initconst
#define regmap_write(...) assert(0)
struct regmap;
struct samsung_clk_reg_dump { u32 offset, value; };
struct samsung_clock_reg_cache {
    void *reg_base;
    struct regmap *sysreg;
    struct samsung_clk_reg_dump *rdump;
    unsigned rd_num;
    u32 (*late_mask)(u32);
    int (*prepare_sleep)(void *);
    bool needs_restore;
    struct samsung_clk_reg_dump *rsuspend;
    unsigned rsuspend_num;
    int (*resume_start)(const struct samsung_clock_reg_cache *);
};
static struct samsung_clock_reg_cache caches[2];
#define list_for_each_entry(c, head, node) \
    for ((c) = caches; (c) != caches + ARRAY_SIZE(caches); ++(c))
static int pm_suspend_target_state;
static u32 regs[0x10000 / 4], other, late_count, reads, writes;
static u32 readl(void *p)
{
    reads++;
    if (p == delayed && delay > 0 && !--delay)
        *(u32 *)p |= BIT(29);
    return *(u32 *)p;
}
static void writel(u32 value, void *p);
#include "restore.h"

static struct samsung_clk_reg_dump snapshot[ARRAY_SIZE(top_clk_regs)];

static bool split(u32 offset)
{
    for (unsigned i = 0; i < ARRAY_SIZE(expected); i++)
        if (expected[i] == offset)
            return true;
    return false;
}

static void writel(u32 value, void *p)
{
    if (entering) {
        if (p == &other) {
            other = value;
            return;
        }
        assert(!((value ^ *(u32 *)p) & ~BIT(21)));
        if (value & BIT(21)) {
            assert(opened + preset < 104 && p == regs + enable[opened + preset] / 4);
            if (opened++ == reject)
                return;
            if (lose_lock && opened + preset == 104)
                regs[BUS1_PLL_CON0 / 4] &= ~BIT(29);
            if (drop_first && opened + preset == 104)
                regs[enable[0] / 4] ^= BIT(21) | BIT(7);
        } else {
            assert(opened > 0 && p == regs + enable[--opened + preset] / 4);
            if (stuck && opened == 3)
                return;
        }
        *(u32 *)p = value;
        return;
    }
    if (p == &other) {
        assert(!other && writes == ARRAY_SIZE(snapshot) && !late_count);
        /* Model a hardware update between the two passes. */
        if (pm_suspend_target_state == PM_SUSPEND_MEM)
            regs[expected[0] / 4] ^= BIT(5);
    } else if (!other) {
        assert(writes < ARRAY_SIZE(snapshot));
        const struct samsung_clk_reg_dump *r = snapshot + writes++;
        assert(p == regs + r->offset / 4);
        u32 mask = pm_suspend_target_state == PM_SUSPEND_MEM && split(r->offset)
                   ? BIT(21) : 0;
        assert(value == ((*(u32 *)p & mask) | (r->value & ~mask)));
    } else {
        assert(late_count < ARRAY_SIZE(expected));
        assert(p == regs + expected[late_count++] / 4);
        assert(!((value ^ *(u32 *)p) & ~BIT(21)));
    }
    *(u32 *)p = value;
}

static void test(int state, u32 initial)
{
    struct samsung_clk_reg_dump marker = {0, 1};
    pm_suspend_target_state = state;
    reads = writes = late_count = other = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(snapshot); i++) {
        u32 off = top_clk_regs[i];
        assert(!(off % 4) && off < sizeof(regs));
        snapshot[i] = (struct samsung_clk_reg_dump){off, initial ^ i};
        regs[off / 4] = ~snapshot[i].value;
    }
    caches[0] = (struct samsung_clock_reg_cache){
        regs, NULL, snapshot, ARRAY_SIZE(snapshot), exynos8890_top_late_mask
    };
    caches[1] = (struct samsung_clock_reg_cache){&other, NULL, &marker, 1, NULL};
    samsung_clk_resume(NULL);
    assert(other && late_count == (state == PM_SUSPEND_MEM ? ARRAY_SIZE(expected) : 0));
    assert(reads == late_count * 2);
    for (unsigned i = 0; i < ARRAY_SIZE(snapshot); i++) {
        u32 off = snapshot[i].offset;
        u32 changed = state == PM_SUSPEND_MEM && off == expected[0] ? BIT(5) : 0;
        assert(regs[off / 4] == (snapshot[i].value ^ changed));
    }
}

static void entry(int state, bool hero, int closed, int fail, bool drop, bool jam)
{
    static struct samsung_clk_reg_dump marker, sleep = {0, 2};
    board = hero;
    entering = true;
    pm_suspend_target_state = state;
    reject = fail;
    drop_first = drop;
    stuck = jam;
    errors = opened = 0;
    other = 1;
    memset(regs, 0, sizeof(regs));
    for (int i = 0; i < preset; i++)
        regs[enable[i] / 4] = BIT(21);
    for (unsigned off = BUS0_PLL_CON0; off <= BUS3_PLL_CON0; off += 0x20)
        regs[off / 4] = BIT(31) | BIT(29);
    if (closed != 104)
        regs[enable[104] / 4] = BIT(21);
    for (unsigned i = 0; i < ARRAY_SIZE(snapshot); i++)
        snapshot[i].offset = top_clk_regs[i];
    caches[0] = (struct samsung_clock_reg_cache){
        regs, NULL, snapshot, ARRAY_SIZE(snapshot), exynos8890_top_late_mask,
        exynos8890_top_prepare, false, NULL, 0, exynos8890_top_resume_start
    };
    caches[1] = (struct samsung_clock_reg_cache){
        &other, NULL, &marker, 1, NULL, NULL, false, &sleep, 1
    };
    int ret = samsung_clk_suspend(NULL);
    bool active = state == PM_SUSPEND_MEM && hero;
    assert(ret == (closed >= 0 ? -EBUSY : (lose_lock ? -ETIMEDOUT : (fail >= 0 || drop ? -EIO : 0))));
    assert(errors == jam + lose_lock && other == (ret ? 1 : 2));
    assert(opened == (active && !ret ? 104 - preset : 0));
    for (int i = 0; i < 104; i++) {
        u32 value = i < preset || (active && !ret) || (jam && i == 3) ? BIT(21) : 0;
        assert(regs[enable[i] / 4] == (value | (drop && !i ? BIT(7) : 0)));
    }
    entering = false;
    if (!ret && active) {
        reads = writes = late_count = other = 0;
        while (snapshot[writes].offset != CLK_CON_MUX_BUS0_PLL)
            writes++;
        samsung_clk_resume(NULL);
        assert(other == 1 && late_count == 98);
        for (int i = 0; i < 104; i++)
            assert(!!(regs[enable[i] / 4] & BIT(21)) == (i < preset));
    }
}

static void guard_tests(void)
{
    static const unsigned cp[][2] = {
        {CLK_CON_MUX_ACLK_CCORE_800, 7}, {CLK_CON_MUX_ACLK_CCORE_264, 3},
        {CLK_CON_MUX_ACLK_CCORE_G3D_800, 7}, {CLK_CON_MUX_ACLK_CCORE_528, 4},
        {CLK_CON_MUX_ACLK_CCORE_132, 3}, {CLK_CON_MUX_PCLK_CCORE_66, 3},
        {CLK_CON_MUX_ACLK_PSCDC_400, 3}, {CLK_CON_MUX_SCLK_BUS_PLL_MIF, 5},
        {CLK_CON_MUX_CP2AP_MIF_CLK_USER, 1}
    };
    /* Start from the all-open case. No writes allowed while preflighting. */
    other = writes = late_count = critical = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(cp); i++) {
        unsigned *mux = &regs[cp[i][0] / 4];
        *mux |= cp[i][1] << 12;
        assert(exynos8890_top_prepare(regs) == -EBUSY);
        samsung_clk_resume(NULL);
        assert(critical == (int)i + 1 && !writes && !late_count && !other);
        *mux = BIT(21);
    }
    for (int i = 98; i < 104; i++) {
        regs[enable[i] / 4] |= (i < 102 ? 1u : 3u) << 12;
        assert(exynos8890_top_prepare(regs) == -EBUSY);
        regs[enable[i] / 4] = BIT(21);
    }
    for (unsigned i = 0; i < 8; i++) {
        unsigned *pll = &regs[(BUS0_PLL_CON0 + 0x20 * i) / 4];
        u32 saved = *pll;
        *pll = 0;
        if (i < 4)
            assert(exynos8890_top_prepare(regs) == -EBUSY);
        else {
            assert(!exynos8890_top_prepare(regs));
            regs[enable[i] / 4] |= BIT(12);
            assert(exynos8890_top_prepare(regs) == -EBUSY);
            regs[enable[i] / 4] &= ~BIT(12);
        }
        *pll = BIT(31);
        reads = 0;
        assert(exynos8890_top_prepare(regs) == -ETIMEDOUT && reads < 21000);
        samsung_clk_resume(NULL);
        assert(critical == 10 + (int)i && !writes && !late_count && !other);
        delayed = pll;
        delay = 8;
        assert(!exynos8890_top_prepare(regs) && !delay);
        delayed = NULL;
        *pll = saved;
    }
    for (unsigned i = 0; i < 8; i++) {
        unsigned index = (BUS0_PLL_CON0 + i * 0x20) / 4;
        regs[index] ^= BIT(16);
        samsung_clk_resume(NULL);
        assert(critical == 18 + (int)i && !writes && !late_count && !other);
        regs[index] ^= BIT(16);
    }
    regs[AUD_PLL_CON2 / 4] ^= BIT(4);
    samsung_clk_resume(NULL);
    assert(critical == 26 && !writes && !late_count && !other);
    regs[AUD_PLL_CON2 / 4] ^= BIT(4);
    /* A stale lock sample or changed frequency monitor is not a retune. */
    for (unsigned i = 0; i < ARRAY_SIZE(snapshot); i++)
        if (snapshot[i].offset == BUS2_PLL_CON0)
            snapshot[i].value &= ~BIT(29);
    regs[BUS2_PLL_FREQ_DET / 4] ^= BIT(0);
    int start = exynos8890_top_resume_start(caches);
    assert(start > 0 && snapshot[start].offset == CLK_CON_MUX_BUS0_PLL);
    assert(!writes && !late_count && !other);
    puts("PASS: CP routes, six invalid camera parents, eight PLLs, timeout and control drift");
}

int main(void)
{
    for (int state = 0; state <= PM_SUSPEND_MEM; state++) {
        test(state, 0x55555555);
        test(state, 0xaaaaaaaa);
    }
    for (int i = 0; i < 104; i++)
        entry(3, true, -1, i, false, false);
    entry(3, true, 104, -1, false, false);
    entry(3, true, -1, -1, true, false);
    entry(3, true, -1, 60, false, true);
    entry(3, true, -1, -1, false, false);
    entry(3, false, -1, -1, false, false);
    entry(1, true, -1, -1, false, false);
    preset = 33;
    entry(3, true, -1, 25, false, false);
    entry(3, true, -1, -1, false, false);
    lose_lock = 1;
    entry(3, true, -1, -1, false, false);
    lose_lock = 0;
    preset = 104;
    entry(3, true, -1, -1, false, false);
    guard_tests();
    puts("PASS: entry checks including all 104 rejected enables, lock loss and rollback");
    puts("PASS: 8 kernel replay cases, exact CAL order across two CMUs");
}
