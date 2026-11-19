/*
 * BSD LICENSE
 *
 * Copyright(c) 2026 Intel Corporation. All rights reserved.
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

/**
 * The keys of the configuration file that mirror the long options.
 *
 * A key is meant to do what its option does, so each case runs the utility
 * twice, once with the option on the command line and once with the key in a
 * file, and compares what the two printed and how they ended. The selections
 * are held in variables that a command line only ever adds to, so each run
 * is made in a child of its own.
 *
 * No run opens the library: it ends before it, in a refusal the command line
 * checks make, in the resolution of the interface or in a print mode, or it
 * reaches pqos_init(), which is wrapped here and refuses (and is counted, so
 * that a case can say that a run did or did not get that far). None of them
 * depends on the platform it runs on.
 */

#include "common.h"

/* main.c and monitor.c are included, not linked, so that what the keys set can
 * be read where it is held: the selections are private to them, and the
 * output of a run that ends before the library is opened shows few of them
 */
#include "test_config_keys.h"

#define main appmain
#include "main.c"
#undef main
#include "alloc.c"
#include "monitor.c"
/* main.c has a flag of this name; dump.c's selections are read under another */
#define sel_dump dump_selection
#include "dump.c"
#undef sel_dump
#include "cap.c"
#include "dump_rmids.c"
#include "output.h"

#include <getopt.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
/* clang-format off */
#include <cmocka.h>
/* clang-format on */

/** the most arguments a run is given, the terminating NULL included */
#define MAX_ARGS 12

/** what a run printed is kept up to this many bytes */
#define TEXT_SIZE 32768

/** what a run left selected, as the parsers hold it */
struct selected {
        int disable_ipc;
        int disable_llc_miss;
        int llc_format;
        int monitor_type;
        int mon_reset;
        int iordt;
        int snc;
        int enum_hybrid;
        int profile_list;
        int dump_mode;
        int dump_rmid_regs;
        int mon_interval;
        int output_file_len;
        int verbose_mode;
        int init_called; /**< the run reached the wrapped pqos_init() */
        int init_iface;  /**< and the interface it asked for */
        int print_io_dev;
        int print_io_devs;
        unsigned pci_count;
        uint16_t pci_segment[2];
        uint16_t pci_bdf[2];
        int mon_regions;
        int mon_region_num[PQOS_MAX_MEM_REGIONS];
        unsigned mon_groups;
        int grp_type;
        int grp_events;
        unsigned grp_num_res;
        unsigned grp_res[4];
        struct sel_alloc_mem_regions_info alloc_regions;
        struct sel_alloc_domain_ids_info alloc_domains;
        struct sel_dump_info dump_info;
        struct sel_dump_rmids_info dump_rmids;
};

/** how often the run asked the library to initialize, counted by the wrap */
static int init_calls;
static int init_iface;

/**
 * The library is not opened by a run of this test: a run that gets as far as
 * it, as one that lost the narrowing of its interface would, is told so and
 * not given a platform to change. The run is recorded as having reached it
 */
int
__wrap_pqos_init(const struct pqos_config *config)
{
        init_calls++;
        init_iface = (int)config->interface;
        return PQOS_RETVAL_ERROR;
}

int
__wrap_pqos_fini(void)
{
        return PQOS_RETVAL_OK;
}

/** the outcome of one run of the utility */
struct outcome {
        int returned;    /**< what the utility returned */
        int exited;      /**< non-zero if it called exit() */
        int exit_status; /**< the status exit() was called with */
        struct selected sel;
        char text[TEXT_SIZE];
};

/** exit status of a child whose capture did not fit, or could not be sent */
#define CHILD_CAPTURE_LOST 3

/**
 * Four processors, hybrid, for the enumeration to describe. The cores are
 * numbered 0 to 3, so that a list that is read as another list prints other
 * processors
 */
int
__wrap_pqos_hybrid_discover(struct pqos_hybrid_capabilities **cap)
{
        const size_t size = sizeof(struct pqos_hybrid_capabilities) +
                            4 * sizeof(struct pqos_hybrid_core_capability);
        struct pqos_hybrid_capabilities *hybrid = calloc(1, size);
        unsigned i;

        if (hybrid == NULL)
                return PQOS_RETVAL_ERROR;
        hybrid->mem_size = (unsigned)size;
        hybrid->status = PQOS_HYBRID_STATUS_YES;
        hybrid->num_cores = 4;
        for (i = 0; i < 4; i++) {
                hybrid->cores[i].mem_size = sizeof(hybrid->cores[i]);
                hybrid->cores[i].lcore = i;
                hybrid->cores[i].socket = 0;
        }
        *cap = hybrid;
        return PQOS_RETVAL_OK;
}

void
__wrap_pqos_hybrid_free(struct pqos_hybrid_capabilities *cap)
{
        free(cap);
}

/**
 * @brief Runs the utility in a child and reads what it did
 *
 * @param [out] out the outcome
 * @param [in] args the arguments after the utility name, NULL terminated
 */
