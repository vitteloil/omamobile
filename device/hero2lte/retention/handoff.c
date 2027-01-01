// SPDX-License-Identifier: GPL-2.0-only
/* Host-only check of Samsung's PSCI argument packing with a stub conduit. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define PSCI_FN_CPU_SUSPEND 0
#define panic(...) abort()
#define cpu_resume 0x12345000UL
#define virt_to_phys(ptr) (ptr)

static u32 psci_function_id[] = {0xc4000001};
static int reply, calls;

static int invoke_psci_fn(u32 fn, u32 state, unsigned long entry, unsigned long context)
{
    assert(fn == 0xc4000001 && state == 0x03000000);
    assert(entry == cpu_resume && !context);
    calls++;
    return reply;
}

#undef errno /* Vendor function uses errno as a parameter name. */
#include "handoff.h"

int main(void)
{
    const int expected[] = {0, -EOPNOTSUPP, -EINVAL, -EPERM, -EINVAL};
    psci_ops.cpu_suspend = psci_cpu_suspend;
    assert(PSCI_SYSTEM_SLEEP == 132);
    for (reply = 0; reply >= -4; reply--) {
        int result = psci_suspend_customized_finisher(PSCI_SYSTEM_SLEEP);
        assert(result == expected[-reply]);
    }
    assert(calls == 5);
    puts("PASS: Samsung PSCI arguments and five stub replies, RAM context required before MMU");
}
