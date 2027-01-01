// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the development kernel's actual restore paths with fake MMIO. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
};
static struct samsung_clock_reg_cache caches[2];
#define list_for_each_entry(c, head, node) \
    for ((c) = caches; (c) != caches + ARRAY_SIZE(caches); ++(c))
static int pm_suspend_target_state;
static u32 regs[0x10000 / 4], other, late_count, reads, writes;
static u32 readl(void *p)
{
    reads++;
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

int main(void)
{
    for (int state = 0; state <= PM_SUSPEND_MEM; state++) {
        test(state, 0x55555555);
        test(state, 0xaaaaaaaa);
    }
    puts("PASS: 8 kernel replay cases, exact CAL order across two CMUs");
}