static void
run_isolated(struct outcome *out, const char *const *args)
{
        int fds[2];
        pid_t child;
        size_t got = 0;

        int status = 0;

        assert_int_equal(pipe(fds), 0);

        /* anything buffered would be written twice, once by each process */
        fflush(stdout);
        fflush(stderr);
        child = fork();
        if (child < 0) {
                close(fds[0]);
                close(fds[1]);
                fail_msg("fork() failed");
        }

        if (child == 0) {
                struct outcome res;
                char *argv[MAX_ARGS + 1] = {NULL};
                int argc = 1;
                int ret = EXIT_SUCCESS;
                unsigned i;

                close(fds[0]);
                /* cmocka's handlers of the crashes would jump into a runner
                 * copy of this child, which would run the rest of the suite;
                 * a crash or a loop ends the child, and the parent says so
                 */
                signal(SIGSEGV, SIG_DFL);
                signal(SIGBUS, SIG_DFL);
                signal(SIGFPE, SIG_DFL);
                signal(SIGILL, SIG_DFL);
                signal(SIGSYS, SIG_DFL);
                signal(SIGABRT, SIG_DFL);
                alarm(30);
                memset(&res, 0, sizeof(res));

                /* strdup() because getopt_long() and the parsers write to
                 * argv
                 */
                argv[0] = strdup("pqos");
                while (args[argc - 1] != NULL && argc < MAX_ARGS) {
                        argv[argc] = strdup(args[argc - 1]);
                        argc++;
                }

                optind = 1;
                opterr = 0;
                run_function(appmain, ret, argc, argv);

                res.returned = ret;
                res.exited = output_exit_was_called();
                res.exit_status = output_get_exit_status();
                res.sel.disable_ipc = sel_disable_ipc;
                res.sel.disable_llc_miss = sel_disable_llc_miss;
                res.sel.llc_format = (int)sel_llc_format;
                res.sel.monitor_type = sel_monitor_type;
                res.sel.mon_reset = sel_mon_reset;
                res.sel.iordt = (int)sel_mon_config.l3_iordt;
                res.sel.snc = (int)sel_mon_config.snc;
                res.sel.enum_hybrid = sel_enum_hybrid_cores;
                res.sel.profile_list = sel_profile_list;
                res.sel.dump_mode = sel_dump;
                res.sel.dump_rmid_regs = sel_dump_rmid_regs;
                res.sel.mon_interval = sel_mon_interval;
                res.sel.output_file_len =
                    sel_output_file != NULL ? (int)strlen(sel_output_file) : -1;
                res.sel.verbose_mode = sel_verbose_mode;
                res.sel.init_called = init_calls;
                res.sel.init_iface = init_iface;
                res.sel.print_io_dev = sel_print_io_dev;
                res.sel.print_io_devs = sel_print_io_devs;
                res.sel.pci_count = sel_pci_dev_count;
                for (i = 0; i < 2 && i < sel_pci_dev_count; i++) {
                        res.sel.pci_segment[i] = sel_pci_dev[i].segment;
                        res.sel.pci_bdf[i] = sel_pci_dev[i].bdf;
                }
                res.sel.mon_regions = sel_mon_mem_region.num_mem_regions;
                memcpy(res.sel.mon_region_num, sel_mon_mem_region.region_num,
                       sizeof(res.sel.mon_region_num));
                res.sel.mon_groups = sel_monitor_num;
                if (sel_monitor_num > 0) {
                        res.sel.grp_type = (int)sel_monitor_group[0].type;
                        res.sel.grp_events = (int)sel_monitor_group[0].events;
                        res.sel.grp_num_res = sel_monitor_group[0].num_res;
                        for (i = 0; i < 4 && i < sel_monitor_group[0].num_res;
                             i++)
                                res.sel.grp_res[i] =
                                    sel_monitor_group[0].sockets[i];
                }
                memcpy(&res.sel.alloc_regions, &sel_alloc_mem_regions,
                       sizeof(res.sel.alloc_regions));
                memcpy(&res.sel.alloc_domains, &sel_alloc_domain_id,
                       sizeof(res.sel.alloc_domains));
                memcpy(&res.sel.dump_info, &dump_selection,
                       sizeof(res.sel.dump_info));
                memcpy(&res.sel.dump_rmids, &sel_dump_rmids,
                       sizeof(res.sel.dump_rmids));
                /* a capture that does not fit is not compared as if it did */
                if (strlen(output_get()) >= sizeof(res.text))
                        _exit(CHILD_CAPTURE_LOST);
                snprintf(res.text, sizeof(res.text), "%s", output_get());
                if (write(fds[1], &res, sizeof(res)) != (ssize_t)sizeof(res))
                        _exit(CHILD_CAPTURE_LOST);
                _exit(0);
        }

        close(fds[1]);
        while (got < sizeof(*out)) {
                const ssize_t n =
                    read(fds[0], (char *)out + got, sizeof(*out) - got);

                if (n <= 0)
                        break;
                got += (size_t)n;
        }
        close(fds[0]);
        assert_int_equal(waitpid(child, &status, 0), child);
        assert_true(WIFEXITED(status));
        assert_int_equal(WEXITSTATUS(status), 0);
        assert_int_equal(got, sizeof(*out));
}

/** the file the case is using, removed when the case is done */
static char cfg_path[64];

/**
 * @brief Writes a configuration file
 *
 * @param [in] text its contents
 */
static void
cfg_write(const char *text)
{
        const int fd = mkstemp(cfg_path);
        ssize_t n;

        assert_true(fd >= 0);
        n = write(fd, text, strlen(text));
        close(fd);
        assert_int_equal(n, (ssize_t)strlen(text));
}

static int
setup_cfg(void **state)
{
        UNUSED_ARG(state);
        snprintf(cfg_path, sizeof(cfg_path), "/tmp/pqos_cfgkeys_XXXXXX");
        return 0;
}

static int
teardown_cfg(void **state)
{
        UNUSED_ARG(state);
        unlink(cfg_path);
        return 0;
}

/**
 * @brief Asserts that two runs ended the same way and printed the same
 *
 * @param [in] what what was run, for the report
 * @param [in] cli the run with the option on the command line
 * @param [in] cfg the run with the key in the file
 */
static void
assert_same_outcome(const char *what,
                    const struct outcome *cli,
                    const struct outcome *cfg)
{
        if (cli->returned != cfg->returned || cli->exited != cfg->exited ||
            cli->exit_status != cfg->exit_status ||
            memcmp(&cli->sel, &cfg->sel, sizeof(cli->sel)) != 0 ||
            strcmp(cli->text, cfg->text) != 0)
                print_error("%s differs:\n--- command line (%d, exit %d/%d)\n%s"
                            "--- file (%d, exit %d/%d)\n%s",
                            what, cli->returned, cli->exited, cli->exit_status,
                            cli->text, cfg->returned, cfg->exited,
                            cfg->exit_status, cfg->text);

        assert_int_equal(cli->returned, cfg->returned);
        assert_int_equal(cli->exited, cfg->exited);
        assert_int_equal(cli->exit_status, cfg->exit_status);
        assert_memory_equal(&cli->sel, &cfg->sel, sizeof(cli->sel));
        assert_string_equal(cli->text, cfg->text);
}

