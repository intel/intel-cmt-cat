/*
 * BSD LICENSE
 *
 * Copyright(c) 2020-2026 Intel Corporation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *   * Neither the name of Intel Corporation nor the names of its
 *     contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "hw_monitoring.h"
#include "mock_cap.h"
#include "mock_iordt.h"
#include "mock_perf_monitoring.h"
#include "test.h"

/* what a channel case changes in the group's shared fixture: kept by the case
 * and put back by its teardown, so that the cases after it start from the
 * fixture as wrap_init_mon() made it
 */
#define SAVED_CORES 64
static struct {
        unsigned numa[SAVED_CORES];
        int iordt;
        int iordt_on;
} saved;

static void
save_channel_fixture(const struct test_data *data)
{
        unsigned i;

        assert_true(data->cpu->num_cores <= SAVED_CORES);
        for (i = 0; i < data->cpu->num_cores; ++i)
                saved.numa[i] = data->cpu->cores[i].numa;
        saved.iordt = data->cap_mon->iordt;
        saved.iordt_on = data->cap_mon->iordt_on;
}

static void
restore_channel_fixture(struct test_data *data)
{
        unsigned i;

        for (i = 0; i < data->cpu->num_cores; ++i)
                data->cpu->cores[i].numa = saved.numa[i];
        data->cap_mon->iordt = saved.iordt;
        data->cap_mon->iordt_on = saved.iordt_on;
}

static int
teardown_channel_fixture(void **state)
{
        restore_channel_fixture((struct test_data *)*state);
        return 0;
}

static int
wrap_init_mon(void **state)
{
        int ret;

        expect_any_always(__wrap_perf_mon_init, cpu);
        expect_any_always(__wrap_perf_mon_init, cap);
        will_return_always(__wrap_perf_mon_init, PQOS_RETVAL_OK);

        ret = test_init(state, 1 << PQOS_CAP_TYPE_MON);
        if (ret == 0) {
                struct test_data *data = (struct test_data *)*state;

                ret = hw_mon_init(data->cpu, data->cap);
                assert_int_equal(ret, PQOS_RETVAL_OK);
        }

        return ret;
}

static int
wrap_fini_mon(void **state)
{
        int ret;

        will_return_always(__wrap_perf_mon_fini, PQOS_RETVAL_OK);

        ret = hw_mon_fini();
        assert_int_equal(ret, PQOS_RETVAL_OK);

        return test_fini(state);
}

/* ======== mock ======== */

int
hw_mon_assoc_read(const unsigned lcore, pqos_rmid_t *rmid)
{
        switch (lcore) {
        case 0:
                *rmid = 0;
                break;
        case 1:
                *rmid = 1;
                break;
        case 2:
                *rmid = 2;
                break;
        case 3:
                *rmid = 3;
                break;
        case 4:
                *rmid = 2;
                break;
        default:
                *rmid = 0;
                break;
        }

        return mock_type(int);
}

/* ======== hw_mon_assoc_unused ======== */

static void
test_hw_alloc_assoc_unused(void **state)
{
        struct test_data *data = (struct test_data *)*state;
        int ret;
        struct pqos_mon_poll_ctx ctx;
        struct pqos_mon_options opt;

        memset(&opt, 0, sizeof(opt));

        will_return_maybe(__wrap__pqos_get_cap, data->cap);
        will_return_maybe(__wrap__pqos_get_cpu, data->cpu);
        will_return_maybe(__wrap__pqos_get_dev, data->dev);

        will_return_count(hw_mon_assoc_read, PQOS_RETVAL_OK,
                          data->cpu->num_cores);

        ctx.lcore = 1;
        ctx.cluster = 0;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, 1, UINT32_MAX,
                                  &opt);
        assert_int_equal(ret, PQOS_RETVAL_OK);
        assert_int_equal(ctx.rmid, 4);

        ctx.lcore = 5;
        ctx.cluster = 1;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, 1, UINT32_MAX,
                                  &opt);
        assert_int_equal(ret, PQOS_RETVAL_OK);
        assert_int_equal(ctx.rmid, 1);
}

static void
test_hw_alloc_assoc_unused_invalid_cluster(void **state)
{
        struct test_data *data = (struct test_data *)*state;
        int ret;
        struct pqos_mon_poll_ctx ctx;
        struct pqos_mon_options opt;

        memset(&opt, 0, sizeof(opt));

        will_return_maybe(__wrap__pqos_get_cap, data->cap);
        will_return_maybe(__wrap__pqos_get_cpu, data->cpu);
        will_return_maybe(__wrap__pqos_get_dev, data->dev);

        ctx.lcore = 1;
        ctx.cluster = 5;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, 1, UINT32_MAX,
                                  &opt);
        assert_int_equal(ret, PQOS_RETVAL_ERROR);
}

