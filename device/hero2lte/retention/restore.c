// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the development kernel's actual restore paths with fake MMIO. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint16_t u16;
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
    if (entering) {
        if (p == &other) {
            other = value;
            return;
        }
        assert(!((value ^ *(u32 *)p) & ~BIT(21)));
        if (value & BIT(21)) {
            assert(opened + preset < 98 && p == regs + enable[opened + preset] / 4);
            if (opened++ == reject)
                return;
            if (drop_first && opened == 98)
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
    struct samsung_clk_reg_dump marker = {0, 0}, sleep = {0, 2};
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
    for (unsigned i = 98; i < ARRAY_SIZE(enable); i++)
        if ((int)i != closed)
            regs[enable[i] / 4] = BIT(21);
    for (unsigned i = 0; i < ARRAY_SIZE(snapshot); i++)
        snapshot[i].offset = top_clk_regs[i];
    caches[0] = (struct samsung_clock_reg_cache){
        regs, NULL, snapshot, ARRAY_SIZE(snapshot), exynos8890_top_late_mask,
        exynos8890_top_prepare
    };
    caches[1] = (struct samsung_clock_reg_cache){
        &other, NULL, &marker, 1, NULL, NULL, false, &sleep, 1
    };
    int ret = samsung_clk_suspend(NULL);
    bool active = state == PM_SUSPEND_MEM && hero;
    assert(ret == (closed >= 0 ? -EBUSY : (fail >= 0 || drop ? -EIO : 0)));
    assert(errors == jam && other == (ret ? 1 : 2));
    assert(opened == (active && !ret ? 98 - preset : 0));
    for (int i = 0; i < 98; i++) {
        u32 value = i < preset || (active && !ret) || (jam && i == 3) ? BIT(21) : 0;
        assert(regs[enable[i] / 4] == (value | (drop && !i ? BIT(7) : 0)));
    }
    entering = false;
    if (!ret && active) {
        reads = writes = late_count = other = 0;
        samsung_clk_resume(NULL);
        assert(other == 1 && late_count == 98);
        for (int i = 0; i < 98; i++)
            assert(!!(regs[enable[i] / 4] & BIT(21)) == (i < preset));
    }
}

int main(void)
{
    for (int state = 0; state <= PM_SUSPEND_MEM; state++) {
        test(state, 0x55555555);
        test(state, 0xaaaaaaaa);
    }
    for (int i = 0; i < 98; i++)
        entry(3, true, -1, i, false, false);
    for (int i = 98; i < 105; i++)
        entry(3, true, i, -1, false, false);
    entry(3, true, -1, -1, true, false);
    entry(3, true, -1, 60, false, true);
    entry(3, true, -1, -1, false, false);
    entry(3, false, -1, -1, false, false);
    entry(1, true, -1, -1, false, false);
    preset = 33;
    entry(3, true, -1, 25, false, false);
    entry(3, true, -1, -1, false, false);
    preset = 98;
    entry(3, true, -1, -1, false, false);
    puts("PASS: 113 entry cases including 98 write failures, seven prerequisites and rollback");
    puts("PASS: 8 kernel replay cases, exact CAL order across two CMUs");
}