/**
 * Compares an option on the command line with its key in a file
 *
 * @param [in] what the option, for the report
 * @param [in] fixed what both runs are given besides, NULL terminated
 * @param [in] option the option as written on the command line
 * @param [in] key the line of the file that stands for it
 * @param [out] cli the outcome with the option on the command line
 * @param [out] cfg the outcome with the key in the file
 */
static void
compare(const char *what,
        const char *const *fixed,
        const char *option,
        const char *key,
        struct outcome *cli,
        struct outcome *cfg)
{
        const char *args[MAX_ARGS] = {NULL};
        unsigned n;

        for (n = 0; fixed[n] != NULL; n++)
                args[n] = fixed[n];
        args[n] = option;
        run_isolated(cli, args);

        args[n] = "-f";
        args[n + 1] = cfg_path;
        cfg_write(key);
        run_isolated(cfg, args);
        unlink(cfg_path);
        snprintf(cfg_path, sizeof(cfg_path), "/tmp/pqos_cfgkeys_XXXXXX");

        assert_same_outcome(what, cli, cfg);
}

/* ======== an option that needs an interface the run cannot have ======== */

/**
 * Every option that only some interfaces provide, in the form the command line
 * has it, and as a key. Both reach the interface it needs through one
 * function, and the run is told to use the OS interface, which none of them
 * has, so the report names the option that narrowed it and is the same for
 * the two ways of giving it.
 */
static const struct {
        const char *option;
        const char *key;
        const char *name; /**< as the report names it */
} iface_options[] = {
    {"--mon-mem-regions=0", "mon-mem-regions: 0", "--mon-mem-regions"},
    {"--print-mem-regions", "print-mem-regions:", "--print-mem-regions"},
    {"--print-topology", "print-topology:", "--print-topology"},
    {"--alloc-mem-regions=0", "alloc-mem-regions: 0", "--alloc-mem-regions"},
    {"--alloc-opt-bw", "alloc-opt-bw:", "--alloc-opt-bw"},
    {"--alloc-min-bw", "alloc-min-bw:", "--alloc-min-bw"},
    {"--alloc-max-bw", "alloc-max-bw:", "--alloc-max-bw"},
    {"--alloc-domain-id=0", "alloc-domain-id: 0", "--alloc-domain-id"},
    {"--print-dump-info", "print-dump-info:", "--print-dump-info"},
    {"--dump", "dump:", "--dump"},
    {"--socket=0", "socket: 0", "--socket"},
    {"--dump-domain-id=0", "dump-domain-id: 0", "--dump-domain-id"},
    {"--space=cmrc", "space: cmrc", "--space"},
    {"--width=8", "width: 8", "--width"},
    {"--binary", "binary:", "--binary"},
    {"--le", "le:", "--le"},
    {"--offset=0", "offset: 0", "--offset"},
    {"--length=1", "length: 1", "--length"},
    {"--dump-rmid-regs", "dump-rmid-regs:", "--dump-rmid-regs"},
    {"--dump-rmids=0", "dump-rmids: 0", "--dump-rmids"},
    {"--dump-rmid-domain-ids=0", "dump-rmid-domain-ids: 0",
     "--dump-rmid-domain-ids"},
    {"--dump-rmid-mem-regions=0", "dump-rmid-mem-regions: 0",
     "--dump-rmid-mem-regions"},
    {"--dump-rmid-type=l3", "dump-rmid-type: l3", "--dump-rmid-type"},
    {"--dump-rmid-binary", "dump-rmid-binary:", "--dump-rmid-binary"},
    {"--dump-rmid-upscaling", "dump-rmid-upscaling:", "--dump-rmid-upscaling"},
    {"--print-io-devs", "print-io-devs:", "--print-io-devs"},
    {"--print-io-dev=0000:90:00.0", "print-io-dev: 0000:90:00.0",
     "--print-io-dev"},
    {"--mon-uncore=cr_en:0", "mon-uncore: cr_en:0", "--mon-uncore"}};

/* The interface is chosen with --iface=mmio and the events asked for are the
 * OS interface's, or the other way round for the rest: either way no
 * interface can have the option, and the report names it
 */
static void
test_key_narrows_the_interface_like_the_option(void **state)
{
        static const char *const os[] = {"--iface=os", NULL};
        static const char *const mmio[] = {"--iface=mmio", NULL};
        unsigned i;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(iface_options); i++) {
                const int events =
                    strstr(iface_options[i].option, "cr_en") != NULL;
                struct outcome cli, cfg;

                compare(iface_options[i].name, events ? mmio : os,
                        iface_options[i].option, iface_options[i].key, &cli,
                        &cfg);

                assert_int_equal(cfg.exit_status, EXIT_FAILURE);
                assert_int_equal(cfg.sel.init_called, 0);
                assert_true(strstr(cfg.text, iface_options[i].name) != NULL);
        }
}

/* ======== a print option and an allocation ======== */

/* A print option is carried out before an allocation could be, so a command
 * line with both is refused and the report names the print option. That it
 * does, for a key, is what shows the key selected the same thing the option
 * does
 */
