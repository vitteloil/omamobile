// SPDX-License-Identifier: GPL-2.0-only
/* Read-only Exynos8890 ALIVE wake mask sampling at the s2idle boundary. */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/soc/samsung/exynos-pmu.h>
#include <linux/suspend.h>
#include <trace/events/power.h>

/* Samsung Exynos8890 exynos-powermode.c, PMU_EINT_WAKEUP_MASK. */
#define EXYNOS8890_EINT_WAKEUP_MASK 0x060c

static struct regmap *pmu;

static int sample_mask(const char *phase)
{
	unsigned int mask;
	int ret;

	ret = regmap_read(pmu, EXYNOS8890_EINT_WAKEUP_MASK, &mask);
	if (ret)
		pr_err("%s EINT read failed: %d\n", phase, ret);
	else
		pr_info("%s EINT mask 0x%08x\n", phase, mask);
	return ret;
}

static void observe_suspend(void *data, const char *action, int val, bool start)
{
	if (val == PM_SUSPEND_TO_IDLE && !strcmp(action, "machine_suspend"))
		sample_mask(start ? "enter" : "exit");
}

static int __init hero2lte_wake_init(void)
{
	struct device_node *np;
	int ret;

	if (!of_device_is_compatible(of_root, "samsung,hero2lte") ||
	    !of_device_is_compatible(of_root, "samsung,exynos8890"))
		return -ENODEV;

	np = of_find_compatible_node(NULL, NULL, "samsung,exynos8890-pmu");
	if (!np)
		return -ENODEV;
	pmu = exynos_get_pmu_regmap_by_phandle(np, NULL);
	of_node_put(np);
	if (IS_ERR(pmu))
		return PTR_ERR(pmu);

	/* A trace callback cannot wait for a sleeping bus or lock. */
	if (regmap_might_sleep(pmu) || IS_ENABLED(CONFIG_PREEMPT_RT))
		return -EOPNOTSUPP;
	ret = sample_mask("awake");
	if (ret)
		return ret;
	return register_trace_suspend_resume(observe_suspend, NULL);
}
module_init(hero2lte_wake_init);

static void __exit hero2lte_wake_exit(void)
{
	unregister_trace_suspend_resume(observe_suspend, NULL);
	tracepoint_synchronize_unregister();
}
module_exit(hero2lte_wake_exit);

MODULE_DESCRIPTION("Galaxy S7 edge s2idle wake mask observer");
MODULE_LICENSE("GPL");
