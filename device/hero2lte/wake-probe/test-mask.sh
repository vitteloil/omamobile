#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the candidate's actual callbacks with a host-side fake regmap.
set -euo pipefail
src=${1:?pass the hero2lte-deep-wake kernel root}/drivers/pinctrl/samsung/pinctrl-exynos.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp/check.c" "$tmp/check"; rmdir "$tmp"' EXIT
cat > "$tmp/check.c" <<'EOF'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define READ_ONCE(x) (x)
#define EXYNOS5433_EINT_WAKEUP_MASK 0x060c
#define PM_SUSPEND_MEM 3
#define pr_err(...) fprintf(stderr, __VA_ARGS__)
static int pm_suspend_target_state;
static u32 eint_wake_mask_values[1];
struct regmap { u32 value; int reads, writes, fail_read, fail_write, ignore; };
static int regmap_read(struct regmap *m, int reg, unsigned int *out)
{
    assert(reg == 0x060c);
    if (++m->reads == m->fail_read) return -EIO;
    *out = m->value;
    return 0;
}
static int regmap_write(struct regmap *m, int reg, u32 value)
{
    assert(reg == 0x060c);
    if (++m->writes == m->fail_write) return -EIO;
    if (m->writes != m->ignore) m->value = value;
    return 0;
}
EOF
sed -n '/^struct hero2lte_wake_state {/,/^static const struct syscore_ops hero2lte_wake_ops/{ /^static const struct syscore_ops/!p; }' "$src" >> "$tmp/check.c"
cat >> "$tmp/check.c" <<'EOF'
int main(void)
{
    const u32 original = 0x11223344, target = 0xbfefbfdf;
    struct regmap m = { .value = original };
    struct hero2lte_wake_state s = {0};

    pm_suspend_target_state = PM_SUSPEND_MEM;
    assert(hero2lte_prepare_mask(&s) == -EBUSY);
    s.pmu = &m;
    for (int i = 0; i < PM_SUSPEND_MEM; ++i) {
        pm_suspend_target_state = i;
        assert(!hero2lte_prepare_mask(&s));
        hero2lte_restore_mask(&s);
    }
    pm_suspend_target_state = PM_SUSPEND_MEM;
    eint_wake_mask_values[0] = target | BIT(20);
    assert(hero2lte_prepare_mask(&s) == -EINVAL);
    eint_wake_mask_values[0] = target | BIT(30);
    assert(hero2lte_prepare_mask(&s) == -EINVAL);
    assert(!m.reads && !m.writes);
    for (int i = 0; i < 2; ++i) {
        eint_wake_mask_values[0] = target ^ (i ? BIT(5) : 0);
        assert(!hero2lte_prepare_mask(&s));
        assert(m.value == eint_wake_mask_values[0] && s.armed);
        assert(hero2lte_prepare_mask(&s) == -EBUSY);
        hero2lte_restore_mask(&s);
        assert(m.value == original && !s.armed);
    }
    for (int i = 0; i < 4; ++i) {
        m = (struct regmap){ .value = original };
        if (i == 0) m.fail_read = 1;
        if (i == 1) m.fail_write = 1;
        if (i == 2) m.fail_read = 2;
        if (i == 3) m.ignore = 1;
        assert(hero2lte_prepare_mask(&s) == -EIO);
        assert(m.value == original && !s.armed);
        assert(m.writes == (i ? 2 : 0));
    }
    m = (struct regmap){ .value = original, .fail_write = 2 };
    assert(!hero2lte_prepare_mask(&s));
    hero2lte_restore_mask(&s);
    assert(s.armed && hero2lte_prepare_mask(&s) == -EBUSY);
    hero2lte_restore_mask(&s);
    assert(!s.armed && m.value == original);
    puts("ok - state gates, live wake policy, readback and rollback");
}
EOF
cc -std=c11 -Wall -Wextra -Werror "$tmp/check.c" -o "$tmp/check"
"$tmp/check"