static void
test_print_key_is_selected_like_the_option(void **state)
{
        static const char *const fixed[] = {"--iface=mmio", "-e", "llc:1=0xf",
                                            NULL};
        static const struct {
                const char *option;
                const char *key;
                const char *name;
        } prints[] = {
            {"--profile-list", "profile-list:", "-H/--profile-list"},
            {"--print-mem-regions",
             "print-mem-regions:", "--print-mem-regions"},
            {"--print-topology", "print-topology:", "--print-topology"},
            {"--print-dump-info", "print-dump-info:", "--print-dump-info"},
            {"--dump", "dump:", "--dump"},
            {"--dump-rmid-regs", "dump-rmid-regs:", "--dump-rmid-regs"},
            {"--print-io-devs", "print-io-devs:", "--print-io-devs"},
            {"--print-io-dev=0000:90:00.0", "print-io-dev: 0000:90:00.0",
             "--print-io-dev"},
            {"--enum-hybrid-cores=0", "enum-hybrid-cores: 0",
             "--enum-hybrid-cores"},
            {"--enum-hybrid-cores",
             "enum-hybrid-cores:", "--enum-hybrid-cores"}};
        unsigned i;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(prints); i++) {
                struct outcome cli, cfg;
                char needle[96];

                compare(prints[i].name, fixed, prints[i].option, prints[i].key,
                        &cli, &cfg);
                /* the name followed by what the report says of it, so that
                 * --print-io-devs is not taken for --print-io-dev
                 */
                snprintf(needle, sizeof(needle), "%s prints and exits",
                         prints[i].name);
                if (strstr(cfg.text, needle) == NULL)
                        print_error("no \"%s\" in:\n%s", needle, cfg.text);
                assert_true(strstr(cfg.text, needle) != NULL);
        }
}

/* The enumeration of the asymmetric capabilities is refused with a reset, which
 * is a check of its own and takes the key through the other path, and the reset
 * is a key as well
 */
static void
test_mon_reset_key_with_the_enumeration(void **state)
{
        static const char *const fixed[] = {"--iface=os", "--enum-hybrid-cores",
                                            NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare("--mon-reset", fixed, "--mon-reset", "mon-reset:", &cli, &cfg);
        assert_int_equal(cfg.returned, EXIT_FAILURE);
        assert_true(strstr(cfg.text, "-r/--mon-reset") != NULL);
}

/* ======== the enumeration itself ======== */

/* A list of processors given in a file is the list given on the command line,
 * and a key with no list is the option with none. The discovery is stood in for
 * by four processors, so that the lists tell: a list read as another one, or
 * dropped, prints other processors
 */
static void
test_enum_hybrid_cores_key_prints_like_the_option(void **state)
{
        static const char *const fixed[] = {NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare("--enum-hybrid-cores", fixed, "--enum-hybrid-cores",
                "enum-hybrid-cores:", &cli, &cfg);
        assert_int_equal(cfg.returned, EXIT_SUCCESS);
        assert_true(strstr(cfg.text, "Logical Core 3") != NULL);

        compare("--enum-hybrid-cores=1-2", fixed, "--enum-hybrid-cores=1-2",
                "ENUM-hybrid-cores:   1-2  ", &cli, &cfg);
        assert_int_equal(cfg.returned, EXIT_SUCCESS);
        assert_true(strstr(cfg.text, "Logical Core 1") != NULL);
        assert_true(strstr(cfg.text, "Logical Core 2") != NULL);
        assert_true(strstr(cfg.text, "Logical Core 0") == NULL);
        assert_true(strstr(cfg.text, "Logical Core 3") == NULL);

        /* the list may also be the next word on the command line, which the
         * option takes for itself, and it selects as the key does
         */
        {
                static const char *const word[] = {"--enum-hybrid-cores", "1-2",
                                                   NULL};
                struct outcome next;

                run_isolated(&next, word);
                assert_same_outcome("--enum-hybrid-cores 1-2", &next, &cfg);
                assert_true(strstr(next.text, "Logical Core 1") != NULL);
                assert_true(strstr(next.text, "Logical Core 0") == NULL);
                assert_true(strstr(next.text, "Logical Core 3") == NULL);
        }

        /* a list that is malformed is refused whatever the processor is */
        compare("--enum-hybrid-cores=zz", fixed, "--enum-hybrid-cores=zz",
                "enum-hybrid-cores: zz", &cli, &cfg);
        assert_int_equal(cfg.returned, EXIT_FAILURE);
        assert_true(strstr(cfg.text, "Invalid logical processor list: zz") !=
                    NULL);
}

/* ======== the monitoring switches ======== */

/* Each key leaves selected what its option does. The profile list ends the run
 * before the library is opened, so what the parsers hold is read after it, and
 * the setting each pair is to make is named: a key bound to another handler
 * gives a run that ends alike and selects something else
 */
static void
test_monitoring_keys_select_what_the_options_do(void **state)
{
        static const char *const fixed[] = {"--iface=os", "-H", NULL};
        static const struct {
                const char *option;
                const char *key;
                size_t offset; /**< the field of struct selected it sets */
                int value;     /**< and what it is set to */
        } keys[] = {{"--percent-llc", "percent-llc:",
                     offsetof(struct selected, llc_format), LLC_FORMAT_PERCENT},
                    {"--disable-mon-ipc", "disable-mon-ipc:",
                     offsetof(struct selected, disable_ipc), 1},
                    {"--disable-mon-llc_miss", "disable-mon-llc_miss:",
                     offsetof(struct selected, disable_llc_miss), 1},
                    {"--mon-uncore",
                     "mon-uncore:", offsetof(struct selected, monitor_type),
                     MON_GROUP_TYPE_UNCORE},
                    {"--mon-reset",
                     "mon-reset:", offsetof(struct selected, mon_reset), 1},
                    {"--mon-reset=snc-local", "mon-reset: snc-local",
                     offsetof(struct selected, snc), PQOS_REQUIRE_SNC_LOCAL},
                    {"--mon-reset=snc-total", "mon-reset: snc-total",
                     offsetof(struct selected, snc), PQOS_REQUIRE_SNC_TOTAL},
                    {"--mon-reset=l3iordt-off", "mon-reset: l3iordt-off",
                     offsetof(struct selected, iordt), PQOS_REQUIRE_IORDT_OFF}};
        struct outcome base;
        unsigned i;
        const char *none[] = {"--iface=os", "-H", NULL};

        UNUSED_ARG(state);

        run_isolated(&base, none);

        for (i = 0; i < DIM(keys); i++) {
                struct outcome cli, cfg;
                int got, was;

                compare(keys[i].option, fixed, keys[i].option, keys[i].key,
                        &cli, &cfg);
                got = *(const int *)((const char *)&cfg.sel + keys[i].offset);
                was = *(const int *)((const char *)&base.sel + keys[i].offset);

                assert_int_equal(got, keys[i].value);
                assert_int_not_equal(was, keys[i].value);
        }
}

/* ======== values that are refused ======== */

/* A value the handler refuses is refused the same way in a file, with the same
 * report of the text it was given
 */
static void
test_bad_value_is_refused_like_the_option(void **state)
{
        static const char *const fixed[] = {"--iface=mmio", NULL};
        static const struct {
                const char *option;
                const char *key;
        } bad[] = {{"--alloc-mem-regions=x", "alloc-mem-regions: x"},
                   {"--alloc-domain-id=x", "alloc-domain-id: x"},
                   {"--space=nope", "space: nope"},
                   {"--width=7", "width: 7"},
                   {"--dump-rmid-type=zz", "dump-rmid-type: zz"}};
        unsigned i;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(bad); i++) {
                struct outcome cli, cfg;

                compare(bad[i].option, fixed, bad[i].option, bad[i].key, &cli,
                        &cfg);
                assert_int_equal(cfg.exit_status, EXIT_FAILURE);
        }
}

/* A switch has no value, as on the command line, where getopt refuses one:
 * every switch key that was added refuses one, and the older ones, which never
 * did, go on ignoring it
 */
static void
test_switch_key_with_a_value_is_refused(void **state)
{
        static const char *const switches[] = {"percent-llc",
                                               "disable-mon-ipc",
                                               "disable-mon-llc_miss",
                                               "profile-list",
                                               "print-mem-regions",
                                               "print-topology",
                                               "print-io-devs",
                                               "print-dump-info",
                                               "alloc-opt-bw",
                                               "alloc-min-bw",
                                               "alloc-max-bw",
                                               "dump",
                                               "binary",
                                               "le",
                                               "dump-rmid-regs",
                                               "dump-rmid-binary",
                                               "dump-rmid-upscaling"};
        const char *args[] = {"--iface=mmio", "-f", NULL, NULL};
        struct outcome res;
        char line[64];
        unsigned i;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(switches); i++) {
                snprintf(line, sizeof(line), "%s: 5\n", switches[i]);
                cfg_write(line);
                args[2] = cfg_path;
                run_isolated(&res, args);
                unlink(cfg_path);
                snprintf(cfg_path, sizeof(cfg_path),
                         "/tmp/pqos_cfgkeys_XXXXXX");

                if (res.exit_status != EXIT_FAILURE ||
                    strstr(res.text, "The key takes no value") == NULL)
                        print_error("%s took a value: %s", switches[i],
                                    res.text);
                assert_int_equal(res.exit_status, EXIT_FAILURE);
                assert_true(strstr(res.text, "The key takes no value") != NULL);
        }

        /* the older switch ignores it */
        cfg_write("verbose-mode: x\n");
        args[2] = cfg_path;
        run_isolated(&res, args);
        assert_null(strstr(res.text, "The key takes no value"));
        assert_int_equal(res.sel.verbose_mode, 1);
}

