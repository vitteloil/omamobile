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

#define WARN_ON_ONCE(x) (x)
#define pr_err(...) (++errors)

typedef uint32_t u32;
#define U32_MAX UINT32_MAX
#define BIT(n) (1u << (n))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define PM_SUSPEND_MEM 3
#define __iomem
#define __initconst
struct regmap {
    int status[2];
    unsigned config, option;
    int writes, polls, power_after, fail_write, seq_len;
    unsigned seq[2];
};
static struct regmap pmu, *exynos8890_display_pmu = &pmu;
static bool display;
static unsigned *recover;
static int attempts, lock_after;
static unsigned *program[4], values[4], steps, programmed, drop_step;
static bool no_lock;
static bool parking;
static unsigned plog_off[128], plog_val[128];
static int plog_n, park_fail, park_sneak;
static unsigned screen[2][0x10000 / 4], access_count[2];

static int regmap_read(struct regmap *map, u32 offset, unsigned *value)
{
    assert(map == &pmu);
    if (offset == 0x4080) {
        *value = map->config;
        return 0;
    }
    if (offset == 0x4088) {
        *value = map->option;
        return 0;
    }
    assert(offset == 0x4084 || offset == 0x41a4);
    if (offset == 0x4084) {
        map->polls++;
        if (map->power_after > 0 && !--map->power_after)
            map->status[0] = 15;
    }
    int status = map->status[offset == 0x41a4];
    if (status < 0)
        return status;
    *value = status;
    return 0;
}

static void pmu_record(unsigned offset)
{
    assert(pmu.seq_len < (int)ARRAY_SIZE(pmu.seq));
    pmu.seq[pmu.seq_len++] = offset;
    pmu.writes++;
}

static int regmap_write(struct regmap *map, u32 offset, unsigned value)
{
    assert(map == &pmu && offset == 0x4088);
    pmu_record(offset);
    if (pmu.writes != pmu.fail_write)
        map->option = value;
    return 0;
}

static int regmap_update_bits(struct regmap *map, u32 offset, u32 mask,
                              unsigned value)
{
    assert(map == &pmu && offset == 0x4080 && mask == 15);
    pmu_record(offset);
    if (pmu.writes != pmu.fail_write)
        map->config = (map->config & ~mask) | (value & mask);
    return 0;
}

static void check_access(void *p)
{
    for (unsigned i = 0; i < 2; i++) {
        if ((uintptr_t)p - (uintptr_t)screen[i] < sizeof(screen[i])) {
            assert(pmu.status[i] >= 0 && (pmu.status[i] & 15) == 15);
            access_count[i]++;
            return;
        }
    }
    assert(0);
}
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
    bool skipped;
    int (*power_state)(void);
    int (*power_on)(void);
};
static struct samsung_clock_reg_cache caches[2];
#define list_for_each_entry(c, head, node) \
    for ((c) = caches; (c) != caches + ARRAY_SIZE(caches); ++(c))
