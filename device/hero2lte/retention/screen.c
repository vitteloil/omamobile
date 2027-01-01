// SPDX-License-Identifier: GPL-2.0-only
/* Host-only Exynos8890 DRM callback checks. No actual DRM device or MMIO. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define BIT(n) (1u << (n))
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
struct drm_atomic_commit;
struct device { void *data; };
struct samsung_dsim_driver_data { int num_clks, clk_data; };
struct samsung_dsim {
    unsigned state;
    struct device *dev;
    struct samsung_dsim_driver_data *driver_data;
};
struct drm_bridge { struct samsung_dsim *dsi; };
enum failure { OK, PM, INIT, SUPPLY, CLOCKS, PHY, VCLK, RESET };
static enum failure fault;
static int refs, output, clocks, rails, irq_count, events, frames;
#define bridge_to_dsi(b) ((b)->dsi)
#define dev_get_drvdata(d) ((d)->data)
#define samsung_dsim_hw_is_exynos(hw) false /* 8890 eagerly initializes */
#define pm_runtime_resume_and_get(d) (fault == PM ? -EIO : ++refs)
#define pm_runtime_put_sync(d) assert(--refs == 0)
#define samsung_dsim_init(d) (fault == INIT ? -EIO : 0)
#define samsung_dsim_set_display_mode(d) assert(refs == 1)
#define samsung_dsim_set_display_enable(d, on) (output = (on))
#define regulator_bulk_enable(n, r) (fault == SUPPLY ? -EIO : ++rails)
#define regulator_bulk_disable(n, r) assert(--rails == 0)
#define clk_bulk_prepare_enable(n, c) (assert((n) && rails == 1), fault == CLOCKS ? -EIO : ++clocks)
#define clk_bulk_disable_unprepare(n, c) assert(--clocks == 0)
#define phy_power_on(p) (assert(clocks == 1), fault == PHY ? -EIO : 0)

struct decon8890 {
    bool enabled, frame_counted;
    int irq_vstatus, irq_fifo;
};
struct event_state { void *event; };
struct exynos_drm_crtc {
    struct decon8890 *ctx;
    struct { struct event_state *state; } base;
};
enum { GLOBAL_CONTROL_RUN_STATUS = 1, INTERRUPT_INT_EN, INTERRUPT_FIFO_LEVEL,
       INTERRUPT_FRAME_DONE, INTERRUPT_DISPIF_VSTATUS, INTERRUPT_DISPIF_VSTATUS_VSA };
#define readl(p) (assert(refs == 1), 0)
#define writel(v, p) assert(refs == 1)
#define decon8890_set_vclk(c) (fault == VCLK ? -EIO : 0)
#define decon8890_reset(c) (fault == RESET ? -ETIMEDOUT : 0)
#define decon8890_cfg_all(c) assert(fault == OK)
#define decon8890_mask_trigger(c, m) assert(refs == 1)
#define decon8890_start_black(c) assert(refs == 1)
#define enable_irq(i) (++irq_count)
#define disable_irq(i) assert(--irq_count >= 0)
#define decon8890_led_event(c, on) assert((c)->enabled == (on))
#define decon8890_rmw(...) assert(refs == 1)
#define decon8890_stop(...) assert(refs == 1)
#define spin_lock_irqsave(l, f) ((f) = 1)
#define spin_unlock_irqrestore(l, f) assert(f)
#define drm_crtc_send_vblank_event(c, e) (++events)
#define decon8890_request_update(c) assert((c)->enabled)
#define exynos_crtc_handle_event(c) assert((c)->ctx->enabled)
#define decon8890_run(c) (++frames)
#include "screen.h"

int main(void)
{
    struct samsung_dsim_driver_data driver = {3, 0};
    struct samsung_dsim dsi = {.driver_data = &driver};
    struct device dev = {&dsi};
    struct drm_bridge bridge = {&dsi};
    struct decon8890 ctx = {.irq_vstatus = 1, .irq_fifo = 1};
    struct event_state state = {};
    struct exynos_drm_crtc crtc = {&ctx, {&state}};

    for (unsigned lanes = 0; lanes < 16; lanes++) {
        assert(!samsung_dsim_exynos8890_lanes_ready(lanes, 15));
        assert(samsung_dsim_exynos8890_lanes_ready(lanes | BIT(8), 15) == (lanes == 15));
        assert(samsung_dsim_exynos8890_lanes_ready(lanes | BIT(10), 15) == (lanes == 15));
    }
    for (fault = SUPPLY; fault <= PHY; fault++) {
        assert(samsung_dsim_resume(&dev) == -EIO);
        assert(!clocks && !rails);
    }
    fault = OK;
    assert(!samsung_dsim_resume(&dev) && clocks == 1 && rails == 1);
    for (int i = INIT; i >= OK; i--) {
        fault = i;
        samsung_dsim_atomic_pre_enable(&bridge, NULL);
        samsung_dsim_atomic_enable(&bridge, NULL);
        assert(output == !i && refs == !i);
        samsung_dsim_atomic_disable(&bridge, NULL);
        samsung_dsim_atomic_post_disable(&bridge, NULL);
        assert(!refs && !output && !dsi.state);
    }
    const enum failure cases[] = {PM, VCLK, RESET, OK};
    for (unsigned i = 0; i < 4; i++) {
        fault = cases[i];
        events = frames = 0;
        state.event = &state;
        decon8890_atomic_enable(&crtc);
        decon8890_atomic_flush(&crtc);
        assert(ctx.enabled == !fault && frames == !fault && events == !!fault);
        if (fault)
            assert(!state.event && !refs && !irq_count);
        decon8890_atomic_disable(&crtc);
        assert(!irq_count && !refs && !ctx.enabled);
    }
    puts("PASS: DECON and DSIM callbacks, 48 lane states, power failures and retry");
}