/* The line that is longer than the reader's buffer is refused only where it is
 * a command nobody wrote: a CR, blanks or a comment that goes on are not
 */
static void
test_a_long_line_is_refused_only_where_it_is_a_command(void **state)
{
        static const struct {
                const char *what;
                int key_hidden; /* the key past the comment is not run */
        } lines[] = {{"crlf", 0}, {"blanks", 0}, {"banner", 0},
                     {"nul", 1},  {"nulat", 1},  {"indent", 0}};
        const char *args[] = {"--iface=os", "-H", "-f", NULL, NULL};
        struct outcome res;
        char text[700];
        unsigned i, n;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(lines); i++) {
                memset(text, 0, sizeof(text));
                n = 0;
                if (!strcmp(lines[i].what, "crlf")) {
                        /* a key line of exactly 254 characters, then CR LF */
                        n = (unsigned)sprintf(text, "monitor-file: ");
                        while (n < 254)
                                text[n++] = 'a';
                        text[n++] = '\r';
                        text[n++] = '\n';
                } else if (!strcmp(lines[i].what, "blanks")) {
                        n = (unsigned)sprintf(text, "verbose-mode:");
                        while (n < 300)
                                text[n++] = ' ';
                        text[n++] = '\n';
                } else if (!strcmp(lines[i].what, "indent")) {
                        /* a comment that starts past the 254 characters */
                        while (n < 254)
                                text[n++] = ' ';
                        n += (unsigned)sprintf(text + n, "# a comment\n");
                } else if (!strcmp(lines[i].what, "banner")) {
                        while (n < 300)
                                text[n++] = '#';
                        text[n++] = '\n';
                } else {
                        /* a comment, a NUL, blanks, and then a key: the NUL
                         * second, or the last of the 254 characters the
                         * reader takes
                         */
                        text[n++] = '#';
                        if (!strcmp(lines[i].what, "nul")) {
                                text[n++] = '\0';
                                while (n < 254)
                                        text[n++] = ' ';
                        } else {
                                while (n < 253)
                                        text[n++] = ' ';
                                text[n++] = '\0';
                        }
                        n += (unsigned)sprintf(text + n, "mon-reset:\n");
                }
                {
                        const int fd = mkstemp(cfg_path);
                        ssize_t written;

                        assert_true(fd >= 0);
                        written = write(fd, text, n);
                        close(fd);
                        assert_int_equal(written, (ssize_t)n);
                }
                args[3] = cfg_path;
                run_isolated(&res, args);
                unlink(cfg_path);
                snprintf(cfg_path, sizeof(cfg_path),
                         "/tmp/pqos_cfgkeys_XXXXXX");

                /* none of them is refused: no exit was taken, and the run went
                 * on to the profile list
                 */
                if (res.exited)
                        print_error("%s: %s", lines[i].what, res.text);
                assert_int_equal(res.exited, 0);
                assert_null(strstr(res.text, "longer than"));
                if (lines[i].key_hidden) {
                        /* a comment that goes on is let be, and what follows
                         * it on the line is not run
                         */
                        assert_int_equal(res.sel.mon_reset, 0);
                } else if (!strcmp(lines[i].what, "blanks")) {
                        assert_int_equal(res.sel.verbose_mode, 1);
                } else if (!strcmp(lines[i].what, "crlf")) {
                        /* the 254 characters, less "monitor-file: " */
                        assert_int_equal(res.sel.output_file_len, 254 - 14);
                }
        }
}