static void
test_hw_alloc_assoc_unused_range(void **state)
{
        struct test_data *data = (struct test_data *)*state;
        int ret;
        struct pqos_mon_poll_ctx ctx;
        struct pqos_mon_options opt;
        unsigned rmid_min = 10;
        unsigned rmid_max = 20;

        memset(&opt, 0, sizeof(opt));

        will_return_maybe(__wrap__pqos_get_cap, data->cap);
        will_return_maybe(__wrap__pqos_get_cpu, data->cpu);
        will_return_maybe(__wrap__pqos_get_dev, data->dev);

        will_return_count(hw_mon_assoc_read, PQOS_RETVAL_OK,
                          data->cpu->num_cores / 2);

        ctx.lcore = 5;
        ctx.cluster = 0;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, rmid_min,
                                  rmid_max, &opt);
        assert_int_equal(ret, PQOS_RETVAL_OK);
        assert_in_range(ctx.rmid, rmid_min, rmid_max);
}

static void
test_hw_alloc_assoc_unused_not_found(void **state)
{
        struct test_data *data = (struct test_data *)*state;
        int ret;
        struct pqos_mon_poll_ctx ctx;
        struct pqos_mon_options opt;
        unsigned rmid_min = 1;
        unsigned rmid_max = 2;

        memset(&opt, 0, sizeof(opt));

        will_return_maybe(__wrap__pqos_get_cap, data->cap);
        will_return_maybe(__wrap__pqos_get_cpu, data->cpu);
        will_return_maybe(__wrap__pqos_get_dev, data->dev);

        will_return_count(hw_mon_assoc_read, PQOS_RETVAL_OK,
                          data->cpu->num_cores / 2);

        ctx.lcore = 5;
        ctx.cluster = 0;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, rmid_min,
                                  rmid_max, &opt);
        fprintf(stderr, "===> rmid %u\n", ctx.rmid);
        assert_int_equal(ret, PQOS_RETVAL_ERROR);
}

/*
 * A channel whose NUMA node has no online core has no known socket: its RMID
 * stays marked as used, and the allocation for the cluster still succeeds.
 */
static void
test_hw_alloc_assoc_unused_channel_offline(void **state)
{
        struct test_data *data = (struct test_data *)*state;
        struct pqos_mon_poll_ctx ctx;
        struct pqos_mon_options opt;
        unsigned i;
        int ret;

        memset(&opt, 0, sizeof(opt));
        save_channel_fixture(data);

        /* every online core is on NUMA 0 */
        for (i = 0; i < data->cpu->num_cores; ++i)
                data->cpu->cores[i].numa = 0;
        data->cap_mon->iordt = 1;
        data->cap_mon->iordt_on = 1;

        will_return_maybe(__wrap__pqos_get_cap, data->cap);
        will_return_maybe(__wrap__pqos_get_cpu, data->cpu);
        will_return_maybe(__wrap__pqos_get_dev, data->dev);

        /* cluster 0 cores use RMIDs 0-3 */
        will_return_count(hw_mon_assoc_read, PQOS_RETVAL_OK, 4);

        /* channel 0x201: NUMA 1, no online core, holds RMID 4 */
        expect_value(__wrap_iordt_get_numa, channel_id, 0x201);
        will_return(__wrap_iordt_get_numa, PQOS_RETVAL_OK);
        will_return(__wrap_iordt_get_numa, 1);
        expect_value(__wrap_iordt_mon_assoc_read, channel_id, 0x201);
        will_return(__wrap_iordt_mon_assoc_read, PQOS_RETVAL_OK);
        will_return(__wrap_iordt_mon_assoc_read, 4);

        /* channel 0x203: NUMA 0, socket 0, holds RMID 5 */
        expect_value(__wrap_iordt_get_numa, channel_id, 0x203);
        will_return(__wrap_iordt_get_numa, PQOS_RETVAL_OK);
        will_return(__wrap_iordt_get_numa, 0);
        expect_value(__wrap_iordt_mon_assoc_read, channel_id, 0x203);
        will_return(__wrap_iordt_mon_assoc_read, PQOS_RETVAL_OK);
        will_return(__wrap_iordt_mon_assoc_read, 5);

        ctx.lcore = 1;
        ctx.cluster = 0;

        ret = hw_mon_assoc_unused(&ctx, PQOS_MON_EVENT_TMEM_BW, 1, UINT32_MAX,
                                  &opt);
        assert_int_equal(ret, PQOS_RETVAL_OK);
        assert_int_equal(ctx.rmid, 6);
}

/* the first case again, after a channel case: it passes only where that case
 * put I/O RDT and the cores' nodes back, since with I/O RDT on the walk would
 * reach the channel mocks, which have nothing queued for it
 */
static void
test_hw_alloc_assoc_unused_after_a_channel_case(void **state)
{
        test_hw_alloc_assoc_unused(state);
}

int
main(void)
{
        int result = 0;

        const struct CMUnitTest tests[] = {
            cmocka_unit_test(test_hw_alloc_assoc_unused),
            cmocka_unit_test(test_hw_alloc_assoc_unused_invalid_cluster),
            cmocka_unit_test(test_hw_alloc_assoc_unused_range),
            cmocka_unit_test(test_hw_alloc_assoc_unused_not_found),
            cmocka_unit_test_teardown(
                test_hw_alloc_assoc_unused_channel_offline,
                teardown_channel_fixture),
            cmocka_unit_test(test_hw_alloc_assoc_unused_after_a_channel_case),
        };

        result += cmocka_run_group_tests(tests, wrap_init_mon, wrap_fini_mon);

        return result;
}