static int pm_suspend_target_state;
static u32 regs[0x10000 / 4], other, late_count, reads, writes;
static u32 readl(void *p)
{
    if (display)
        check_access(p);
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
    if (display)
        check_access(p);
    if (parking) {
        assert((uintptr_t)p - (uintptr_t)screen[0] < sizeof(screen[0]));
        assert(plog_n < (int)ARRAY_SIZE(plog_off));
        plog_off[plog_n] = (unsigned)((u32 *)p - screen[0]);
        plog_val[plog_n] = value;
        if (++plog_n != park_fail)
            *(u32 *)p = value;
        if (park_sneak && plog_n == 47)
            screen[0][park_sneak / 4] &= park_sneak >= 0x2000 ? ~BIT(0) : ~BIT(27);
        return;
    }
    if (steps && programmed < steps) {
        assert(p == program[programmed]);
        assert(value == values[programmed]);
        if (++programmed == drop_step)
            return;
        *(u32 *)p = value;
        if (!no_lock && (value & BIT(31))) {
            delayed = p;
            delay = 4;
        }
        return;
    }
    if (p == recover) {
        assert(value == (*(u32 *)p | BIT(31)) && !(value & BIT(29)));
        assert(++attempts == 1);
        if (lock_after >= 0) {
            *(u32 *)p = value;
            delayed = p;
            delay = lock_after;
        }
        return;
    }
    if (display) {
        assert(p != &screen[0][DISP_PLL_CON0 / 4]);
        *(u32 *)p = value;
        return;
    }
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

static void recovery_tests(void)
{
    /* Firmware kept the divider and lock count but dropped ENABLE. */
    for (unsigned i = 0; i < 8; i++) {
        unsigned off = BUS0_PLL_CON0 + i * 0x20;
        recover = &regs[off / 4];
        *recover = BIT(31) | BIT(29) | 0x1234;
        regs[i * 8] = 450;
        samsung_clk_save(regs, NULL, snapshot, ARRAY_SIZE(snapshot));
        *recover = 0x1234;
        attempts = 0;
        for (int state = 0; state < 4; state++) {
            if (state == 1)
                continue;
            regs[CLK_STAT_MUX_BUS0_PLL / 4 + i] = state << 12;
            assert(exynos8890_top_resume_start(caches) == -EIO && !attempts);
        }
        regs[CLK_STAT_MUX_BUS0_PLL / 4 + i] = BIT(12);
        regs[enable[i] / 4] |= BIT(12);
        assert(exynos8890_top_resume_start(caches) == -EIO && !attempts);
        regs[enable[i] / 4] &= ~BIT(12);
        regs[i * 8]++;
        assert(exynos8890_top_resume_start(caches) == -EIO && !attempts);
        regs[i * 8]--;
        regs[G3D_PLL_CON1 / 4]++;
        assert(exynos8890_top_resume_start(caches) == -EIO && !attempts);
        regs[G3D_PLL_CON1 / 4]--;
        lock_after = -1;
        assert(exynos8890_top_resume_start(caches) == -EIO && attempts == 1);
        attempts = 0;
        lock_after = 0;
        assert(exynos8890_top_resume_start(caches) == -ETIMEDOUT && attempts == 1);
        assert(!(*recover & BIT(29)));
        *recover = 0x1234;
        attempts = 0;
        lock_after = 6;
        assert(exynos8890_top_resume_start(caches) > 0 && attempts == 1);
        assert(*recover == (BIT(31) | BIT(29) | 0x1234));
        delayed = recover = NULL;
    }
    /* The batch is rejected before any write if a later PLL is unsafe. */
    unsigned *bus0 = &regs[BUS0_PLL_CON0 / 4], *bus1 = &regs[BUS1_PLL_CON0 / 4];
    *bus0 = *bus1 = 0x1234;
    recover = NULL;
    attempts = 0;
    regs[BUS1_PLL_LOCK / 4]++;
    assert(exynos8890_top_resume_start(caches) == -EIO && !attempts);
    regs[BUS1_PLL_LOCK / 4]--;
    /* An enabled but unlocked isolated PLL is restarted, enable included. */
    program[0] = bus0;
    values[0] = 0x1234 | BIT(31);
    program[1] = bus1;
    values[1] = 0x1234;
    program[2] = bus1;
    values[2] = 0x1234 | BIT(31);
    steps = 3;
    programmed = 0;
    *bus1 |= BIT(31);
    assert(exynos8890_top_resume_start(caches) > 0 && programmed == 3);
    assert(*bus0 == (0x1234 | BIT(31) | BIT(29)) && *bus1 == *bus0);
    /* The same restart is vetoed when the mux status leaves the oscillator. */
    *bus1 &= ~BIT(29);
    programmed = 0;
    regs[CLK_STAT_MUX_BUS0_PLL / 4 + 1] = BIT(13);
    assert(exynos8890_top_resume_start(caches) == -ETIMEDOUT && !programmed);
    regs[CLK_STAT_MUX_BUS0_PLL / 4 + 1] = BIT(12);
    steps = programmed = 0;
    delayed = NULL;
    puts("PASS: eight enable-only recoveries, mux/lock/config vetoes, rejected writes and restarts");
}

static void restart_tests(void)
{
    /* Representative 26 MHz rates; the lock timer is P * 150, audio P * 3000. */
    static const unsigned rates[8][3] = {
        {528, 13, 0}, {400, 13, 0}, {336, 13, 0}, {288, 4, 0},
        {184, 4, 0}, {131, 4, 0}, {46, 1, 1}, {129, 4, 0},
    };
    unsigned con0[8], audk = (uint16_t)-30247;

    for (unsigned i = 0; i < 8; i++) {
        unsigned off = BUS0_PLL_CON0 + i * 0x20;
        con0[i] = (rates[i][0] << 16) | (rates[i][1] << 8) | rates[i][2] |
                  BIT(5) | BIT(31) | BIT(29);
        regs[i * 8] = rates[i][1] * (i == 6 ? 3000 : 150);
        regs[off / 4] = con0[i];
        regs[(off + 4) / 4] = i == 6 ? audk : 0;
        regs[(off + 8) / 4] = 0;
        regs[CLK_CON_MUX_BUS0_PLL / 4 + i] = BIT(21);
        regs[CLK_STAT_MUX_BUS0_PLL / 4 + i] = BIT(12);
    }
    samsung_clk_save(regs, NULL, snapshot, ARRAY_SIZE(snapshot));

    unsigned *con = &regs[BUS1_PLL_CON0 / 4];
    unsigned target = con0[1] & ~(BIT(31) | BIT(29));
    unsigned drifted = (target & ~(0x3fu << 8)) | ((rates[1][1] + 1) << 8);

    /* Enabled with intact controls but no lock: verified disable and enable. */
    *con = target | BIT(31);
    program[0] = con;
    values[0] = target;
    program[1] = con;
    values[1] = target | BIT(31);
    steps = 2;
    programmed = 0;
    assert(exynos8890_top_resume_start(caches) > 0 && programmed == 2);
    assert(*con == con0[1]);

    /* A drifted P divider is reprogrammed through the same restart. */
    *con = drifted | BIT(31) | BIT(29);
    program[0] = con;
    values[0] = drifted | BIT(29);
    program[1] = con;
    values[1] = target;
    program[2] = con;
    values[2] = target | BIT(31);
    steps = 3;
    programmed = 0;
    assert(exynos8890_top_resume_start(caches) > 0 && programmed == 3);
    assert(*con == con0[1]);

    /* A drifted running PLL that still feeds its mux is rejected untouched. */
    *con = drifted | BIT(31) | BIT(29);
    steps = programmed = 0;
    regs[CLK_CON_MUX_BUS0_PLL / 4 + 1] |= BIT(12);
    assert(exynos8890_top_resume_start(caches) == -EIO);
    regs[CLK_CON_MUX_BUS0_PLL / 4 + 1] &= ~BIT(12);
    regs[CLK_STAT_MUX_BUS0_PLL / 4 + 1] = BIT(13);
    assert(exynos8890_top_resume_start(caches) == -EIO);
    regs[CLK_STAT_MUX_BUS0_PLL / 4 + 1] = BIT(12);
    assert(*con == (drifted | BIT(31) | BIT(29)));

    /* Drift outside the known fields is never reprogrammed. */
    *con = con0[1] | BIT(7);
    assert(exynos8890_top_resume_start(caches) == -EIO && !programmed);
    *con = con0[1];

    /* An ignored disable write stops the restart. */
    *con = target | BIT(31);
    program[0] = con;
    values[0] = target;
    program[1] = con;
    values[1] = target | BIT(31);
    steps = 2;
    programmed = 0;
    drop_step = 1;
    assert(exynos8890_top_resume_start(caches) == -EIO && programmed == 1);
    assert(*con == (target | BIT(31)));

    /* An ignored enable write leaves the PLL stopped and fails the wait. */
    drop_step = 2;
    programmed = 0;
    assert(exynos8890_top_resume_start(caches) == -EIO && programmed == 2);
    assert(*con == target);
    drop_step = 0;

    /* A restart that never locks times out with the PLL enabled. */
    *con = target | BIT(31);
    programmed = 0;
    no_lock = true;
    assert(exynos8890_top_resume_start(caches) == -ETIMEDOUT && programmed == 2);
    assert(*con == (target | BIT(31)));
    no_lock = false;
    *con = con0[1];

    /* Firmware enabling a stopped PLL is recovered back to stopped. */
    regs[G3D_PLL_CON0 / 4] = con0[7] & ~(BIT(31) | BIT(29));
    samsung_clk_save(regs, NULL, snapshot, ARRAY_SIZE(snapshot));
    regs[G3D_PLL_CON0 / 4] = con0[7];
    program[0] = &regs[G3D_PLL_CON0 / 4];
    values[0] = con0[7] & ~BIT(31);
    program[1] = &regs[G3D_PLL_CON0 / 4];
    values[1] = con0[7] & ~(BIT(31) | BIT(29));
    steps = 2;
    programmed = 0;
    assert(exynos8890_top_resume_start(caches) > 0 && programmed == 2);
    assert(regs[G3D_PLL_CON0 / 4] == (con0[7] & ~(BIT(31) | BIT(29))));

    /* Audio restart keeps the fraction; a changed CON2 vetoes everything. */
    regs[AUD_PLL_CON0 / 4] = con0[6] & ~BIT(29);
    program[0] = &regs[AUD_PLL_CON0 / 4];
    values[0] = con0[6] & ~(BIT(31) | BIT(29));
    program[1] = &regs[AUD_PLL_CON0 / 4];
    values[1] = (con0[6] & ~(BIT(31) | BIT(29))) | BIT(31);
    steps = 2;
    programmed = 0;
    assert(exynos8890_top_resume_start(caches) > 0 && programmed == 2);
    assert(regs[AUD_PLL_CON0 / 4] == con0[6]);
    regs[AUD_PLL_CON0 / 4] = con0[6] & ~BIT(29);
    regs[AUD_PLL_CON2 / 4] ^= BIT(4);
    programmed = 0;
    steps = 0;
    assert(exynos8890_top_resume_start(caches) == -EIO && !programmed);
    regs[AUD_PLL_CON2 / 4] ^= BIT(4);
    regs[AUD_PLL_CON0 / 4] = con0[6];
    delayed = NULL;
    puts("PASS: restarts of unlocked and drifted PLLs with isolation, write and lock vetoes");
}

static void full_recovery(bool disp)
{
    /* Match representative 26 MHz rate-table entries, including signed K. */
    static const unsigned params[][3] = {
        {528,13,0}, {400,13,0}, {336,13,0}, {288,4,0},
        {184,4,1}, {131,4,1}, {46,1,1}, {129,4,1}, {336,13,4}
    };
    unsigned *base = disp ? screen[0] : regs;
    struct samsung_clock_reg_cache *c = &caches[0];
    unsigned count = disp ? 1 : 8;

    for (unsigned i = 0; i < count; i++) {
        const unsigned *rate = params[disp ? 8 : i];
        unsigned *con = base + BUS0_PLL_CON0 / 4 + 8 * i;
        unsigned *timer = base + 8 * i;
        unsigned pms = (rate[0] << 16) | (rate[1] << 8) | rate[2] | BIT(5);
        unsigned ticks = rate[1] * (i == 6 ? 3000 : 150);
        unsigned k = i == 6 ? (uint16_t)-30247 : 0;
        *timer = ticks;
        *con = pms | BIT(29) | BIT(31);
        con[1] = k;
        base[CLK_CON_MUX_BUS0_PLL / 4 + i] = BIT(21);
        base[(disp ? CLK_STAT_MUX_DISP_PLL : CLK_STAT_MUX_BUS0_PLL) / 4 + i] = BIT(12);
        samsung_clk_save(base, NULL, c->rdump, c->rd_num);
        program[0] = timer;
        values[0] = ticks;
        program[1] = con;
        values[1] = pms;
        if (k) {
            program[2] = con + 1;
            values[2] = k;
        }
        steps = k ? 4 : 3;
        program[steps - 1] = con;
        values[steps - 1] = pms | BIT(31);
        for (drop_step = 1; drop_step <= steps + 1; drop_step++) {
            *timer = *con = con[1] = programmed = 0;
            int ret = c->resume_start(c);
            if (drop_step <= steps)
                assert(ret == -EIO && programmed == drop_step);
            else
                assert(ret > 0 && programmed == steps && *timer == ticks &&
                       *con == (pms | BIT(29) | BIT(31)) && con[1] == k);
        }
        steps = 0;
        delayed = NULL;
    }
}

static void display_tests(void)
{
    static struct samsung_clk_reg_dump d0[ARRAY_SIZE(disp0_clk_regs)];
    static struct samsung_clk_reg_dump d1[ARRAY_SIZE(disp1_clk_regs)];
    display = board = true;
    pm_suspend_target_state = PM_SUSPEND_MEM;
    caches[0] = (struct samsung_clock_reg_cache){
        .reg_base = screen[0], .rdump = d0, .rd_num = ARRAY_SIZE(d0),
        .power_state = exynos8890_disp0_power, .resume_start = exynos8890_disp0_resume_start
    };
    caches[1] = (struct samsung_clock_reg_cache){
        .reg_base = screen[1], .rdump = d1, .rd_num = ARRAY_SIZE(d1),
        .power_state = exynos8890_disp1_power
    };
    for (unsigned i = 0; i < ARRAY_SIZE(d0); i++)
        d0[i].offset = disp0_clk_regs[i];
    for (unsigned i = 0; i < ARRAY_SIZE(d1); i++)
        d1[i].offset = disp1_clk_regs[i];
    exynos8890_display_pmu = NULL;
    assert(samsung_clk_suspend(NULL) == -ENODEV);
    exynos8890_display_pmu = &pmu;
    for (int j = 0; j < 2; j++) {
        pmu.status[1 - j] = 0;
        for (int k = 1; k < 15; k++) {
            pmu.status[j] = k;
            assert(samsung_clk_suspend(NULL) == -EBUSY);
        }
        pmu.status[j] = -EIO;
        assert(samsung_clk_suspend(NULL) == -EIO);
    }
    for (int mode = 15; mode >= 0; mode--) {
        for (int j = 0; j < 2; j++) {
            pmu.status[j] = mode & BIT(j) ? 0x1f : 0;
            screen[j][0x200 / 4] = 0x40 + j;
        }
        assert(!samsung_clk_suspend(NULL));
        for (int j = 0; j < 2; j++) {
            pmu.status[j] = mode & BIT(j + 2) ? 15 : 0;
            screen[j][0x200 / 4] = 0;
            access_count[j] = 0;
        }
        samsung_clk_resume(NULL);
        for (int j = 0; j < 2; j++) {
            bool valid = (mode & (5 << j)) == (5 << j);
            assert(!!access_count[j] == valid);
            assert(screen[j][0x200 / 4] == (valid ? 0x40u + j : 0));
        }
    }
    pmu.status[0] = pmu.status[1] = 15;
    assert(!samsung_clk_suspend(NULL));
    pmu.status[0] = -EIO;
    pmu.status[1] = 3;
    access_count[0] = access_count[1] = 0;
    samsung_clk_resume(NULL);
    assert(!access_count[0] && !access_count[1]);

    pmu.status[0] = 15;
    pmu.status[1] = 0;
    screen[0][DISP_PLL_LOCK / 4] = 450;
    recover = &screen[0][DISP_PLL_CON0 / 4];
    *recover = BIT(31) | BIT(29) | 0x1234;
    screen[0][CLK_CON_MUX_DISP_PLL / 4] = BIT(12);
    assert(!samsung_clk_suspend(NULL));
    *recover = 0x1234;
    screen[0][CLK_CON_MUX_DISP_PLL / 4] = 0;
    critical = attempts = 0;
    screen[0][CLK_STAT_MUX_DISP_PLL / 4] = BIT(13);
    samsung_clk_resume(NULL);
    assert(critical == 1 && !attempts);
    critical = 0;
    screen[0][CLK_STAT_MUX_DISP_PLL / 4] = BIT(12);
    lock_after = 4;
    samsung_clk_resume(NULL);
    assert(!critical && attempts == 1 && (*recover & BIT(29)));
    assert(screen[0][CLK_CON_MUX_DISP_PLL / 4] == BIT(12));
    puts("PASS: display power transitions, partial states, PMU errors and DISP PLL recovery");
}

static void power_tests(void)
{
    static struct samsung_clk_reg_dump d0[ARRAY_SIZE(disp0_clk_regs)];
    static struct samsung_clk_reg_dump d1[ARRAY_SIZE(disp1_clk_regs)];
    const unsigned pms = (528u << 16) | (13u << 8) | BIT(5);
    const unsigned ticks = 13 * 150;
    unsigned *con = &screen[0][DISP_PLL_CON0 / 4];
    unsigned *stat = &screen[0][CLK_STAT_MUX_DISP_PLL / 4];
    unsigned *timer = &screen[0][DISP_PLL_LOCK / 4];

    display = board = true;
    pm_suspend_target_state = PM_SUSPEND_MEM;
    for (unsigned i = 0; i < ARRAY_SIZE(d0); i++)
        d0[i].offset = disp0_clk_regs[i];
    for (unsigned i = 0; i < ARRAY_SIZE(d1); i++)
        d1[i].offset = disp1_clk_regs[i];
    caches[0] = (struct samsung_clock_reg_cache){
        .reg_base = screen[0], .rdump = d0, .rd_num = ARRAY_SIZE(d0),
        .power_state = exynos8890_disp0_power,
        .power_on = exynos8890_disp0_power_on,
        .resume_start = exynos8890_disp0_resume_start,
    };
    caches[1] = (struct samsung_clock_reg_cache){
        .reg_base = screen[1], .rdump = d1, .rd_num = ARRAY_SIZE(d1),
        .power_state = exynos8890_disp1_power,
    };

    /* Healthy pipeline before sleep; QCH controls hold the boot QCH_DIS. */
    memset(screen[0], 0, sizeof(screen[0]));
    memset(screen[1], 0, sizeof(screen[1]));
    *timer = ticks;
    *con = pms | BIT(31) | BIT(29);
    screen[0][CLK_CON_MUX_DISP_PLL / 4] = BIT(21);
    *stat = BIT(12);
    screen[0][QCH_CTRL_DECON0 / 4] = 0x000F1000u;
    screen[1][0x200 / 4] = 0x41;
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[0] = pmu.status[1] = 15;
    assert(!samsung_clk_suspend(NULL));

    /* Deep sleep: DISP0 loses power and every CMU register. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[1] = 15;
    pmu.power_after = 3;
    memset(screen[0], 0, sizeof(screen[0]));
    *stat = BIT(12);
    access_count[0] = access_count[1] = 0;
    errors = critical = 0;
    program[0] = timer;
    values[0] = ticks;
    program[1] = con;
    values[1] = pms;
    program[2] = con;
    values[2] = pms | BIT(31);
    steps = 3;
    programmed = 0;
    samsung_clk_resume(NULL);
    assert(pmu.writes == 2 && pmu.seq[0] == 0x4088 && pmu.seq[1] == 0x4080);
    assert(pmu.option == 2 && pmu.config == 15 && pmu.polls == 3);
    assert(programmed == 3 && !critical);
    assert(*con == (pms | BIT(31) | BIT(29)));
    assert(access_count[0] && access_count[1]);
    assert(screen[0][QCH_CTRL_DECON0 / 4] == 0x000F1000u);
    assert(screen[1][0x200 / 4] == 0x41);

    /* A domain that never reports ready keeps its CMU untouched. */
    steps = programmed = 0;
    delayed = NULL;
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[1] = 15;
    memset(screen[0], 0, sizeof(screen[0]));
    access_count[0] = access_count[1] = 0;
    errors = critical = 0;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(pmu.writes == 2 && pmu.polls == 10001);
    assert(!access_count[0] && access_count[1]);
    assert(errors && !critical);
    assert(screen[0][QCH_CTRL_DECON0 / 4] == 0);

    /* A rejected CONFIG write stops the sequence before any poll. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[1] = 15;
    pmu.fail_write = 2;
    access_count[0] = 0;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(pmu.writes == 2 && pmu.polls == 1 && !access_count[0]);

    /* A rejected OPTION write stops the sequence before CONFIG. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[1] = 15;
    pmu.fail_write = 1;
    access_count[0] = 0;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(pmu.writes == 1 && pmu.seq_len == 1 && !pmu.config && !access_count[0]);

    /* Status read errors and partial states never reach the power write. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[0] = -EIO;
    pmu.status[1] = 15;
    access_count[0] = 0;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(!pmu.writes && !access_count[0]);
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[0] = 7;
    pmu.status[1] = 15;
    access_count[0] = 0;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(!pmu.writes && !access_count[0]);

    /* Board and regmap guards. */
    board = false;
    memset(&pmu, 0, sizeof(pmu));
    assert(exynos8890_disp0_power_on() == 0 && !pmu.writes);
    board = true;
    exynos8890_display_pmu = NULL;
    assert(exynos8890_disp0_power_on() == -ENODEV);
    exynos8890_display_pmu = &pmu;

    /* Power can come back while the PLL itself is not recoverable. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[1] = 15;
    pmu.power_after = 2;
    memset(screen[0], 0, sizeof(screen[0]));
    *stat = BIT(13);
    access_count[0] = 0;
    critical = errors = programmed = 0;
    program[0] = timer;
    values[0] = ticks;
    steps = 1;
    caches[0].skipped = caches[1].skipped = false;
    samsung_clk_resume(NULL);
    assert(pmu.writes == 2 && critical == 1 && !programmed);
    steps = 0;

    /* Losing the lock while the domain stays up restarts the DISP PLL. */
    memset(&pmu, 0, sizeof(pmu));
    pmu.status[0] = pmu.status[1] = 15;
    memset(screen[0], 0, sizeof(screen[0]));
    memset(screen[1], 0, sizeof(screen[1]));
    *timer = ticks;
    *con = pms | BIT(31) | BIT(29);
    screen[0][CLK_CON_MUX_DISP_PLL / 4] = BIT(21);
    *stat = BIT(12);
    screen[0][QCH_CTRL_DECON0 / 4] = 0x000F1000u;
    screen[1][0x200 / 4] = 0x41;
    assert(!samsung_clk_suspend(NULL));
    *con &= ~BIT(29);
    access_count[0] = 0;
    critical = errors = 0;
    program[0] = con;
    values[0] = pms;
    program[1] = con;
    values[1] = pms | BIT(31);
    steps = 2;
    programmed = 0;
    samsung_clk_resume(NULL);
    assert(!pmu.writes && !critical && programmed == 2);
    assert(*con == (pms | BIT(31) | BIT(29)));
    assert(screen[0][QCH_CTRL_DECON0 / 4] == 0x000F1000u);
    steps = programmed = 0;
    delayed = NULL;
    puts("PASS: DISP0 power-up ordering, vetoes, timeouts and unlocked-PLL restart");
}

static void parking_tests(void)
{
    /* The vendor disp0_prev(0) order: 20 Q-channel arms, 27 parked muxes. */
    static const unsigned qch[20] = {
        QCH_CTRL_AXI_LH_ASYNC_MI_DISP0SFR, QCH_CTRL_CMU_DISP0,
        QCH_CTRL_PMU_DISP0, QCH_CTRL_SYSREG_DISP0, QCH_CTRL_DECON0,
        QCH_CTRL_VPP0_G0, QCH_CTRL_VPP0_G1, QCH_CTRL_DSIM0, QCH_CTRL_DSIM1,
        QCH_CTRL_DSIM2, QCH_CTRL_HDMI, QCH_CTRL_DP, QCH_CTRL_PPMU_DISP0_0,
        QCH_CTRL_PPMU_DISP0_1, QCH_CTRL_SMMU_DISP0_0, QCH_CTRL_SMMU_DISP0_1,
        QCH_CTRL_SFW_DISP0_0, QCH_CTRL_SFW_DISP0_1,
        QCH_CTRL_LH_ASYNC_SI_R_TOP_DISP, QCH_CTRL_LH_ASYNC_SI_TOP_DISP,
    };
    static const unsigned mux[27] = {
        CLK_CON_MUX_DISP_PLL, CLK_CON_MUX_ACLK_DISP0_0_400_USER,
        CLK_CON_MUX_ACLK_DISP0_1_400_USER,
        CLK_CON_MUX_SCLK_DISP0_DECON0_ECLK0_USER,
        CLK_CON_MUX_SCLK_DISP0_DECON0_VCLK0_USER,
        CLK_CON_MUX_SCLK_DISP0_DECON0_VCLK1_USER,
        CLK_CON_MUX_SCLK_DISP0_HDMI_AUDIO_USER,
        CLK_CON_MUX_ACLK_DISP0_1_400_DISP0,
        CLK_CON_MUX_SCLK_DISP0_DECON0_ECLK0_DISP0,
        CLK_CON_MUX_SCLK_DISP0_DECON0_VCLK0_DISP0,
        CLK_CON_MUX_SCLK_DISP0_DECON0_VCLK1_DISP0,
        CLK_CON_MUX_SCLK_DISP0_HDMI_AUDIO_DISP0,
        CLK_CON_MUX_PHYCLK_MIPIDPHY0_BITCLKDIV2_USER_DISP0,
        CLK_CON_MUX_PHYCLK_MIPIDPHY1_BITCLKDIV2_USER_DISP0,
        CLK_CON_MUX_PHYCLK_MIPIDPHY2_BITCLKDIV2_USER_DISP0,
        CLK_CON_MUX_PHYCLK_HDMIPHY_PIXEL_CLKO_USER,
        CLK_CON_MUX_PHYCLK_HDMIPHY_TMDS_CLKO_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY0_RXCLKESC0_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY0_BITCLKDIV8_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY1_RXCLKESC0_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY1_BITCLKDIV8_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY2_RXCLKESC0_USER,
        CLK_CON_MUX_PHYCLK_MIPIDPHY2_BITCLKDIV8_USER,
        CLK_CON_MUX_PHYCLK_DPPHY_CH0_TXD_CLK_USER,
        CLK_CON_MUX_PHYCLK_DPPHY_CH1_TXD_CLK_USER,
        CLK_CON_MUX_PHYCLK_DPPHY_CH2_TXD_CLK_USER,
        CLK_CON_MUX_PHYCLK_DPPHY_CH3_TXD_CLK_USER,
    };
    static struct samsung_clk_reg_dump d0[ARRAY_SIZE(disp0_clk_regs)];
    static struct samsung_clk_reg_dump d1[ARRAY_SIZE(disp1_clk_regs)];
    const unsigned qch0 = 0x000F0000, mux0 = BIT(21) | BIT(12);
    const unsigned parked = BIT(21) | BIT(27);

    display = board = true;
    pm_suspend_target_state = PM_SUSPEND_MEM;
    pmu.status[0] = pmu.status[1] = 15;
    for (unsigned i = 0; i < ARRAY_SIZE(d0); i++)
        d0[i].offset = disp0_clk_regs[i];
    for (unsigned i = 0; i < ARRAY_SIZE(d1); i++)
        d1[i].offset = disp1_clk_regs[i];
    caches[0] = (struct samsung_clock_reg_cache){
        .reg_base = screen[0], .rdump = d0, .rd_num = ARRAY_SIZE(d0),
        .power_state = exynos8890_disp0_power,
        .power_on = exynos8890_disp0_power_on,
        .prepare_sleep = exynos8890_disp0_prepare,
        .resume_start = exynos8890_disp0_resume_start,
    };
    caches[1] = (struct samsung_clock_reg_cache){
        .reg_base = screen[1], .rdump = d1, .rd_num = ARRAY_SIZE(d1),
        .power_state = exynos8890_disp1_power,
    };
    parking = true;

#define RESET_PARK()                                                        \
    do {                                                                    \
        for (unsigned r = 0; r < 20; r++)                                   \
            screen[0][qch[r] / 4] = qch0;                                   \
        for (unsigned r = 0; r < 27; r++)                                   \
            screen[0][mux[r] / 4] = mux0;                                   \
    } while (0)

    /* Success: 47 verified writes in vendor order and a parked end state. */
    RESET_PARK();
    plog_n = 0;
    park_fail = park_sneak = 0;
    assert(exynos8890_disp0_prepare(screen[0]) == 0 && plog_n == 47);
    for (unsigned i = 0; i < 20; i++) {
        assert(plog_off[i] == qch[i] / 4 && plog_val[i] == (qch0 | 1));
        assert(screen[0][qch[i] / 4] == (qch0 | 1));
    }
    for (unsigned i = 0; i < 27; i++) {
        assert(plog_off[20 + i] == mux[i] / 4 && plog_val[20 + i] == parked);
        assert(screen[0][mux[i] / 4] == parked);
    }

    /* Other boards are left alone. */
    board = false;
    plog_n = 0;
    assert(exynos8890_disp0_prepare(screen[0]) == 0 && !plog_n);
    board = true;

    /* Any rejected write unwinds every earlier one in reverse order. */
    for (int f = 1; f <= 47; f++) {
        RESET_PARK();
        plog_n = 0;
        park_fail = f;
        assert(exynos8890_disp0_prepare(screen[0]) == -EIO && plog_n == 2 * f);
        for (int u = 0; u < f; u++) {
            int orig = f - 1 - u;
            assert(plog_off[f + u] ==
                   (unsigned)(orig < 20 ? qch[orig] : mux[orig - 20]) / 4);
            assert(plog_val[f + u] == (unsigned)(orig < 20 ? qch0 : mux0));
        }
        for (unsigned i = 0; i < 20; i++)
            assert(screen[0][qch[i] / 4] == qch0);
        for (unsigned i = 0; i < 27; i++)
            assert(screen[0][mux[i] / 4] == mux0);
        park_fail = 0;
    }

    /* The recheck catches a silently unparked word and unwinds all 47. */
    for (int s = 0; s < 2; s++) {
        RESET_PARK();
        plog_n = 0;
        park_sneak = (int)(s ? mux[9] : qch[5]);
        assert(exynos8890_disp0_prepare(screen[0]) == -EIO && plog_n == 94);
        for (unsigned i = 0; i < 20; i++)
            assert(screen[0][qch[i] / 4] == qch0);
        for (unsigned i = 0; i < 27; i++)
            assert(screen[0][mux[i] / 4] == mux0);
        park_sneak = 0;
    }

    /* The suspend flow runs the hook after the snapshots and vetoes entry. */
    RESET_PARK();
    plog_n = 0;
    park_fail = 12;
    assert(samsung_clk_suspend(NULL) == -EIO && plog_n == 24);
    for (unsigned i = 0; i < 20; i++)
        assert(screen[0][qch[i] / 4] == qch0);
    for (unsigned i = 0; i < 27; i++)
        assert(screen[0][mux[i] / 4] == mux0);
    park_fail = 0;
    plog_n = 0;
    assert(!samsung_clk_suspend(NULL) && plog_n == 47);
    for (unsigned i = 0; i < 20; i++)
        assert(screen[0][qch[i] / 4] == (qch0 | 1));
    for (unsigned i = 0; i < 27; i++)
        assert(screen[0][mux[i] / 4] == parked);
    parking = false;
#undef RESET_PARK
    puts("PASS: 47 DISP0 parking writes in vendor order, 47 unwinds and the recheck");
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
    recovery_tests();
    restart_tests();
    full_recovery(false);
    display_tests();
    power_tests();
    parking_tests();
    recover = delayed = NULL;
    full_recovery(true);
    puts("PASS: nine frequency restores and all 28 dropped programming writes");
    puts("PASS: entry checks including all 104 rejected enables, lock loss and rollback");
    puts("PASS: 8 kernel replay cases, exact CAL order across two CMUs");
}