static void compare_compatible(const char *what,
                               const char *const *fixed,
                               const char *option,
                               const char *key,
                               struct outcome *cli,
                               struct outcome *cfg);

/* A file that cannot be read is not read as far as it went: a directory opens
 * and fails at the first read
 */
static void
test_a_file_that_cannot_be_read_is_refused(void **state)
{
        const char *args[] = {"--iface=os", "-H", "-f", "/tmp", NULL};
        struct outcome res;

        UNUSED_ARG(state);

        run_isolated(&res, args);

        assert_int_equal(res.exit_status, EXIT_FAILURE);
        assert_non_null(strstr(res.text, "cannot read the configuration"));
}

/* The hardware interfaces a key names are both of them: the I/O RDT print
 * keys are taken on MSR as on MMIO, and the MMIO-only keys are not taken on
 * MSR
 */
static void
test_the_msr_interface_is_covered(void **state)
{
        static const char *const fixed[] = {"--iface=msr", NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare_compatible("--print-io-devs", fixed, "--print-io-devs",
                           "print-io-devs:", &cli, &cfg);
        assert_int_equal(cfg.sel.print_io_devs, 1);
        compare_compatible("--print-io-dev", fixed,
                           "--print-io-dev=0000:3a:02.0",
                           "print-io-dev: 0000:3a:02.0", &cli, &cfg);
        assert_int_equal(cfg.sel.print_io_dev, 1);

        compare("--print-topology", fixed, "--print-topology",
                "print-topology:", &cli, &cfg);
        assert_int_equal(cfg.exit_status, EXIT_FAILURE);
        assert_non_null(strstr(cfg.text, "option '--print-topology'"));
        compare("--dump", fixed, "--dump", "dump:", &cli, &cfg);
        assert_non_null(strstr(cfg.text, "option '--dump'"));
}

/* ======== options that have no key ======== */

/* The options that describe the utility instead of configuring it are refused
 * with their reason, and a name that is no option is still unrecognized
 */
static void
test_refused_keys_say_why(void **state)
{
        static const struct {
                const char *line;
                const char *text;
        } refused[] = {{"help:\n", "-h/--help describes the utility"},
                       {"version:\n", "--version describes the utility"},
                       {"config-file: other.cfg\n", "cannot name another one"},
                       {"no-such-key:\n", "Unrecognized configuration file"}};
        unsigned i;

        UNUSED_ARG(state);

        for (i = 0; i < DIM(refused); i++) {
                const char *args[] = {"-f", NULL, NULL};
                struct outcome res;

                cfg_write(refused[i].line);
                args[1] = cfg_path;
                run_isolated(&res, args);
                unlink(cfg_path);
                snprintf(cfg_path, sizeof(cfg_path),
                         "/tmp/pqos_cfgkeys_XXXXXX");

                assert_int_equal(res.exit_status, EXIT_FAILURE);
                assert_true(strstr(res.text, refused[i].text) != NULL);
        }
}

/* The keys the file had are as they were */
static void
test_existing_keys_are_unchanged(void **state)
{
        static const char *const fixed[] = {"--iface=os", "-H", NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare("--mon-interval", fixed, "--mon-interval=20",
                "monitor-interval: 20", &cli, &cfg);
        assert_int_equal(cfg.sel.mon_interval, 20);

        compare("--verbose", fixed, "-v", "verbose-mode:", &cli, &cfg);
        assert_int_equal(cfg.sel.verbose_mode, 1);
}

/* ======== the MMIO keys select what their options do ======== */

/* The interface narrowing is compared above, which says the key reached the
 * option's handler and nothing of what it selected. Here the interface is the
 * one the options need, and what each pair left selected is read where the
 * handlers keep it: a switch bound to another, a list read as another, or a
 * value dropped, leaves another selection. The run ends in a refusal or in the
 * library, which is stood in for and not opened
 */
/* compare(), for a run on the interface the option needs: the run has to get
 * through the resolution of the interface, which a handler that allows another
 * interface only does not, and it fails alike for both of the pair
 */
static void
compare_compatible(const char *what,
                   const char *const *fixed,
                   const char *option,
                   const char *key,
                   struct outcome *cli,
                   struct outcome *cfg)
{
        compare(what, fixed, option, key, cli, cfg);
        assert_null(strstr(cfg->text, "is not compatible with option"));
        assert_null(strstr(cfg->text, "requires interface"));
}

static void
test_mmio_keys_select_what_the_options_do(void **state)
{
        static const char *const fixed[] = {"--iface=mmio", NULL};
        struct outcome base, cli, cfg;
        const char *none[] = {"--iface=mmio", NULL};

        UNUSED_ARG(state);

        run_isolated(&base, none);

        /* the three bandwidth switches, one at a time */
        compare_compatible("--alloc-min-bw", fixed, "--alloc-min-bw",
                           "alloc-min-bw:", &cli, &cfg);
        assert_int_equal(cfg.sel.alloc_regions.min_bw_limit_flag, 1);
        assert_int_equal(cfg.sel.alloc_regions.max_bw_limit_flag, 0);
        assert_int_equal(cfg.sel.alloc_regions.opt_bw_limit_flag, 0);
        compare_compatible("--alloc-max-bw", fixed, "--alloc-max-bw",
                           "alloc-max-bw:", &cli, &cfg);
        assert_int_equal(cfg.sel.alloc_regions.max_bw_limit_flag, 1);
        assert_int_equal(cfg.sel.alloc_regions.min_bw_limit_flag, 0);
        compare_compatible("--alloc-opt-bw", fixed, "--alloc-opt-bw",
                           "alloc-opt-bw:", &cli, &cfg);
        assert_int_equal(cfg.sel.alloc_regions.opt_bw_limit_flag, 1);
        assert_int_equal(cfg.sel.alloc_regions.min_bw_limit_flag, 0);

        /* the lists, with values that are not the defaults */
        compare_compatible("--alloc-mem-regions", fixed,
                           "--alloc-mem-regions=1-2", "alloc-mem-regions: 1-2",
                           &cli, &cfg);
        assert_int_equal(cfg.sel.alloc_regions.num_mem_regions, 2);
        assert_int_equal((int)cfg.sel.alloc_regions.region_num[0], 1);
        assert_int_equal((int)cfg.sel.alloc_regions.region_num[1], 2);
        compare_compatible("--alloc-domain-id", fixed,
                           "--alloc-domain-id=0x10,3",
                           "alloc-domain-id: 0x10,3", &cli, &cfg);
        assert_int_equal(cfg.sel.alloc_domains.num_domain_ids, 2);
        assert_int_equal((int)cfg.sel.alloc_domains.domain_ids[0], 16);
        assert_int_equal((int)cfg.sel.alloc_domains.domain_ids[1], 3);

        /* the register dump */
        compare_compatible("--dump", fixed, "--dump", "dump:", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_mode, 1);
        assert_int_equal(base.sel.dump_mode, 0);
        compare_compatible("--dump-rmid-regs", fixed, "--dump-rmid-regs",
                           "dump-rmid-regs:", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmid_regs, 1);
        compare_compatible("--socket", fixed, "--socket=1", "socket: 1", &cli,
                           &cfg);
        assert_int_equal(cfg.sel.dump_info.num_sockets, 1);
        assert_int_equal((int)cfg.sel.dump_info.sockets[0], 1);
        compare_compatible("--dump-domain-id", fixed, "--dump-domain-id=5",
                           "dump-domain-id: 5", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_info.num_domain_ids, 1);
        assert_int_equal((int)cfg.sel.dump_info.domain_ids[0], 5);
        compare_compatible("--offset", fixed, "--offset=7", "offset: 7", &cli,
                           &cfg);
        assert_int_equal((int)cfg.sel.dump_info.offset, 7);
        compare_compatible("--length", fixed, "--length=9", "length: 9", &cli,
                           &cfg);
        assert_int_equal((int)cfg.sel.dump_info.length, 9);
        compare_compatible("--space", fixed, "--space=cmrc", "space: cmrc",
                           &cli, &cfg);
        assert_int_equal(cfg.sel.dump_info.space, (int)MMIO_DUMP_SPACE_CMRC);
        compare_compatible("--width", fixed, "--width=8", "width: 8", &cli,
                           &cfg);
        assert_memory_not_equal(&cfg.sel.dump_info, &base.sel.dump_info,
                                sizeof(cfg.sel.dump_info));
        compare_compatible("--binary", fixed, "--binary", "binary:", &cli,
                           &cfg);
        assert_int_equal(cfg.sel.dump_info.bin_flag, 1);
        assert_int_equal(cfg.sel.dump_info.le_flag, 0);
        compare_compatible("--le", fixed, "--le", "le:", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_info.le_flag, 1);
        assert_int_equal(cfg.sel.dump_info.bin_flag, 0);

        /* and the RMID dump */
        compare_compatible("--dump-rmid-domain-ids", fixed,
                           "--dump-rmid-domain-ids=4,5",
                           "dump-rmid-domain-ids: 4,5", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.num_domain_ids, 2);
        compare_compatible("--dump-rmids", fixed, "--dump-rmids=2-4",
                           "dump-rmids: 2-4", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.num_rmids, 3);
        assert_int_equal((int)cfg.sel.dump_rmids.rmids[0], 2);
        compare_compatible("--dump-rmid-mem-regions", fixed,
                           "--dump-rmid-mem-regions=2",
                           "dump-rmid-mem-regions: 2", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.num_mem_regions, 1);
        assert_int_equal(cfg.sel.dump_rmids.region_num[0], 2);
        compare_compatible("--dump-rmid-type", fixed, "--dump-rmid-type=l3",
                           "dump-rmid-type: l3", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.rmid_type,
                         (int)MMIO_DUMP_RMID_TYPE_CMT);
        compare_compatible("--dump-rmid-type", fixed, "--dump-rmid-type=mbm",
                           "dump-rmid-type: mbm", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.type_selected, 1);
        compare_compatible("--dump-rmid-binary", fixed, "--dump-rmid-binary",
                           "dump-rmid-binary:", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.bin, 1);
        assert_int_equal(cfg.sel.dump_rmids.upscale, 0);
        compare_compatible("--dump-rmid-upscaling", fixed,
                           "--dump-rmid-upscaling",
                           "dump-rmid-upscaling:", &cli, &cfg);
        assert_int_equal(cfg.sel.dump_rmids.upscale, 1);
        assert_int_equal(cfg.sel.dump_rmids.bin, 0);

        /* a complete command is carried to the library, and asks for the
         * interface the options need
         */
        {
                const char *dump[] = {"--iface=mmio", "--dump", "--space=cmrc",
                                      NULL};

                compare_compatible("--dump", dump, "--dump-domain-id=5",
                                   "dump-domain-id: 5", &cli, &cfg);
                assert_int_equal(cfg.sel.init_called, 1);
                assert_int_equal(cfg.sel.init_iface, (int)PQOS_INTER_MMIO);
        }

        /* one device, not all of them, and which one */
        compare_compatible("--print-io-dev", fixed,
                           "--print-io-dev=0000:3a:02.0",
                           "print-io-dev: 0000:3a:02.0", &cli, &cfg);
        assert_int_equal(cfg.sel.print_io_dev, 1);
        assert_int_equal(cfg.sel.print_io_devs, 0);
        assert_int_equal(cfg.sel.pci_count, 1);
        assert_int_equal(cfg.sel.pci_segment[0], 0);
        assert_int_equal(cfg.sel.pci_bdf[0], 0x3a10);
        compare_compatible("--print-io-devs", fixed, "--print-io-devs",
                           "print-io-devs:", &cli, &cfg);
        assert_int_equal(cfg.sel.print_io_devs, 1);
        assert_int_equal(cfg.sel.print_io_dev, 0);

        /* the memory regions monitoring is limited to */
        compare_compatible("--mon-mem-regions", fixed, "--mon-mem-regions=1,2",
                           "mon-mem-regions: 1,2", &cli, &cfg);
        assert_int_equal(cfg.sel.mon_regions, 2);
        assert_int_equal(cfg.sel.mon_region_num[0], 1);
        assert_int_equal(cfg.sel.mon_region_num[1], 2);
}

/* The uncore events and sockets a key selects are the option's. They are read
 * from the first monitoring group, where the parser put them
 */
static void
test_mon_uncore_key_selects_what_the_option_does(void **state)
{
        static const char *const fixed[] = {"--iface=os", "-H", NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare("--mon-uncore", fixed, "--mon-uncore=all:[0,1]",
                "mon-uncore: all:[0,1]", &cli, &cfg);
        if (cfg.sel.mon_groups == 0)
                print_error("no uncore group in:\n%s", cfg.text);
        assert_true(cfg.sel.mon_groups >= 1);
        assert_int_equal(cfg.sel.grp_type, (int)MON_GROUP_TYPE_UNCORE);
        assert_int_equal(cfg.sel.grp_num_res, 2);
        assert_int_equal(cfg.sel.grp_res[0], 0);
        assert_int_equal(cfg.sel.grp_res[1], 1);
        assert_int_not_equal(cfg.sel.grp_events, 0);
}

/* An event only the OS interface has narrows the run to it: on that interface
 * the run gets through the resolution, and the event is what was asked for
 */
static void
test_os_only_uncore_event_resolves_on_the_os_interface(void **state)
{
        static const char *const fixed[] = {"--iface=os", "-H", NULL};
        struct outcome cli, cfg;

        UNUSED_ARG(state);

        compare("--mon-uncore", fixed, "--mon-uncore=cr_en:0",
                "mon-uncore: cr_en:0", &cli, &cfg);
        assert_null(strstr(cfg.text, "is not compatible with option"));
        assert_true(cfg.sel.mon_groups >= 1);
        assert_int_equal(cfg.sel.grp_type, (int)MON_GROUP_TYPE_UNCORE);
        assert_int_equal(cfg.sel.grp_events, (int)PQOS_MON_EVENT_CORE_ENERGY);
}

/* ======== the most devices a selection takes ======== */

/* A file names devices without the end the command line has, and the selection
 * stops at MAX_SEL_PCI_DEV of them: that many are taken, the next one is
 * refused, and the count runs across the lines of the file
 */
static void
test_the_device_selection_has_a_limit(void **state)
{
        static const char *const fixed[] = {"--iface=mmio", NULL};
        const char *args[] = {"--iface=mmio", "-f", NULL, NULL};
        char *text = malloc((size_t)(MAX_SEL_PCI_DEV + 1) * 28 + 1);
        struct outcome res;
        unsigned lines;

        UNUSED_ARG(state);
        UNUSED_ARG(fixed);

        assert_non_null(text);
        for (lines = MAX_SEL_PCI_DEV; lines <= MAX_SEL_PCI_DEV + 1; lines++) {
                unsigned i;
                char *at = text;

                for (i = 0; i < lines; i++)
                        at += sprintf(at, "print-io-dev: 0000:3a:02.0\n");
                cfg_write(text);
                args[2] = cfg_path;
                run_isolated(&res, args);
                unlink(cfg_path);
                snprintf(cfg_path, sizeof(cfg_path),
                         "/tmp/pqos_cfgkeys_XXXXXX");

                if (lines == MAX_SEL_PCI_DEV) {
                        assert_int_equal(res.sel.pci_count, MAX_SEL_PCI_DEV);
                        assert_null(strstr(res.text, "Too many devices"));
                } else {
                        assert_int_equal(res.exit_status, EXIT_FAILURE);
                        assert_non_null(strstr(res.text, "Too many devices"));
                }
        }
        free(text);
}

/* ======== a line longer than the reader's buffer ======== */

/* The reader takes 254 characters of a line at a time, and what followed was
 * read as another line: a list long enough to cross the limit was cut, and the
 * rest refused as a command nobody wrote. It is said as what it is
 */
static void
test_a_line_longer_than_the_reader_is_refused(void **state)
{
        char text[600] = "enum-hybrid-cores: 0";
        const char *args[] = {"-f", NULL, NULL};
        struct outcome res;
        int i;

        UNUSED_ARG(state);

        for (i = 0; i < 150; i++)
                strcat(text, ",0");
        strcat(text, "\n");
        cfg_write(text);
        args[1] = cfg_path;
        run_isolated(&res, args);

        assert_int_equal(res.exit_status, EXIT_FAILURE);
        assert_true(strstr(res.text, "longer than") != NULL);
        assert_false(strstr(res.text, "Unrecognized") != NULL);
}

int
main(void)
{
        const struct CMUnitTest tests_config_keys[] = {
            cmocka_unit_test_setup_teardown(
                test_key_narrows_the_interface_like_the_option, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_print_key_is_selected_like_the_option, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_mon_reset_key_with_the_enumeration, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_enum_hybrid_cores_key_prints_like_the_option, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_monitoring_keys_select_what_the_options_do, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_bad_value_is_refused_like_the_option, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_switch_key_with_a_value_is_refused, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(test_refused_keys_say_why,
                                            setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(test_existing_keys_are_unchanged,
                                            setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_mmio_keys_select_what_the_options_do, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_mon_uncore_key_selects_what_the_option_does, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_os_only_uncore_event_resolves_on_the_os_interface,
                setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_a_file_that_cannot_be_read_is_refused, setup_cfg,
                teardown_cfg),
            cmocka_unit_test_setup_teardown(test_the_msr_interface_is_covered,
                                            setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_a_long_line_is_refused_only_where_it_is_a_command,
                setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_the_device_selection_has_a_limit, setup_cfg, teardown_cfg),
            cmocka_unit_test_setup_teardown(
                test_a_line_longer_than_the_reader_is_refused, setup_cfg,
                teardown_cfg)};

        return cmocka_run_group_tests(tests_config_keys, NULL, NULL);
}
