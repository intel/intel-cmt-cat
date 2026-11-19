/*
 * BSD LICENSE
 *
 * Copyright(c) 2014-2026 Intel Corporation. All rights reserved.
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
 * @brief Platform QoS utility - main module
 *
 */
#include "main.h"

#include "alloc.h"
#include "cap.h"
#include "common.h"
#include "dump.h"
#include "dump_rmids.h"
#include "hybrid.h"
#include "monitor.h"
#include "pqos.h"
#include "profiles.h"
#include "utils.h"

#include <ctype.h> /**< isspace() */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h> /**< getopt_long() */
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h> /**< open() */
#include <unistd.h>

#define FILE_READ_WRITE (0600)

#define DEFAULT_TABLE_SIZE 128

#define BUF_SIZE 256

/**
 * Default configuration of allocation
 */
static struct pqos_alloc_config sel_alloc_config = {
    .l3_cdp = PQOS_REQUIRE_CDP_ANY,
    .l3_iordt = PQOS_REQUIRE_IORDT_ANY,
    .l2_cdp = PQOS_REQUIRE_CDP_ANY,
    .mba = PQOS_MBA_ANY,
    .smba = PQOS_MBA_ANY,
    .mba40 = PQOS_FEATURE_ANY};

/**
 * Default configuration of monitoring
 */
static struct pqos_mon_config sel_mon_config = {.l3_iordt =
                                                    PQOS_REQUIRE_IORDT_ANY,
                                                .snc = PQOS_REQUIRE_SNC_ANY};

/**
 * Monitoring reset
 */
static int sel_mon_reset = 0;

/**
 * Maintains pointer to selected log file name
 */
static char *sel_log_file = NULL;

/**
 * Maintains pointer to selected config file
 */
static char *sel_config_file = NULL;

/**
 * Maintains pointer to allocation profile from internal DB
 */
static char *sel_allocation_profile = NULL;

/**
 * Maintains verbose mode choice selected in config string
 */
static int sel_verbose_mode = 0;

/**
 * Reset allocation configuration
 */
static int sel_reset_alloc = 0;

/**
 * Enable showing cache allocation settings
 */
static int sel_show_allocation_config = 0;

/**
 * Enable displaying supported RDT capabilities
 */
static int sel_display = 0;

/**
 * Enable displaying supported RDT capabilities in verbose mode
 */
static int sel_display_verbose = 0;

/**
 * Selected library interface
 */
enum pqos_interface sel_interface = PQOS_INTER_AUTO;

/**
 * Selected library interface explicitly
 */
static int sel_interface_selected = 0;

/**
 * Accumulated interface constraint mask. Starts at IFACE_ANY (no constraint)
 * and is AND-narrowed as options are parsed.
 */
static unsigned iface_constraint_mask = IFACE_ANY;

/**
 * Description of the option that last narrowed @ref iface_constraint_mask
 * (used in error messages when a subsequent option creates a conflict).
 */
static const char *iface_constraint_origin = NULL;

/**
 * Interface explicitly requested by the user via --iface / -I, valid only
 * when @ref user_interface_set is non-zero. PQOS_INTER_AUTO means "auto"
 * and is treated as no explicit override.
 */
static enum pqos_interface user_interface = PQOS_INTER_AUTO;

/**
 * Set when the user supplies an explicit interface (--iface=msr|os|mmio
 * or -I). --iface=auto leaves this 0.
 */
static int user_interface_set = 0;

/**
 * Enable displaying library version
 */
static int sel_print_version = 0;

/**
 * Enable displaying the list of allocation profiles
 */
static int sel_profile_list = 0;

/**
 * Enable displaying memory regions
 */
static int sel_print_mem_regions = 0;

/**
 * Enable displaying processor topology
 */
static int sel_print_topology = 0;

/**
 * Enable displaying available MMIO registers to dump
 */
static int sel_print_dump_info = 0;

/**
 * Enable MMIO registers dump
 */
static int sel_dump = 0;

/**
 * Enable RMID registers dump
 */
static int sel_dump_rmid_regs = 0;

/**
 * Enable displaying available I/O devices
 */
static int sel_print_io_devs = 0;

/**
 * Enable displaying specific I/O device
 */
static int sel_print_io_dev = 0;

static int sel_enum_hybrid_cores = 0;

static char *sel_hybrid_core_list = NULL;

static void narrow_iface_for_reset_mon(const char *arg);
static void narrow_iface_for_reset_alloc(const char *arg);

void
selfn_strdup(char **sel, const char *arg)
{
        ASSERT(sel != NULL && arg != NULL);
        if (arg == NULL) {
                printf("String duplicate error!\n");
                exit(EXIT_FAILURE);
        }
        if (*sel != NULL) {
                free(*sel);
                *sel = NULL;
        }
        *sel = strdup(arg);
        ASSERT(*sel != NULL);
        if (*sel == NULL) {
                printf("String duplicate error!\n");
                exit(EXIT_FAILURE);
        }
}

/**
 * @brief Selects log file
 *
 * @param arg string passed to -l command line option
 */
static void
selfn_log_file(const char *arg)
{
        selfn_strdup(&sel_log_file, arg);
}

/**
 * @brief Selects verbose mode on
 *
 * @param arg not used
 */
static void
selfn_verbose_mode(const char *arg)
{
        UNUSED_ARG(arg);
        sel_verbose_mode = 1;
}

/**
 * @brief Selects super verbose mode on
 *
 * @param arg not used
 */
static void
selfn_super_verbose_mode(const char *arg)
{
        UNUSED_ARG(arg);
        sel_verbose_mode = 2;
}

/**
 * @brief Sets allocation reset flag
 *
 * @param [in] arg optional configuration string
 *             if NULL or zero length  then configuration check is skipped
 */
static void
selfn_reset_alloc(const char *arg)
{
        if (arg != NULL && *arg != '\0') {
                unsigned i;
                char *tok = NULL;
                char *saveptr = NULL;
                char *s = NULL;
                struct pqos_alloc_config *cfg = &sel_alloc_config;

                narrow_iface_for_reset_alloc(arg);
                selfn_strdup(&s, arg);
                const struct {
                        const char *name;
                        enum pqos_cdp_config cdp;
                } patternsl3[] = {
                    {"l3cdp-on", PQOS_REQUIRE_CDP_ON},
                    {"l3cdp-off", PQOS_REQUIRE_CDP_OFF},
                    {"l3cdp-any", PQOS_REQUIRE_CDP_ANY},
                };

                /* L2 CDP reset options */
                const struct {
                        const char *name;
                        enum pqos_cdp_config cdp;
                } patternsl2[] = {
                    {"l2cdp-on", PQOS_REQUIRE_CDP_ON},
                    {"l2cdp-off", PQOS_REQUIRE_CDP_OFF},
                    {"l2cdp-any", PQOS_REQUIRE_CDP_ANY},
                };

                /* MBA CTRL reset options */
                const struct {
                        const char *name;
                        enum pqos_mba_config mba;
                } patternsmb[] = {
                    {"mbaCtrl-on", PQOS_MBA_CTRL},
                    {"mbaCtrl-off", PQOS_MBA_DEFAULT},
                    {"mbaCtrl-any", PQOS_MBA_ANY},
                };

                /* L3 I/O RDT reset options */
                const struct {
                        const char *name;
                        enum pqos_iordt_config iordt;
                } patterniordt[] = {
                    {"l3iordt-on", PQOS_REQUIRE_IORDT_ON},
                    {"l3iordt-off", PQOS_REQUIRE_IORDT_OFF},
                    {"l3iordt-any", PQOS_REQUIRE_IORDT_ANY},
                };

                /* MBA CTRL 4.0 reset options */
                const struct {
                        const char *name;
                        enum pqos_feature_cfg cfg;
                } pattsmba40[] = {
                    {"mba40-on", PQOS_FEATURE_ON},
                    {"mba40-off", PQOS_FEATURE_OFF},
                    {"mba40-any", PQOS_FEATURE_ANY},
                };

                tok = s;
                while ((tok = strtok_r(tok, ",", &saveptr)) != NULL) {
                        unsigned valid = 0;

                        for (i = 0; i < DIM(patternsl3); i++)
                                if (strcasecmp(tok, patternsl3[i].name) == 0) {
                                        cfg->l3_cdp = patternsl3[i].cdp;
                                        valid = 1;
                                        break;
                                }
                        for (i = 0; i < DIM(patternsl2); i++)
                                if (strcasecmp(tok, patternsl2[i].name) == 0) {
                                        cfg->l2_cdp = patternsl2[i].cdp;
                                        valid = 1;
                                        break;
                                }
                        for (i = 0; i < DIM(patternsmb); i++)
                                if (strcasecmp(tok, patternsmb[i].name) == 0) {
                                        cfg->mba = patternsmb[i].mba;
                                        valid = 1;
                                        break;
                                }
                        for (i = 0; i < DIM(patterniordt); i++)
                                if (strcasecmp(tok, patterniordt[i].name) ==
                                    0) {
                                        cfg->l3_iordt = patterniordt[i].iordt;
                                        valid = 1;
                                        break;
                                }

                        for (i = 0; i < DIM(pattsmba40); i++)
                                if (strcasecmp(tok, pattsmba40[i].name) == 0) {
                                        cfg->mba40 = pattsmba40[i].cfg;
                                        valid = 1;
                                        break;
                                }

                        if (!valid) {
                                printf("Unrecognized '%s' allocation "
                                       "reset option!\n",
                                       tok);
                                free(s);
                                exit(EXIT_FAILURE);
                        }

                        tok = NULL;
                }

                free(s);
        }
        sel_reset_alloc = 1;
}

/**
 * @brief Sets monitoring reset flag
 *
 * @param [in] arg optional configuration string
 *             if NULL or zero length  then configuration check is skipped
 */
static void
selfn_reset_mon(const char *arg)
{
        narrow_iface_for_reset_mon(arg);
        if (arg != NULL && *arg != '\0') {
                unsigned i;
                char *tok = NULL;
                char *saveptr = NULL;
                char *s = NULL;
                struct pqos_mon_config *cfg = &sel_mon_config;

                selfn_strdup(&s, arg);

                /* L3 I/O RDT reset options */
                const struct {
                        const char *name;
                        enum pqos_iordt_config iordt;
                } patterniordt[] = {
                    {"l3iordt-on", PQOS_REQUIRE_IORDT_ON},
                    {"l3iordt-off", PQOS_REQUIRE_IORDT_OFF},
                    {"l3iordt-any", PQOS_REQUIRE_IORDT_ANY},
                };

                /* SNC reset options */
                const struct {
                        const char *name;
                        enum pqos_snc_config snc;
                } patternsnc[] = {
                    {"snc-local", PQOS_REQUIRE_SNC_LOCAL},
                    {"snc-total", PQOS_REQUIRE_SNC_TOTAL},
                    {"snc-any", PQOS_REQUIRE_SNC_ANY},
                };

                tok = s;
                while ((tok = strtok_r(tok, ",", &saveptr)) != NULL) {
                        unsigned valid = 0;

                        for (i = 0; i < DIM(patterniordt); i++)
                                if (strcasecmp(tok, patterniordt[i].name) ==
                                    0) {
                                        cfg->l3_iordt = patterniordt[i].iordt;
                                        valid = 1;
                                        break;
                                }

                        for (i = 0; i < DIM(patternsnc); i++)
                                if (strcasecmp(tok, patternsnc[i].name) == 0) {
                                        cfg->snc = patternsnc[i].snc;
                                        valid = 1;
                                        break;
                                }

                        if (!valid) {
                                printf("Unrecognized '%s' monitoring "
                                       "reset option!\n",
                                       tok);
                                free(s);
                                exit(EXIT_FAILURE);
                        }

                        tok = NULL;
                }

                free(s);
        }
        sel_mon_reset = 1;
}

/**
 * @brief Selects showing allocation settings
 *
 * @param arg not used
 */
static void
selfn_show_allocation(const char *arg)
{
        UNUSED_ARG(arg);
        sel_show_allocation_config = 1;
}

/**
 * @brief Selects displaying supported capabilities
 *
 * @param arg not used
 */
static void
selfn_display(const char *arg)
{
        UNUSED_ARG(arg);
        sel_display = 1;
}

/**
 * @brief Selects displaying supported capabilities in verbose mode
 *
 * @param arg not used
 */
static void
selfn_display_verbose(const char *arg)
{
        UNUSED_ARG(arg);
        sel_display_verbose = 1;
}

/**
 * @brief Selects allocation profile from internal DB
 *
 * @param arg string passed to -c command line option
 */
static void
selfn_allocation_select(const char *arg)
{
        selfn_strdup(&sel_allocation_profile, arg);
}

/**
 * @brief Case-insensitive substring search (locale-independent).
 *
 * @param haystack string to search in (must be non-NULL)
 * @param needle   substring to look for (must be non-NULL)
 *
 * @return pointer into @a haystack at the start of the first match, or
 *         NULL if @a needle is not found
 */
static const char *
strcasestr_local(const char *haystack, const char *needle)
{
        size_t nlen;

        if (haystack == NULL || needle == NULL)
                return NULL;
        if (*needle == '\0')
                return haystack;

        nlen = strlen(needle);
        for (; *haystack != '\0'; haystack++)
                if (strncasecmp(haystack, needle, nlen) == 0)
                        return haystack;
        return NULL;
}

/**
 * @brief Convert an interface mask to a printable "mmio|msr|os" string.
 *
 * @param [in] mask interface bitmask (combination of IFACE_MSR/OS/MMIO)
 * @param [out] buf destination buffer
 * @param [in] buf_size size of @a buf in bytes
 *
 * @return @a buf (always NUL-terminated)
 */
static const char *
iface_mask_to_str(unsigned mask, char *buf, size_t buf_size)
{
        size_t pos = 0;
        const char *sep = "";
        int n;

        if (buf == NULL || buf_size == 0)
                return "";

        buf[0] = '\0';
        if (mask == 0) {
                snprintf(buf, buf_size, "<none>");
                return buf;
        }
        if (mask & IFACE_MMIO) {
                n = snprintf(buf + pos, buf_size - pos, "%smmio", sep);
                pos = (n > 0 && (size_t)n < buf_size - pos) ? pos + (size_t)n
                                                            : buf_size - 1;
                sep = "|";
        }
        if (mask & IFACE_MSR) {
                n = snprintf(buf + pos, buf_size - pos, "%smsr", sep);
                pos = (n > 0 && (size_t)n < buf_size - pos) ? pos + (size_t)n
                                                            : buf_size - 1;
                sep = "|";
        }
        if (mask & IFACE_OS) {
                n = snprintf(buf + pos, buf_size - pos, "%sos", sep);
                pos = (n > 0 && (size_t)n < buf_size - pos) ? pos + (size_t)n
                                                            : buf_size - 1;
        }
        (void)pos;
        return buf;
}

/**
 * @brief Convert a single resolved interface enum to its short name.
 */
static const char *
iface_enum_to_str(enum pqos_interface iface)
{
        switch (iface) {
        case PQOS_INTER_MSR:
                return "msr";
        case PQOS_INTER_OS:
        case PQOS_INTER_OS_RESCTRL_MON:
                return "os";
        case PQOS_INTER_MMIO:
                return "mmio";
        case PQOS_INTER_AUTO:
                return "auto";
        }
        return "unknown";
}

/**
 * @brief Translate an interface enum to its single-bit mask.
 *
 * @return IFACE_MSR / IFACE_OS / IFACE_MMIO or 0 for AUTO/unknown
 */
static unsigned
iface_enum_to_bit(enum pqos_interface iface)
{
        switch (iface) {
        case PQOS_INTER_MSR:
                return IFACE_MSR;
        case PQOS_INTER_OS:
        case PQOS_INTER_OS_RESCTRL_MON:
                return IFACE_OS;
        case PQOS_INTER_MMIO:
                return IFACE_MMIO;
        case PQOS_INTER_AUTO:
                return 0;
        }
        return 0;
}

/**
 * @brief Pure helper: AND-narrow @a current with @a add.
 *
 * @param current current mask
 * @param add     new constraint to apply (subset of IFACE_ANY)
 *
 * @return resulting mask. A return value of 0 indicates the two masks are
 *         incompatible; the caller decides how to surface this. Both
 *         @c IFACE_ANY and @c 0 in @a add are treated as a no-op (return
 *         @a current unchanged).
 */
unsigned
iface_narrow(unsigned current, unsigned add)
{
        add &= IFACE_ANY;
        if (add == 0 || add == IFACE_ANY)
                return current & IFACE_ANY;
        return (current & IFACE_ANY) & add;
}

/**
 * @brief Pure helper: pick a single interface for the given constraint mask.
 *
 * Implements the resolution rules used by @ref resolve_interface(),
 * without any global state, error reporting, or process exit. Useful for
 * unit testing.
 *
 * @param mask constraint mask (subset of IFACE_ANY); 0 is invalid
 * @param user_set non-zero when the user supplied --iface / -I
 * @param user explicit interface chosen by the user (only used when
 *             @a user_set is non-zero); PQOS_INTER_AUTO means no override
 * @param [out] out resolved interface (only written on success)
 *
 * @retval 0 on success (resolution found, written to @a out)
 * @retval -1 when @a mask is empty
 * @retval -2 when @a user_set is non-zero and @a user is incompatible with
 *            @a mask
 */
int
iface_resolve(unsigned mask,
              int user_set,
              enum pqos_interface user,
              enum pqos_interface *out)
{
        unsigned bit;

        if (out == NULL)
                return -1;

        mask &= IFACE_ANY;
        if (mask == 0)
                return -1;

        if (user_set && user != PQOS_INTER_AUTO) {
                bit = iface_enum_to_bit(user);
                if (bit == 0 || (mask & bit) == 0)
                        return -2;
                *out = user;
                return 0;
        }

        if (mask == IFACE_ANY) {
                /* Keep AUTO when no option narrowed the mask. */
                *out = PQOS_INTER_AUTO;
                return 0;
        }

        /* Preference order: MMIO > MSR > OS. */
        if (mask & IFACE_MMIO)
                *out = PQOS_INTER_MMIO;
        else if (mask & IFACE_MSR)
                *out = PQOS_INTER_MSR;
        else if (mask & IFACE_OS)
                *out = PQOS_INTER_OS;
        else
                return -1; /* unreachable: mask is non-empty subset */

        return 0;
}

/**
 * @brief Narrow the global interface constraint mask by a per-option mask.
 *
 * AND-combines @a mask with @ref iface_constraint_mask. If the result is
 * empty, prints a descriptive error showing which options conflict and
 * exits the process with EXIT_FAILURE.
 *
 * @param [in] mask interface compatibility mask of the option being parsed
 * @param [in] opt_descr human-readable name of the option (e.g. "-p" or
 *                       "--print-mem-regions"); used in error messages
 */
void
narrow_iface(unsigned mask, const char *opt_descr)
{
        unsigned next;
        char prev_str[32];
        char new_str[32];

        if (opt_descr == NULL)
                opt_descr = "<option>";

        mask &= IFACE_ANY;
        if (mask == 0 || mask == IFACE_ANY)
                /* IFACE_ANY adds no constraint; treat zero as a no-op too */
                return;

        next = iface_narrow(iface_constraint_mask, mask);
        if (next == 0) {
                iface_mask_to_str(iface_constraint_mask, prev_str,
                                  sizeof(prev_str));
                iface_mask_to_str(mask, new_str, sizeof(new_str));
                fprintf(stderr,
                        "Error: option '%s' requires interface '%s' but "
                        "earlier option '%s' requires '%s'. The combination "
                        "is not supported.\n",
                        opt_descr, new_str,
                        iface_constraint_origin != NULL
                            ? iface_constraint_origin
                            : "<earlier option>",
                        prev_str);
                exit(EXIT_FAILURE);
        }

        if (next != iface_constraint_mask) {
                /* Only update origin when the mask actually narrows. */
                iface_constraint_mask = next;
                iface_constraint_origin = opt_descr;
        }
}

/**
 * @brief Examine an -R / --alloc-reset argument string and narrow the
 *        interface constraint when CDP-related tokens are present.
 *
 * CDP (l3cdp-on/off, l2cdp-on/off, l3cdp-any, l2cdp-any) configuration
 * is only available through the MSR or OS interfaces today, so the mask
 * is narrowed to IFACE_MSR | IFACE_OS when any such token is detected.
 * L3 I/O RDT reset values additionally narrow the choice to hardware
 * interfaces (MSR or MMIO).
 *
 * @param [in] arg raw argument string (may be NULL)
 */
static void
narrow_iface_for_reset_alloc(const char *arg)
{
        if (arg == NULL || *arg == '\0')
                return;
        /* "cdp" uniquely identifies l3cdp-* and l2cdp-* tokens. */
        if (strcasestr_local(arg, "cdp") != NULL)
                narrow_iface(IFACE_MSR | IFACE_OS, "-R/--alloc-reset (cdp)");
        if (strcasestr_local(arg, "l3iordt-on") != NULL ||
            strcasestr_local(arg, "l3iordt-off") != NULL)
                narrow_iface(IFACE_MSR | IFACE_MMIO,
                             "-R/--alloc-reset (l3iordt)");
}

/**
 * @brief Examine a -r / --mon-reset argument string and narrow the interface
 *        constraint when L3 I/O RDT tokens are present.
 *
 * I/O RDT reset is available through the hardware interfaces only, so the
 * mask is narrowed to IFACE_MSR | IFACE_MMIO when an l3iordt-* token is
 * detected.
 *
 * @param [in] arg raw argument string (may be NULL)
 */
static void
narrow_iface_for_reset_mon(const char *arg)
{
        if (arg == NULL || *arg == '\0')
                return;
        if (strcasestr_local(arg, "l3iordt-on") != NULL ||
            strcasestr_local(arg, "l3iordt-off") != NULL)
                narrow_iface(IFACE_MSR | IFACE_MMIO, "-r/--mon-reset");
}

/**
 * @brief Examine a -m / --mon-core or --mon-uncore argument string and
 *        narrow the interface constraint when AET/uncore-energy events are
 *        requested.
 *
 * cr_en, act, pow and aet event types are only available through the OS
 * interface (via resctrl PERF_PKG_MON), so the mask is narrowed to
 * IFACE_OS when any of these tokens is detected.
 *
 * @param [in] arg raw argument string (may be NULL)
 * @param [in] opt_descr description used in conflict error messages
 */
void
narrow_iface_for_mon_events(const char *arg, const char *opt_descr)
{
        static const char *const tokens[] = {"cr_en:", "act:", "pow:", "aet:"};
        unsigned i;

        if (arg == NULL || *arg == '\0')
                return;
        for (i = 0; i < DIM(tokens); i++) {
                /* Avoid false positives when matching after separators. */
                const char *p = arg;
                size_t tlen = strlen(tokens[i]);

                while ((p = strcasestr_local(p, tokens[i])) != NULL) {
                        if (p == arg || p[-1] == ',' || p[-1] == ';' ||
                            p[-1] == ' ') {
                                narrow_iface(IFACE_OS, opt_descr);
                                return;
                        }
                        p += tlen;
                }
        }
}

/**
 * @brief Resolve the final interface to use, given the accumulated
 *        constraint mask and any explicit user override.
 *
 * Rules:
 *   1. If the user supplied --iface / -I, ensure it is compatible with
 *      the accumulated mask; otherwise print an error and exit.
 *   2. If no constraint was added (mask == IFACE_ANY) and the user did
 *      not override, leave the interface as PQOS_INTER_AUTO so the
 *      library performs its own auto-detection (preserves legacy
 *      behaviour for callers that just run e.g. "pqos -s").
 *   3. Otherwise pick from the surviving bits in the preference order
 *      MMIO > MSR > OS.
 *
 * Side effect: updates the global @ref sel_interface.
 */
static void
resolve_interface(void)
{
        enum pqos_interface resolved = PQOS_INTER_AUTO;
        char mask_str[32];
        int ret;
        unsigned mask = iface_constraint_mask;

        /* Narrow to available interfaces so MMIO isn't chosen blindly. */
        if (!user_interface_set && mask != IFACE_ANY) {
                enum pqos_interface avail[4];
                unsigned n = (unsigned)(sizeof(avail) / sizeof(avail[0]));
                unsigned avail_mask = 0;
                unsigned i;

                if (pqos_get_available_interfaces(avail, &n) ==
                        PQOS_RETVAL_OK &&
                    n > 0) {
                        for (i = 0; i < n; i++)
                                avail_mask |= iface_enum_to_bit(avail[i]);
                        if ((mask & avail_mask) != 0) {
                                mask &= avail_mask;
                        } else {
                                /*
                                 * The interface(s) required by the selected
                                 * options are not available on this platform.
                                 * Fail early with a clear message instead of
                                 * letting the library report a generic error.
                                 */
                                char need_str[32];
                                char have_str[32];

                                iface_mask_to_str(mask, need_str,
                                                  sizeof(need_str));
                                iface_mask_to_str(avail_mask, have_str,
                                                  sizeof(have_str));
                                fprintf(stderr,
                                        "Error: option '%s' requires interface "
                                        "'%s' but only '%s' is available on "
                                        "this platform.\n",
                                        iface_constraint_origin != NULL
                                            ? iface_constraint_origin
                                            : "<earlier option>",
                                        need_str, have_str);
                                exit(EXIT_FAILURE);
                        }
                }
        }

        ret =
            iface_resolve(mask, user_interface_set, user_interface, &resolved);
        if (ret == -2) {
                iface_mask_to_str(iface_constraint_mask, mask_str,
                                  sizeof(mask_str));
                fprintf(stderr,
                        "Error: explicit interface '%s' is not "
                        "compatible with option '%s' which requires "
                        "'%s'.\n",
                        iface_enum_to_str(user_interface),
                        iface_constraint_origin != NULL
                            ? iface_constraint_origin
                            : "<earlier option>",
                        mask_str);
                exit(EXIT_FAILURE);
        }
        if (ret != 0) {
                /* Unreachable: narrow_iface() exits on conflict. */
                fprintf(stderr, "Error: failed to resolve PQoS interface from "
                                "command-line options.\n");
                exit(EXIT_FAILURE);
        }
        sel_interface = resolved;
}

/**
 * @brief Selects library OS interface
 *
 * @param arg not used
 */
static void
selfn_iface_os(const char *arg)
{
        UNUSED_ARG(arg);
        sel_interface = PQOS_INTER_OS;
        sel_interface_selected = 1;
        user_interface = PQOS_INTER_OS;
        user_interface_set = 1;
}

/**
 * @brief Selects library interface
 *
 * @param arg "auto", "msr" or "os" that sets the interface automatically,
 *            MSR interface or OS interface respectively
 */
static void
selfn_iface(const char *arg)
{
        if (arg == NULL) {
                parse_error(arg, "NULL pointer!\n");
                return;
        }

        if (strcasecmp(arg, "auto") == 0) {
                sel_interface = PQOS_INTER_AUTO;
                user_interface = PQOS_INTER_AUTO;
                user_interface_set = 0; /* auto is not an explicit override */
        } else if (strcasecmp(arg, "msr") == 0) {
                sel_interface = PQOS_INTER_MSR;
                user_interface = PQOS_INTER_MSR;
                user_interface_set = 1;
        } else if (strcasecmp(arg, "os") == 0) {
                sel_interface = PQOS_INTER_OS;
                user_interface = PQOS_INTER_OS;
                user_interface_set = 1;
        } else if (strcasecmp(arg, "mmio") == 0) {
                sel_interface = PQOS_INTER_MMIO;
                user_interface = PQOS_INTER_MMIO;
                user_interface_set = 1;
        } else {
                parse_error(arg, "Unknown interface! Available options: auto, "
                                 "msr, os, mmio\n");
                return;
        }

        sel_interface_selected = 1;
}

/**
 * @brief Selects printing library version
 *
 * @param arg not used
 */
static void
selfn_print_version(const char *arg)
{
        UNUSED_ARG(arg);
        sel_print_version = 1;
}

/**
 * @brief Selects printing the list of allocation profiles
 *
 * The list itself is printed once the command line has been read rather than
 * here, so that a command line which also asks for an allocation is reported:
 * the profiles are printed and the utility exits, and an allocation given with
 * them would be dropped. -h/--help stays where it is, since help has to be
 * available for a command line that cannot be read at all.
 *
 * @param arg not used
 */
static void
selfn_profile_list(const char *arg)
{
        UNUSED_ARG(arg);
        sel_profile_list = 1;
}

/**
 * @brief Selects displaying supported capabilities
 *
 * @param arg not used
 */
static void
selfn_print_mem_regions(const char *arg)
{
        UNUSED_ARG(arg);
        sel_print_mem_regions = 1;
}

/**
 * @brief Selects displaying available topology
 *
 * @param arg not used
 */
static void
selfn_print_topology(const char *arg)
{
        UNUSED_ARG(arg);
        sel_print_topology = 1;
}

/**
 * @brief Displays available mmio address spaces to dump
 *
 * @param arg not used
 */
static void
selfn_print_dump_info(const char *arg)
{
        UNUSED_ARG(arg);
        sel_print_dump_info = 1;
}

/**
 * @brief Dumps selected mmio address space
 *
 * @param arg not used
 */
static void
selfn_dump(const char *arg)
{
        UNUSED_ARG(arg);
        sel_dump = 1;
}

/**
 * @brief Dumps selected rmids' mmio registers
 *
 * @param arg not used
 */
static void
selfn_dump_rmid_regs(const char *arg)
{
        UNUSED_ARG(arg);
        sel_dump_rmid_regs = 1;
}

/**
 * @brief Selects displaying available I/O devices
 *
 * @param arg not used
 */
static void
selfn_print_io_devs(const char *arg)
{
        UNUSED_ARG(arg);
        sel_print_io_devs = 1;
}

/**
 * @brief Selects displaying specific I/O device
 *
 * @param arg PCI Device's Segment and BDF information
 */
static void
selfn_print_io_dev(const char *arg)
{
        char *cp = NULL, *str = NULL;
        char *saveptr = NULL;

        if (arg == NULL)
                parse_error(arg, "NULL pointer!");

        if (*arg == '\0')
                parse_error(arg, "Empty string!");

        selfn_strdup(&cp, arg);

        for (str = cp;; str = NULL) {
                char *token = NULL;

                token = strtok_r(str, ";", &saveptr);
                if (token == NULL)
                        break;

                parse_io_dev(token);
        }

        sel_print_io_dev = 1;
        free(cp);
}

/**
 * @brief Selects the read-only enumeration of the asymmetric capabilities
 *
 * @param arg the logical processors to enumerate, or NULL for all of them.
 *            Copied: on a command line it points into argv, in a
 *            configuration file into a buffer that is reused for the next line
 */
static void
selfn_enum_hybrid_cores(const char *arg)
{
        sel_enum_hybrid_cores = 1;

        if (arg == NULL) {
                free(sel_hybrid_core_list);
                sel_hybrid_core_list = NULL;
                return;
        }

        selfn_strdup(&sel_hybrid_core_list, arg);
}

/**
 * @brief Selects the uncore events and sockets to monitor
 *
 * The narrowing of the interface goes with the selection, as the events that
 * only the OS interface provides are named in the argument.
 *
 * @param arg events and sockets, or NULL for the default ones
 */
static void
optfn_mon_uncore(const char *arg)
{
        narrow_iface_for_mon_events(arg, "--mon-uncore");
        selfn_monitor_uncore(arg);
}

/**
 * @brief Selects LLC occupancy as a percentage
 *
 * @param arg not used
 */
static void
optfn_percent_llc(const char *arg)
{
        UNUSED_ARG(arg);
        selfn_monitor_set_llc_percent();
}

/**
 * @brief Defines the handler of an option that only some interfaces provide
 *
 * The command line and the configuration file both reach these options through
 * the function defined here, so the interface an option needs is narrowed in
 * one place and the two cannot disagree about it.
 */
#define DEFINE_IFACE_OPT(name, mask, option, handler)                          \
        static void name(const char *arg)                                      \
        {                                                                      \
                narrow_iface(mask, option);                                    \
                handler(arg);                                                  \
        }

DEFINE_IFACE_OPT(optfn_mon_mem_regions,
                 IFACE_MMIO,
                 "--mon-mem-regions",
                 selfn_mon_mem_regions)
DEFINE_IFACE_OPT(optfn_print_mem_regions,
                 IFACE_MMIO,
                 "--print-mem-regions",
                 selfn_print_mem_regions)
DEFINE_IFACE_OPT(optfn_print_topology,
                 IFACE_MMIO,
                 "--print-topology",
                 selfn_print_topology)
DEFINE_IFACE_OPT(optfn_alloc_mem_regions,
                 IFACE_MMIO,
                 "--alloc-mem-regions",
                 selfn_alloc_mem_regions)
DEFINE_IFACE_OPT(optfn_alloc_opt_bw,
                 IFACE_MMIO,
                 "--alloc-opt-bw",
                 selfn_alloc_opt_bw)
DEFINE_IFACE_OPT(optfn_alloc_min_bw,
                 IFACE_MMIO,
                 "--alloc-min-bw",
                 selfn_alloc_min_bw)
DEFINE_IFACE_OPT(optfn_alloc_max_bw,
                 IFACE_MMIO,
                 "--alloc-max-bw",
                 selfn_alloc_max_bw)
DEFINE_IFACE_OPT(optfn_alloc_domain_id,
                 IFACE_MMIO,
                 "--alloc-domain-id",
                 selfn_alloc_domain_id)
DEFINE_IFACE_OPT(optfn_print_dump_info,
                 IFACE_MMIO,
                 "--print-dump-info",
                 selfn_print_dump_info)
DEFINE_IFACE_OPT(optfn_dump, IFACE_MMIO, "--dump", selfn_dump)
DEFINE_IFACE_OPT(optfn_dump_socket, IFACE_MMIO, "--socket", selfn_dump_socket)
DEFINE_IFACE_OPT(optfn_dump_domain_id,
                 IFACE_MMIO,
                 "--dump-domain-id",
                 selfn_dump_domain_id)
DEFINE_IFACE_OPT(optfn_dump_space, IFACE_MMIO, "--space", selfn_dump_space)
DEFINE_IFACE_OPT(optfn_dump_width, IFACE_MMIO, "--width", selfn_dump_width)
DEFINE_IFACE_OPT(optfn_dump_binary, IFACE_MMIO, "--binary", selfn_dump_binary)
DEFINE_IFACE_OPT(optfn_dump_le, IFACE_MMIO, "--le", selfn_dump_le)
DEFINE_IFACE_OPT(optfn_dump_offset, IFACE_MMIO, "--offset", selfn_dump_offset)
DEFINE_IFACE_OPT(optfn_dump_length, IFACE_MMIO, "--length", selfn_dump_length)
DEFINE_IFACE_OPT(optfn_dump_rmid_regs,
                 IFACE_MMIO,
                 "--dump-rmid-regs",
                 selfn_dump_rmid_regs)
DEFINE_IFACE_OPT(optfn_dump_rmids, IFACE_MMIO, "--dump-rmids", selfn_dump_rmids)
DEFINE_IFACE_OPT(optfn_dump_rmid_domain_ids,
                 IFACE_MMIO,
                 "--dump-rmid-domain-ids",
                 selfn_dump_rmid_domain_ids)
DEFINE_IFACE_OPT(optfn_dump_rmid_mem_regions,
                 IFACE_MMIO,
                 "--dump-rmid-mem-regions",
                 selfn_dump_rmid_mem_regions)
DEFINE_IFACE_OPT(optfn_dump_rmid_type,
                 IFACE_MMIO,
                 "--dump-rmid-type",
                 selfn_dump_rmid_type)
DEFINE_IFACE_OPT(optfn_dump_rmid_binary,
                 IFACE_MMIO,
                 "--dump-rmid-binary",
                 selfn_dump_rmid_binary)
DEFINE_IFACE_OPT(optfn_dump_rmid_upscaling,
                 IFACE_MMIO,
                 "--dump-rmid-upscaling",
                 selfn_dump_rmid_upscaling)
DEFINE_IFACE_OPT(optfn_print_io_devs,
                 IFACE_MSR | IFACE_MMIO,
                 "--print-io-devs",
                 selfn_print_io_devs)
DEFINE_IFACE_OPT(optfn_print_io_dev,
                 IFACE_MSR | IFACE_MMIO,
                 "--print-io-dev",
                 selfn_print_io_dev)

/**
 * @brief Reads a line of a configuration file, up to a limit
 *
 * Counts what it reads, not the length of a string, which a NUL byte in the
 * line would cut short.
 *
 * @param [in] fp the file
 * @param [out] cb where the line goes, NUL terminated; \a limit + 1 bytes
 * @param [in] limit the most characters taken
 * @param [out] full set where the limit was reached without the end of the
 *              line, which is then still unread
 *
 * @return 1 for a line, 0 at the end of the file, -1 where the file could not
 *         be read: what was read of a line before the failure is no line
 */
static int
cfg_read_line(FILE *fp, char *cb, const size_t limit, int *full)
{
        size_t n = 0;
        int c = 0;

        memset(cb, 0, limit + 1);
        *full = 0;
        while (n < limit && (c = fgetc(fp)) != EOF) {
                cb[n++] = (char)c;
                if (c == '\n')
                        break;
        }
        if (ferror(fp))
                return -1;
        if (n == limit && cb[n - 1] != '\n')
                *full = 1;

        return n > 0;
}

/**
 * What a configuration file key does with the text after it
 */
enum cfg_value {
        CFG_VAL,  /**< handed to the handler as written, as it always was */
        CFG_NONE, /**< a switch: the key alone, a value is refused */
        CFG_OPT   /**< optional: a key alone reaches the handler as NULL */
};

/**
 * Options that are not accepted in a configuration file, with the reason
 */
static const struct {
        const char *option;
        const char *reason;
} cfg_refused[] = {
    {"help:", "-h/--help describes the utility and does not configure it, so "
              "it is not accepted in a configuration file"},
    {"version:", "--version describes the utility and does not configure it, "
                 "so it is not accepted in a configuration file"},
    {"config-file:", "a configuration file cannot name another one"}};

/**
 * @brief Opens configuration file and parses its contents
 *
 * Every long option but the ones in cfg_refused is a key of its own name,
 * except those that had a key before, which keep it under a name that may
 * differ from the option's (monitor-cores: for --mon-core); the option's own
 * name is not a second key for those. A key reaches the handler its option
 * does. A line has at most 254 characters.
 *
 * @param fname Name of the file with configuration parameters
 */
static void
parse_config_file(const char *fname)
{
        if (fname == NULL)
                parse_error("-f", "Invalid configuration file name!\n");

        static const struct {
                const char *option;
                void (*fn)(const char *arg);
                enum cfg_value value;
        } optab[] = {
            /* clang-format off */

            {"show-alloc:", selfn_show_allocation, CFG_VAL}, /**< -s */
            {"display:", selfn_display, CFG_VAL}, /**< -d */
            {"display-verbose:", selfn_display_verbose, CFG_VAL}, /**< -D */
            {"log-file:", selfn_log_file, CFG_VAL}, /**< -l */
            {"verbose-mode:", selfn_verbose_mode, CFG_VAL}, /**< -v */
            {"super-verbose-mode:", selfn_super_verbose_mode, CFG_VAL}, /* -V */
            {"alloc-class-set:", selfn_allocation_class, CFG_VAL}, /**< -e */
            {"alloc-assoc-set:", selfn_allocation_assoc, CFG_VAL}, /**< -a */
            {"alloc-class-select:", selfn_allocation_select, CFG_VAL}, /* -c */
            {"monitor-pids:", selfn_monitor_pids, CFG_VAL}, /**< -p */
            {"monitor-cores:", selfn_monitor_cores, CFG_VAL}, /**< -m */
#ifdef PQOS_RMID_CUSTOM
            {"monitor-rmid:", selfn_monitor_rmid_cores, CFG_VAL},
            {"monitor-rmid-channels:", selfn_monitor_rmid_channels, CFG_VAL},
#endif
            {"monitor-devs:", selfn_monitor_devs, CFG_VAL},
            {"monitor-channels:", selfn_monitor_channels, CFG_VAL},
            {"monitor-time:", selfn_monitor_time, CFG_VAL}, /**< -t */
            {"monitor-interval:", selfn_monitor_interval, CFG_VAL}, /**< -i */
            {"monitor-file:", selfn_monitor_file, CFG_VAL}, /**< -o */
            {"monitor-file-type:", selfn_monitor_file_type, CFG_VAL}, /**< -u */
            {"monitor-top-like:", selfn_monitor_top_like, CFG_VAL}, /**< -T */
            {"reset-cat:", selfn_reset_alloc, CFG_VAL}, /**< -R */
            {"iface-os:", selfn_iface_os, CFG_VAL}, /**< -I */
            {"iface:", selfn_iface, CFG_VAL},

            /* the long options that had no key */
            {"mon-reset:",          selfn_reset_mon,           CFG_OPT },
            {"mon-uncore:",         optfn_mon_uncore,          CFG_OPT },
            {"percent-llc:",        optfn_percent_llc,         CFG_NONE },
            {"disable-mon-ipc:",    selfn_monitor_disable_ipc, CFG_NONE },
            {"disable-mon-llc_miss:", selfn_monitor_disable_llc_miss,
                                                               CFG_NONE },
            {"profile-list:",       selfn_profile_list,        CFG_NONE },
            {"enum-hybrid-cores:",  selfn_enum_hybrid_cores,   CFG_OPT },
            {"mon-mem-regions:",    optfn_mon_mem_regions,     CFG_VAL },
            {"print-mem-regions:",  optfn_print_mem_regions,   CFG_NONE },
            {"print-topology:",     optfn_print_topology,      CFG_NONE },
            {"print-io-devs:",      optfn_print_io_devs,       CFG_NONE },
            {"print-io-dev:",       optfn_print_io_dev,        CFG_VAL },
            {"print-dump-info:",    optfn_print_dump_info,     CFG_NONE },
            {"alloc-mem-regions:",  optfn_alloc_mem_regions,   CFG_VAL },
            {"alloc-opt-bw:",       optfn_alloc_opt_bw,        CFG_NONE },
            {"alloc-min-bw:",       optfn_alloc_min_bw,        CFG_NONE },
            {"alloc-max-bw:",       optfn_alloc_max_bw,        CFG_NONE },
            {"alloc-domain-id:",    optfn_alloc_domain_id,     CFG_VAL },
            {"dump:",               optfn_dump,                CFG_NONE },
            {"socket:",             optfn_dump_socket,         CFG_VAL },
            {"dump-domain-id:",     optfn_dump_domain_id,      CFG_VAL },
            {"space:",              optfn_dump_space,          CFG_VAL },
            {"offset:",             optfn_dump_offset,         CFG_VAL },
            {"length:",             optfn_dump_length,         CFG_VAL },
            {"width:",              optfn_dump_width,          CFG_VAL },
            {"binary:",             optfn_dump_binary,         CFG_NONE },
            {"le:",                 optfn_dump_le,             CFG_NONE },
            {"dump-rmid-regs:",     optfn_dump_rmid_regs,      CFG_NONE },
            {"dump-rmids:",         optfn_dump_rmids,          CFG_VAL },
            {"dump-rmid-domain-ids:", optfn_dump_rmid_domain_ids,
                                                               CFG_VAL },
            {"dump-rmid-mem-regions:", optfn_dump_rmid_mem_regions,
                                                               CFG_VAL },
            {"dump-rmid-type:",     optfn_dump_rmid_type,      CFG_VAL },
            {"dump-rmid-binary:",   optfn_dump_rmid_binary,    CFG_NONE },
            {"dump-rmid-upscaling:", optfn_dump_rmid_upscaling,
                                                               CFG_NONE },
            /* clang-format on */
        };
        FILE *fp = NULL;
        char cb[256];
        int full = 0, got;

        fp = pqos_fopen(fname, "r");
        if (fp == NULL)
                parse_error(fname, "cannot open configuration file!");

        memset(cb, 0, sizeof(cb));

        while ((got = cfg_read_line(fp, cb, sizeof(cb) - 2, &full)) != 0) {
                int i, j, remain;

                if (got < 0) {
                        pqos_fclose(fp);
                        parse_error(fname,
                                    "cannot read the configuration file!");
                }
                char *cp = NULL;

                /* a line that fills the buffer and goes on would be read on as
                 * another line, and refused as a command nobody wrote. The
                 * bytes read are counted as they come, so that a NUL byte in
                 * the line does not hide that it did not end; the rest is read
                 * to its end, and what is only white space (a CR, trailing
                 * blanks), or a comment that goes on, is no command and is
                 * let be
                 */
                if (full) {
                        int next, more = 0, comment = 0;
                        char *first = cb;

                        while (isspace((unsigned char)*first))
                                first++;
                        /* a comment is known by its first character that is
                         * not white space, which may be past the buffer
                         */
                        comment = *first == '#';
                        while ((next = fgetc(fp)) != EOF && next != '\n') {
                                if (isspace(next))
                                        continue;
                                if (!more && *first == '\0')
                                        comment = next == '#';
                                more = 1;
                        }
                        if (ferror(fp)) {
                                pqos_fclose(fp);
                                parse_error(fname, "cannot read the "
                                                   "configuration file!");
                        }
                        if (more && !comment) {
                                pqos_fclose(fp);
                                parse_error(cb,
                                            "The line is longer than the 254 "
                                            "characters a configuration "
                                            "file line can have!");
                        }
                }

                for (j = 0; j < (int)sizeof(cb) - 1; j++)
                        if (!isspace(cb[j]))
                                break;

                if (j >= (int)(sizeof(cb) - 1))
                        continue; /**< blank line */

                if (strlen(cb + j) == 0)
                        continue; /**< blank line */

                if (cb[j] == '#')
                        continue; /**< comment */

                cp = cb + j;
                remain = (int)strlen(cp);

                /**
                 * remove trailing white spaces
                 */
                for (i = (int)strlen(cp) - 1; i > 0; i--)
                        if (!isspace(cp[i])) {
                                cp[i + 1] = '\0';
                                break;
                        }

                for (i = 0; i < (int)DIM(optab); i++) {
                        int len = (int)strlen(optab[i].option);

                        if (len > remain)
                                continue;

                        if (strncasecmp(cp, optab[i].option, (size_t)len) != 0)
                                continue;

                        while (isspace(cp[len]))
                                len++; /**< skip space characters */

                        if (optab[i].value == CFG_NONE && cp[len] != '\0') {
                                pqos_fclose(fp);
                                parse_error(cp, "The key takes no value");
                        }

                        optab[i].fn(optab[i].value == CFG_OPT && cp[len] == '\0'
                                        ? NULL
                                        : cp + len);
                        break;
                }

                if (i >= (int)DIM(optab)) {
                        unsigned r;

                        for (r = 0; r < DIM(cfg_refused); r++) {
                                size_t rlen = strlen(cfg_refused[r].option);

                                if (strncasecmp(cp, cfg_refused[r].option,
                                                rlen) == 0) {
                                        pqos_fclose(fp);
                                        parse_error(cp, cfg_refused[r].reason);
                                }
                        }

                        /* closed before the exit that follows, since
                         * parse_error() does not return: a configuration file
                         * the tool rejects is an ordinary user error and not a
                         * reason to leave a stream to the process teardown.
                         * What is still left to it is an allocation failure
                         * inside one of the handlers above, which exits from a
                         * place this function cannot reach.
                         */
                        pqos_fclose(fp);
                        parse_error(cp,
                                    "Unrecognized configuration file command");
                }
        }

        pqos_fclose(fp);
}

static const char *m_cmd_name = "pqos"; /**< command name */
static const char help_printf_short[] =
    "Usage: %s [-h] [--help] [-v] [--verbose] [-V] [--super-verbose]\n"
    "       %s [--version]\n"
    "          [-l FILE] [--log-file=FILE] [-I] [--iface-os]\n"
    "          [--iface=INTERFACE]\n"
    "       %s [-s] [--show]\n"
    "       %s [-d] [--display] [-D] [--display-verbose]\n"
    "       %s [--enum-hybrid-cores[=CORE_LIST]]\n"
    "       %s [-m EVTCORES] [--mon-core=EVTCORES] |\n"
    "          [-p [EVTPIDS]] [--mon-pid[=EVTPIDS]] |\n"
    "          [--mon-uncore[=EVTUNCORE]]\n"
    "          [--mon-dev=EVTDEVICES] [--mon-channel=EVTCHANNELS]\n"
#ifdef PQOS_RMID_CUSTOM
    "          [--rmid=RMIDCORES]\n"
    "          [--rmid-channels=RMIDCORES]\n"
#endif
    "       %s [--disable-mon-ipc] [--disable-mon-llc_miss]\n"
    "          [-t SECONDS] [--mon-time=SECONDS]\n"
    "          [-i N] [--mon-interval=N]\n"
    "          [-T] [--mon-top]\n"
    "          [-o FILE] [--mon-file=FILE]\n"
    "          [-u TYPE] [--mon-file-type=TYPE]\n"
    "          [-r] [--mon-reset]\n"
    "          [-P] [--percent-llc]\n"
    "       %s [-e CLASSDEF] [--alloc-class=CLASSDEF]\n"
    "          [-a CLASS2ID] [--alloc-assoc=CLASS2ID]\n"
    "       %s [-R] [--alloc-reset]\n"
    "       %s [-H] [--profile-list] | [-c PROFILE] "
    "[--profile-set=PROFILE]\n"
    "       %s [-f FILE] [--config-file=FILE]\n";

static const char help_printf_long[] =
    "Description:\n"
    "  -h, --help                  help page\n"
    "  -v, --verbose               verbose mode\n"
    "  -V, --super-verbose         super-verbose mode\n"
    "  --version                   show PQoS library version\n"
    "  -s, --show                  show current PQoS configuration\n"
    "  -d, --display               display supported capabilities\n"
    "  -D, --display-verbose       display supported capabilities in verbose "
    "mode\n"
    "  --enum-hybrid-cores[=CORE_LIST]\n"
    "          display asymmetric RDT capabilities for the logical processors\n"
    "          the library enumerated, all of them or selected\n"
    "          (for example 0-3,8,10-12)\n"
    "  -f FILE, --config-file=FILE load commands from selected file.\n"
    "          A line is 'KEY: VALUE'. A long option is a key of its own\n"
    "          name, for example 'dump-domain-id: 0', except the ones\n"
    "          pqos(8) lists, which keep the key they had, under a name\n"
    "          that may differ from the option's (for example\n"
    "          'monitor-cores:' for --mon-core, 'monitor-devs:' for\n"
    "          --mon-dev). --help, --version and --config-file have no key.\n"
    "  -l FILE, --log-file=FILE    log messages into selected file\n"
    "  -e CLASSDEF, --alloc-class=CLASSDEF\n"
    "          define allocation classes.\n"
    "          CLASSDEF format is 'TYPE:ID=DEFINITION;'.\n"
    "          To specify specific resources "
    "'TYPE[@RESOURCE_ID]:ID=DEFINITION;'.\n"
    "          Examples: 'llc:0=0xffff;llc:1=0x00ff;llc@0-1:2=0xff00',\n"
    "                    'llc:0d=0xfff;llc:0c=0xfff00',\n"
    "                    'l2:2=0x3f;l2@2:1=0xf',\n"
    "                    'l2:2d=0xf;l2:2c=0xc',\n"
    "                    'mba:1=30;mba@1:3=80',\n"
    "                    'mba_max:1=4000;mba_max@1:3=6000'.\n"
    "  -a CLASS2ID, --alloc-assoc=CLASS2ID\n"
    "          associate cores/tasks with an allocation class.\n"
    "          CLASS2ID format is 'TYPE:ID=CORE_LIST/TASK_LIST'.\n"
    "          Example 'clos:0=0,2,4,6-10;llc:1=1',\n"
    "          Example 'llc:0=0,2,4,6-10;llc:1=1'.\n"
    "          Example 'core:0=0,2,4,6-10;core:1=1'.\n"
    "          Example 'pid:0=3543,7643,4556;pid:1=7644'.\n"
    "  -R [CONFIG[,CONFIG]], --alloc-reset[=CONFIG[,CONFIG]]\n"
    "          reset allocation configuration (L2/L3 CAT & MBA)\n"
    "          CONFIG can be: l3cdp-on, l3cdp-off, l3cdp-any,\n"
    "                         l2cdp-on, l2cdp-off, l2cdp-any,\n"
    "                         mbaCtrl-on, mbaCtrl-off, mbaCtrl-any\n"
    "                         l3iordt-on, l3iordt-off, l3iordt-any,\n"
    "                         mba40-on, mba40-off, mba40-any\n"
    "          (default l3cdp-any,l2cdp-any,mbaCtrl-any).\n"
    "  -m EVTCORES, --mon-core=EVTCORES\n"
    "          select cores and events for monitoring.\n"
    "          EVTCORES format is 'EVENT:CORE_LIST'.\n"
    "          EVENT is one of the following:\n"
    "              all - all default classic events\n"
    "                    (AET telemetry must be requested explicitly)\n"
    "              llc - Last Level Cache Occupancy\n"
    "              mbl - Memory Bandwidth Local\n"
    "              mbt - Memory Bandwidth Total\n"
    "              mbr - Memory Bandwidth Remote\n"
    "              llc_ref - LLC references event\n"
    "              cr_en - Core Energy (OS interface only)\n"
    "              act   - Activity Counter (OS interface only)\n"
    "              pow   - Power (delta core energy / interval, OS interface "
    "only)\n"
    "              aet   - Alias for cr_en+act+pow (OS interface only)\n"
    "          Example: \"all:0,2,4-10;llc:1,3;mbr:11-12\".\n"
    "          Cores can be grouped by enclosing them in square brackets,\n"
    "          example: \"llc:[0-3];all:[4,5,6];mbr:[0-3],7,8\".\n"
    "          AET telemetry examples (OS interface only):\n"
    "            'cr_en:0-3'    monitor core energy telemetry on cores 0-3\n"
    "            'act:0-3'      monitor activity telemetry on cores 0-3\n"
    "            'aet:0-3'      monitor core energy, activity and power on\n"
    "                           cores 0-3\n"
    "          Example commands:\n"
    "            pqos --iface=os -m cr_en:0-3\n"
    "            pqos --iface=os -m act:0-3\n"
    "            pqos --iface=os -m aet:0-3\n"
#ifdef PQOS_RMID_CUSTOM
    "  --rmid=RMIDCORES\n"
    "          assign RMID for cores\n"
    "          RMIDCORES format is 'RMID_NUMBER=CORE_LIST'\n"
    "          Example \"10=0,2,4;11=1,3,5 \"\n"
    "  --rmid-channels=RMIDCHANNELS\n"
    "          assign RMID for channels\n"
    "          RMIDCHANNELS format is 'RMID_NUMBER=CHANNEL_LIST'\n"
#endif
    "  --disable-mon-ipc\n"
    "          Disable IPC monitoring\n"
    "  --disable-mon-llc_miss\n"
    "          Disable LLC misses monitoring\n"
    "  -p [EVTPIDS], --mon-pid[=EVTPIDS]\n"
    "          select top 10 most active (CPU utilizing) process ids to "
    "monitor\n"
    "          or select process ids and events to monitor.\n"
    "          EVTPIDS format is 'EVENT:PID_LIST'.\n"
    "          Examples: 'llc:22,25673' or 'all:892,4588-4592'\n"
    "          Process's IDs can be grouped by enclosing them in square "
    "brackets,\n"
    "          Examples: 'llc:[22,25673]' or 'all:892,[4588-4592]'\n"
    "          Note:\n"
    "               Requires Linux and kernel versions 4.10 and newer.\n"
    "               The -I option must be used for PID monitoring.\n"
    "               Processes and cores cannot be monitored together.\n"
    "  --mon-dev=EVTDEVICES\n"
    "          select I/O RDT devices and events for monitoring.\n"
    "          EVTDEVICES format is 'EVENT:DEVICE_LIST'.\n"
    "          Example: \"all:0000:0010:04.0@1;io-llc:0000:0010:05.0\".\n"
    "  --mon-channel=EVTCHANNELS\n"
    "          select I/O RDT channels and events for monitoring.\n"
    "          EVTCHANNELS format is 'EVENT:CHANNEL_LIST'.\n"
    "          Channels can be grouped by enclosing them in square brackets.\n"
    "  --mon-uncore[=EVTUNCORE]\n"
    "          select sockets and uncore events for monitoring.\n"
    "          Example: all:0.\n"
    "          EVTUNCORE format is 'EVENT:SOCKET_LIST'.\n"
    "          Socket's IDs can be grouped by enclosing them in square "
    "brackets\n"
    "  -P, --percent-llc\n"
    "         Displays LLC as percentage value (by default LLC is displayed\n"
    "         in kilobytes if this parameter is not used)\n"
    "  -o FILE, --mon-file=FILE    output monitored data in a FILE\n"
    "  -u TYPE, --mon-file-type=TYPE\n"
    "          select output file format type for monitored data.\n"
    "          TYPE is one of: text (default), xml or csv.\n"
    "  -i N, --mon-interval=N      set sampling interval to Nx100ms,\n"
    "                              default 10 = 10 x 100ms = 1s.\n"
    "  -T, --mon-top               top like monitoring output\n"
    "  -t SECONDS, --mon-time=SECONDS\n"
    "          set monitoring time in seconds. Use 'inf' or 'infinite'\n"
    "          for infinite monitoring. CTRL+C stops monitoring.\n"
    "  -r [CONFIG], --mon-reset[=CONFIG]\n"
    "          reset monitoring configuration, claim all RMID's\n"
    "          CONFIG can be: l3iordt-on, l3iordt-off, l3iordt-any\n"
    "                         snc-local, snc-total, snc-any\n"
    "  -H, --profile-list          list supported allocation profiles\n"
    "  -c PROFILE, --profile-set=PROFILE\n"
    "          select a PROFILE of predefined allocation classes.\n"
    "          Use -H to list available profiles.\n"
    "  -I, --iface-os\n"
    "          set the library interface to use the kernel\n"
    "          implementation (equivalent to --iface=os). When neither\n"
    "          -I nor --iface is given, the tool now infers the\n"
    "          interface automatically from the other options on the\n"
    "          command line (preference order: mmio > msr > os).\n"
    "  --iface=INTERFACE\n"
    "          override the auto-detected library interface.\n"
    "          INTERFACE can be set to either 'auto', 'msr', 'os' or\n"
    "          'mmio'. With 'auto' (or when --iface is omitted) the\n"
    "          interface is selected automatically from the requested\n"
    "          options. If the supplied options imply two incompatible\n"
    "          interfaces, the tool fails with a clear error.\n"
    "          The auto-detection rules are:\n"
    "                  1) Options that only work under MMIO (e.g.\n"
    "                     --print-mem-regions, --print-topology, --dump,\n"
    "                     --alloc-domain-id, --alloc-mem-regions, ...)\n"
    "                     force the MMIO interface.\n"
    "                  2) -p / --mon-pid (and PID-based --alloc-assoc)\n"
    "                     force the OS interface.\n"
    "                  3) --mon-channel, --mon-dev, --rmid and\n"
    "                     --rmid-channels restrict the choice to\n"
    "                     MSR or MMIO.\n"
    "                  4) --print-io-devs and --print-io-dev restrict\n"
    "                     the choice to MSR or MMIO.\n"
    "                  5) -m/--mon-uncore events cr_en, act, pow and aet\n"
    "                     restrict the choice to OS.\n"
    "                  6) -R / --alloc-reset values cdp-on/off and\n"
    "                     l2cdp-on/off / l3cdp-on/off restrict the\n"
    "                     choice to MSR or OS.\n"
    "                  7) -r / --mon-reset values l3iordt-on/off and\n"
    "                     -R / --alloc-reset values l3iordt-on/off\n"
    "                     restrict the choice to MSR or MMIO.\n"
    "                  8) When several interfaces remain valid the\n"
    "                     preference order is mmio > msr > os.\n"
    "                  9) When no option constrains the interface the\n"
    "                     library's own auto-detection is used:\n"
    "                       a) Takes RDT_IFACE environment variable\n"
    "                          into account if it is set\n"
    "                       b) Selects MMIO interface if supported\n"
    "                          (ERDT and MRRM ACPI tables present)\n"
    "                       c) Selects OS interface if the kernel\n"
    "                          interface is supported\n"
    "                       d) Selects MSR interface otherwise\n\n"
    "---------------- MMIO interface help section ----------------\n"
    "-------------------  Detect capabilities --------------------\n"
    "  --print-mem-regions         print memory regions, the ranges that make\n"
    "                              them up, what SRAT, HMAT and CEDT say "
    "about\n"
    "                              each one, and which CXL devices the\n"
    "                              operating system has mapped into them\n"
    "  Example:\n"
    "      pqos --iface=mmio --print-mem-regions\n\n"
    "  --print-topology            print available topology\n"
    "  Example:\n"
    "      pqos --iface=mmio --print-topology\n\n"
    "-------------------  Monitoring options --------------------\n"
    "  No options. Monitor all memory regions\n"
    "  Example:\n"
    "      pqos --iface=mmio -m all:0-5\n\n"
    "  --mon-mem-regions=REGIONS  monitor selected memory regions\n"
    "  REGIONS format is comma-separated list.\n"
    "  Examples:\n"
    "      pqos --iface=mmio --mon-mem-regions=0 -m all:0-5\n"
    "      pqos --iface=mmio --mon-mem-regions=3,2 -m all:0-5\n\n"
    "-------------------  Allocation options --------------------\n"
    "  --alloc-domain-id=DOMAINS domains to apply settings\n"
    "  DOMAINS format is a comma-separated list or range.\n"
    "  --alloc-mem-regions=REGIONS memory regions to apply settings\n"
    "  REGIONS format is a range or a single domain.\n"
    "  --alloc-min-bw (optional) apply settings to min bandwidth\n"
    "  --alloc-max-bw (optional) apply settings to max bandwidth\n"
    "  --alloc-opt-bw (optional) apply settings to optimal bandwidth\n"
    "  General MMIO MBA command format:\n"
    "  pqos --iface=mmio --alloc-domain-id=DOMAINS "
    "--alloc-mem-regions=REGIONS\n"
    "       [--alloc-min-bw] [--alloc-max-bw] [--alloc-opt-bw] -e "
    "\"CLASSDEF\"\n"
    "  CLASSDEF format is 'mba:CLOS_ID=VALUE;'\n"
    "  VALUE is in range 0x1 through the domain's MBA BW Control Window\n"
    "  Range, which --print-topology shows (0x1FF where it shows 0), and\n"
    "  0x1FF at the most: the Intel RDT arch specification defines the\n"
    "  bandwidth control fields as 9 bits wide. 0 is reserved by the tool to\n"
    "  mean \"no limit requested\" and is rejected.\n"
    "  Note: the effective VALUE granularity could vary depending on the\n"
    "        platform.\n"
    "  Examples:\n"
    "      1. The CLOS 1 and CLOS 2 in domain 0 are set to 0x50 and 0x70 for "
    "memory region 0.\n"
    "         pqos --iface=mmio --alloc-domain-id=0 --alloc-mem-regions=0 -e "
    "\"mba:1=0x50;mba:2=0x70;\"\n"
    "      2. The CLOS 1 and CLOS 2 in domains 0,1,2,3 are set to 0x50 and "
    "0x70 for memory region 3.\n"
    "         pqos --iface=mmio --alloc-domain-id=0,1,2,3 "
    "--alloc-mem-regions=3 -e \"mba:1=0x50;mba:2=0x70;\"\n"
    "      3. The CLOS 1 and CLOS 2 in domains 0,1,2,3 are set to 0x50 and "
    "0x70 "
    "for memory region 1.\n"
    "         Only the minimum bandwidth control type is applied.\n"
    "         pqos --iface=mmio --alloc-domain-id=0-3 --alloc-mem-regions=1 "
    "--alloc-min-bw -e \"mba:1=0x50;mba:2=0x70;\"\n"
    "      4. The CLOS1 MBA is set to value 80 in domains 4 and 5.\n"
    "         The CLOS2 MBA is set to value 64 in domains 4 and 5.\n"
    "         The CLOS3 MBA is set to value 85 in domains 4 and 5.\n"
    "         This is applicable to all bandwidth control types (min, max, and "
    "opt) in memory region 1.\n"
    "         pqos --iface=mmio --alloc-domain-id=4-5 --alloc-mem-regions=1 "
    "--alloc-min-bw --alloc-max-bw\n"
    "         --alloc-opt-bw -e \"mba:1=80;mba:2=64;mba:3=85\"\n"
    "      5. Use multiple domain-ids and memory regions\n"
    "         pqos --iface=mmio --alloc-domain-id=0-4 --alloc-mem-regions=0-3 "
    "-e \"mba:1=0x50;mba:2=0x70;\"\n\n"
    "----------------  IORDT Allocation options -----------------\n"
    "  --alloc-domain-id=DOMAINS domains to apply settings\n"
    "  DOMAINS format is a comma-separated list or range.\n"
    "  General MMIO IORDT allocation command format:\n"
    "  pqos --iface=mmio --alloc-domain-id=DOMAINS -e \"CLASSDEF\"\n"
    "  CLASSDEF format is 'llc:CLOS_ID=VALUE;'\n"
    "  Example:\n"
    "      Allocates channel 0x30000 to CLOS1 in domain 16 and allocates cache "
    "ways to CLOS1.\n"
    "      pqos --iface=mmio -R l3iordt-on\n"
    "      pqos --iface=mmio -a \"channel:1=0x30000;\"\n"
    "      pqos --iface=mmio --alloc-domain-id=16 -e \"llc:1=0xdeadbeef;\"\n"
    "      pqos --iface=mmio --alloc-domain-id=16,17 -e "
    "\"llc:15=0xdeadbeef;\"\n\n"
    "----------------  IORDT Monitoring options -----------------\n"
    "  --mon-channel=CHANNEL a channel to monitor\n"
    "  CHANNEL format is \"mon_type: channel_id\"\n"
    "  mon_type is one of the following:\n"
    "      all - all default events\n"
    "      io-llc - I/O Last Level Cache Occupancy\n"
    "      iot - I/O Total\n"
    "      iom - I/O Miss\n"
    "      llc - Last Level Cache Occupancy (MSR and OS interfaces only,\n"
    "            use io-llc with the MMIO interface)\n"
    "  General MMIO IORDT monitoring command format:\n"
    "  pqos --iface=mmio --mon-channel=CHANNEL\n"
    "  Example:\n"
    "      pqos --iface=mmio -r l3iordt-on\n"
    "      pqos --iface=mmio --mon-channel=\"all:0x30000\"\n"
    "      pqos --iface=mmio "
    "--mon-channel=\"io-llc:0x30000;iot:0x30000;iom:0x30000\"\n"
    "--------------- IORDT dev exploring options ---------------\n"
    "  --print-io-devs   print all IORDT devices\n"
    "  Example:\n"
    "      pqos --iface=mmio --print-io-devs\n"
    "  --print-io-dev=DEV print specific IORDT device\n"
    "  DEV format is DOMAIN:BUS:DEVICE.FUNCTION\n"
    "      DOMAIN is the PCI domain number in hexadecimal\n"
    "      BUS is the PCI bus number in hexadecimal\n"
    "      DEVICE is the PCI device number in hexadecimal\n"
    "      FUNCTION is the PCI function number in hexadecimal\n"
    "  Example:\n"
    "      pqos --iface=mmio --print-io-dev=0000:90:00.0\n\n"
    "------------------- Dump MMIO registers --------------------\n"
    "  --print-dump-info   print all available MMIO spaces\n"
    "  Example:\n"
    "      pqos --iface=mmio --print-dump-info\n"
    "  --dump print dump for a specific MMIO space\n"
    "    --dump-domain-id=DOMAIN domain to dump\n"
    "    DOMAIN format is a RDT domain number.\n"
    "    --space=SPACE MMIO space to dump\n"
    "    SPACE format is a name of the MMIO space to dump.\n"
    "        SPACE := cmrc | mmrc | marc-opt | marc-min | marc-max | cmrd | "
    "ibrd | card\n"
    "    --width=WIDTH (optional) width in bits of a single dump entry\n"
    "        WIDTH := 8 | 64 (default 64)\n"
    "    --offset=OFFSET (optional) number of entries to skip from the start\n"
    "                    of the space\n"
    "    --length=LENGTH (optional) number of entries to dump, 0 or omitted\n"
    "                    dumps up to the end of the space\n"
    "    Note: --offset and --length are counted in --width sized entries,\n"
    "          not in bytes.\n"
    "    --binary (optional) dump in binary format\n"
    "    --le (optional) dump in little-endian format\n"
    "  Example:\n"
    "      pqos --iface=mmio --dump --dump-domain-id=0 --space=cmrc --offset=0 "
    "--length=10 --width=8 --binary --le\n"
    "  --dump-rmid-regs print RMID registers for selected RMIDs\n"
    "    --dump-rmid-domain-ids=DOMAIN domain to dump\n"
    "    DOMAIN format is a RDT domain number.\n"
    "    --dump-rmid-type=TYPE type of RMID registers to dump\n"
    "    TYPE format is a name of the RMID register type to dump.\n"
    "        TYPE := mbm | l3 | io-l3 | io-total | io-miss\n"
    "    --dump-rmid-mem-regions=REGIONS (optional) memory regions to dump\n"
    "    REGIONS format is a range or a single domain.\n"
    "    --dump-rmids=RMIDS (optional) RMIDs to dump\n"
    "    RMIDS format is a comma-separated list or range.\n"
    "  Example:\n"
    "      pqos --iface=mmio --dump-rmid-regs --dump-rmids=0 "
    "--dump-rmid-domain-ids=0 --dump-rmid-mem-regions=0 "
    "--dump-rmid-type=l3\n\n";

/* clang-format on */

/**
 * @brief Displays help information
 *
 * @param is_long print long help version or a short one
 *
 */
static void
print_help(const int is_long)
{
        printf(help_printf_short, m_cmd_name, m_cmd_name, m_cmd_name,
               m_cmd_name, m_cmd_name, m_cmd_name, m_cmd_name, m_cmd_name,
               m_cmd_name, m_cmd_name, m_cmd_name);
        if (is_long)
                printf("%s", help_printf_long);
}

/**
 * @brief Displays PQoS tool version
 */
static void
print_tool_version(void)
{
        int major = PQOS_VERSION / 10000;
        int minor = (PQOS_VERSION % 10000) / 100;
        int patch = PQOS_VERSION % 100;

        printf("PQoS Tool version: %d.%d.%d\n", major, minor, patch);
}

/**
 * @brief Displays PQoS library version
 *
 * @param [in] p_cap platform capabilities
 */
static void
print_lib_version(const struct pqos_cap *p_cap)
{
        int major = p_cap->version / 10000;
        int minor = (p_cap->version % 10000) / 100;
        int patch = p_cap->version % 100;

        printf("PQoS Library version: %d.%d.%d\n", major, minor, patch);
}

#ifdef PQOS_RMID_CUSTOM
#define OPTION_RMID          1000
#define OPTION_RMID_CHANNELS 1001
#endif
#define OPTION_DISABLE_MON_IPC       1002
#define OPTION_DISABLE_MON_LLC_MISS  1003
#define OPTION_VERSION               1004
#define OPTION_INTERFACE             1005
#define OPTION_MON_UNCORE            1006
#define OPTION_MON_DEVS              1007
#define OPTION_MON_CHANNELS          1008
#define OPTION_PRINT_MEM_REGIONS     1009
#define OPTION_PRINT_TOPOLOGY        1010
#define OPTION_MON_MEM_REGIONS       1011
#define OPTION_ALLOC_MEM_REGIONS     1012
#define OPTION_ALLOC_OPT_BW          1013
#define OPTION_ALLOC_MIN_BW          1014
#define OPTION_ALLOC_MAX_BW          1015
#define OPTION_ALLOC_DOMAIN_ID       1016
#define OPTION_PRINT_DUMP_INFO       1017
#define OPTION_DUMP                  1018
#define OPTION_DUMP_SOCKET           1019
#define OPTION_DUMP_DOMAIN_ID        1020
#define OPTION_DUMP_SPACE            1021
#define OPTION_DUMP_OFFSET           1022
#define OPTION_DUMP_LENGTH           1023
#define OPTION_DUMP_WIDTH            1024
#define OPTION_DUMP_BINARY           1025
#define OPTION_DUMP_LE               1026
#define OPTION_DUMP_RMID_REGS        1027
#define OPTION_DUMP_RMIDS            1028
#define OPTION_DUMP_RMID_DOMAIN_IDS  1029
#define OPTION_DUMP_RMID_MEM_REGIONS 1030
#define OPTION_DUMP_RMID_TYPE        1031
#define OPTION_DUMP_RMID_BINARY      1032
#define OPTION_DUMP_RMID_UPSCALING   1033
#define OPTION_PRINT_IO_DEVS         1034
#define OPTION_PRINT_IO_DEV          1035
#define OPTION_ENUM_HYBRID_CORES     1036

static struct option long_cmd_opts[] = {
    /* clang-format off */
    {"help",                  no_argument,       0, 'h'},
    {"log-file",              required_argument, 0, 'l'},
    {"config-file",           required_argument, 0, 'f'},
    {"show",                  no_argument,       0, 's'},
    {"display",               no_argument,       0, 'd'},
    {"display-verbose",       no_argument,       0, 'D'},
    {"profile-list",          no_argument,       0, 'H'},
    {"profile-set",           required_argument, 0, 'c'},
    {"mon-interval",          required_argument, 0, 'i'},
    {"mon-pid",               required_argument, 0, 'p'},
    {"mon-core",              required_argument, 0, 'm'},
    {"mon-uncore",            optional_argument, 0, OPTION_MON_UNCORE},
    {"mon-dev",               required_argument, 0, OPTION_MON_DEVS},
    {"mon-channel",           required_argument, 0, OPTION_MON_CHANNELS},
    {"mon-time",              required_argument, 0, 't'},
    {"mon-top",               no_argument,       0, 'T'},
    {"mon-file",              required_argument, 0, 'o'},
    {"mon-file-type",         required_argument, 0, 'u'},
    {"mon-reset",             optional_argument, 0, 'r'},
    {"disable-mon-ipc",       no_argument,       0, OPTION_DISABLE_MON_IPC},
    {"disable-mon-llc_miss",  no_argument,       0,
                                              OPTION_DISABLE_MON_LLC_MISS},
    {"alloc-class",           required_argument, 0, 'e'},
    {"alloc-reset",           required_argument, 0, 'R'},
    {"alloc-assoc",           required_argument, 0, 'a'},
    {"verbose",               no_argument,       0, 'v'},
    {"super-verbose",         no_argument,       0, 'V'},
    {"iface-os",              no_argument,       0, 'I'},
    {"iface",                 required_argument, 0, OPTION_INTERFACE},
    {"percent-llc",           no_argument,       0, 'P'},
    {"version",               no_argument,       0, OPTION_VERSION},
#ifdef PQOS_RMID_CUSTOM
    {"rmid",                  required_argument, 0, OPTION_RMID},
    {"rmid-channels",         required_argument, 0, OPTION_RMID_CHANNELS},
#endif
    {"print-mem-regions",     no_argument,       0, OPTION_PRINT_MEM_REGIONS},
    {"print-topology",        no_argument,       0, OPTION_PRINT_TOPOLOGY},
    {"mon-mem-regions",       required_argument, 0, OPTION_MON_MEM_REGIONS},
    {"alloc-mem-regions",     required_argument, 0, OPTION_ALLOC_MEM_REGIONS},
    {"alloc-opt-bw",          no_argument,       0, OPTION_ALLOC_OPT_BW},
    {"alloc-min-bw",          no_argument,       0, OPTION_ALLOC_MIN_BW},
    {"alloc-max-bw",          no_argument,       0, OPTION_ALLOC_MAX_BW},
    {"alloc-domain-id",       required_argument, 0, OPTION_ALLOC_DOMAIN_ID},
    {"print-dump-info",       no_argument,       0, OPTION_PRINT_DUMP_INFO},
    {"dump",                  no_argument,       0, OPTION_DUMP},
    {"socket",                required_argument, 0, OPTION_DUMP_SOCKET},
    {"dump-domain-id",        required_argument, 0, OPTION_DUMP_DOMAIN_ID},
    {"space",                 required_argument, 0, OPTION_DUMP_SPACE},
    {"offset",                required_argument, 0, OPTION_DUMP_OFFSET},
    {"length",                required_argument, 0, OPTION_DUMP_LENGTH},
    {"width",                 required_argument, 0, OPTION_DUMP_WIDTH},
    {"binary",                no_argument,       0, OPTION_DUMP_BINARY},
    {"le",                    no_argument,       0, OPTION_DUMP_LE},
    {"dump-rmid-regs",        no_argument,       0, OPTION_DUMP_RMID_REGS},
    {"dump-rmids",            required_argument, 0, OPTION_DUMP_RMIDS},
    {"dump-rmid-domain-ids",  required_argument, 0,
                                              OPTION_DUMP_RMID_DOMAIN_IDS},
    {"dump-rmid-mem-regions", required_argument, 0,
                                              OPTION_DUMP_RMID_MEM_REGIONS},
    {"dump-rmid-type",        required_argument, 0, OPTION_DUMP_RMID_TYPE},
    {"dump-rmid-binary",      no_argument,       0, OPTION_DUMP_RMID_BINARY},
    {"dump-rmid-upscaling",   no_argument,       0, OPTION_DUMP_RMID_UPSCALING},
    {"print-io-devs",         no_argument,       0, OPTION_PRINT_IO_DEVS},
    {"print-io-dev",          required_argument, 0, OPTION_PRINT_IO_DEV},
    {"enum-hybrid-cores",     optional_argument, 0,
                                              OPTION_ENUM_HYBRID_CORES},
    {0, 0, 0, 0} /* end */
    /* clang-format on */
};

/**
 * The command modes that print what they were asked for and exit, each next to
 * the flag the parser sets for it. Every one of them returns, or jumps to
 * allocation_exit, from above the point where an allocation is applied, so
 * naming them once here is what lets a command line that asks for both be
 * reported, and is the one place a print option added later has to be listed.
 */
static const struct {
        const char *name;    /**< as it is written on the command line */
        const int *selected; /**< non-zero once the option has been parsed */
} print_and_exit_options[] = {{"-H/--profile-list", &sel_profile_list},
                              {"-s/--show", &sel_show_allocation_config},
                              {"-d/--display", &sel_display},
                              {"-D/--display-verbose", &sel_display_verbose},
                              {"--version", &sel_print_version},
                              {"--print-mem-regions", &sel_print_mem_regions},
                              {"--print-topology", &sel_print_topology},
                              {"--print-dump-info", &sel_print_dump_info},
                              {"--dump", &sel_dump},
                              {"--dump-rmid-regs", &sel_dump_rmid_regs},
                              {"--print-io-devs", &sel_print_io_devs},
                              {"--print-io-dev", &sel_print_io_dev},
                              {"--enum-hybrid-cores", &sel_enum_hybrid_cores}};

/** Options that carry out a reset, with the name to report them by. The
 *  enumeration below exits before either is reached
 */
static const struct {
        const char *name;
        int *selected;
} reset_options[] = {{"-R/--alloc-reset", &sel_reset_alloc},
                     {"-r/--mon-reset", &sel_mon_reset}};

/**
 * @brief Refuse a command line that asks the read-only enumeration to reset
 *
 * --enum-hybrid-cores reads CPUID and exits before the library is initialized,
 * which is what keeps it from touching the platform's configuration - so it
 * exits above both reset handlers, and a reset asked for on the same command
 * line was silently discarded: the enumeration printed, the tool exited 0, and
 * the reset the user asked for never happened.
 *
 * Refused rather than carried out, because carrying it out is what this mode
 * promises not to do. The allocation side of the same question is
 * check_print_and_exit_options(), which this mode is registered with.
 *
 * @return Operation status
 * @retval 0 the command line does not ask for both
 * @retval -1 it does, and it was reported
 */
static int
check_read_only_print_options(void)
{
        unsigned i;

        if (sel_enum_hybrid_cores == 0)
                return 0;

        for (i = 0; i < DIM(reset_options); i++) {
                if (*reset_options[i].selected == 0)
                        continue;

                fprintf(stderr,
                        "--enum-hybrid-cores reads CPUID and exits before the "
                        "library is initialized, so the %s given with it would "
                        "be dropped. Ask for the reset with a command of its "
                        "own, then print!\n",
                        reset_options[i].name);
                return -1;
        }

        return 0;
}

/**
 * @brief Refuse a command line that both prints and allocates
 *
 * A mode that prints and exits does so before alloc_apply() and
 * profile_l3ca_apply() are reached, so the allocation on the same command line
 * was carried all the way to a return that never reads it: the tool printed the
 * configuration it was asked for, exited 0, and left the class definitions,
 * the associations or the profile unapplied without a word about it.
 *
 * Called with the other command line checks, before anything is reset, printed
 * or applied and before the library is up, so such a command line is refused
 * without a side effect. Both sides are named, since the command line has to be
 * split in two to do what it was asking for.
 *
 * @return Operation status
 * @retval 0 the command line does not ask for both
 * @retval -1 it does, and it was reported
 */
static int
check_print_and_exit_options(void)
{
        const char *printing = NULL;
        const char *allocating = alloc_requested_option();
        unsigned i;

        for (i = 0; i < DIM(print_and_exit_options); i++)
                if (*print_and_exit_options[i].selected != 0) {
                        printing = print_and_exit_options[i].name;
                        break;
                }

        if (allocating == NULL && sel_allocation_profile != NULL)
                allocating = "-c/--profile-set";

        if (printing == NULL || allocating == NULL)
                return 0;

        printf("%s prints and exits before an allocation is applied, so the "
               "%s given with it would be dropped. Apply the allocation with a "
               "command of its own, then print!\n",
               printing, allocating);

        return -1;
}

/**
 * @brief Tells whether the value getopt gave an option was the word after it
 *
 * An option that takes a value, given one that begins with a dash, has most
 * likely been handed the next switch: "-R -s" reads as -R with the value
 * "-s". The caller then rewinds optind so that getopt sees the switch. That
 * is right only when the value was its own word. Attached to the option, as
 * in "-R-" or "--alloc-reset=-", the value is part of the word getopt has
 * just consumed, and rewinding to that word makes getopt return the same
 * option with the same value without end.
 *
 * @param [in] argv the argument vector getopt is walking
 *
 * @return 1 when optarg is the whole of the word before optind, 0 otherwise
 */
static int
optarg_is_next_word(char **argv)
{
        return optarg != NULL && optarg == argv[optind - 1];
}

/**
 * @brief Has SIGPIPE ignored from the library's initialisation on
 *
 * pqos_init() writes the library's log, on stdout unless -l named a file, and
 * from then on the process holds the library's lock and what the library has
 * taken. At its default action, SIGPIPE ended the process at a write to a pipe
 * whose reader had gone, before its clean-up, with the lock file left behind.
 * Ignored, it leaves such a write to fail with EPIPE: log_write() keeps the
 * first failure of the library's log, the monitoring loop records its own
 * output's, and log_check() and stdout_check() say the others' at the end.
 *
 * @return Operational status
 * @retval 0 on success
 * @retval -1 if SIGPIPE could not be ignored, which is said
 */
static int
ignore_sigpipe(void)
{
        struct sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_IGN;
        sigemptyset(&sa.sa_mask);
        if (sigaction(SIGPIPE, &sa, NULL) == 0)
                return 0;
        fprintf(stderr, "Failed to ignore SIGPIPE: %s\n", strerror(errno));
        return -1;
}

/**
 * @brief Says a write to stdout that failed, outside monitoring
 *
 * With SIGPIPE ignored, a write to a pipe whose reader has gone fails rather
 * than ending the process, so stdout is flushed and its error indicator looked
 * at, once, at the end. A monitoring run checks its own output, and stdout
 * where that is a file, and monitor_flush() says what failed.
 *
 * @return Operational status
 * @retval 0 on success
 * @retval -1 if a write to stdout failed, which is said on stderr
 */
static int
stdout_check(void)
{
        int err = 0;

        if (fflush(stdout) != 0)
                err = errno;
        else if (!ferror(stdout))
                return 0;
        /* what a write failed with is not known where the stream's error
         * indicator is all that is left of it
         */
        fprintf(stderr, "Failed to write standard output%s%s\n",
                err != 0 ? ": " : "", err != 0 ? strerror(err) : "");
        return -1;
}

/**
 * The descriptor of the library's log, stdout unless -l named a file, and the
 * first failure of a write to it: an errno, -1 for a write that wrote less than
 * it was given, or 0 while every write has worked
 */
static int m_log_fd = -1;
static int m_log_failed;

/**
 * @brief Writes a message of the library's log to its descriptor
 *
 * The library is given this in place of the descriptor, and hands it the bytes
 * it would have written there. Written by the library, a write that failed was
 * said on stderr, inside the API that was logging and with its lock held, and
 * left the exit status as it was: with SIGPIPE ignored, a log on stdout whose
 * reader had gone was lost with the session exiting 0, as stdout's error
 * indicator does not see a write to its descriptor. The first failure is kept
 * here instead, for log_check() to say once the library is finalised.
 *
 * @param [in] context unused
 * @param [in] size length of \a message
 * @param [in] message what to write
 */
static void
log_write(void *context, const size_t size, const char *message)
{
        const ssize_t written = write(m_log_fd, message, size);
        int none = 0;

        UNUSED_ARG(context);
        if (written >= 0 && (size_t)written == size)
                return;
        (void)__atomic_compare_exchange_n(&m_log_failed, &none,
                                          written < 0 ? errno : -1, 0,
                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

/**
 * @brief Says a write of the library's log that failed
 *
 * @return Operational status
 * @retval 0 on success
 * @retval -1 if a write failed, which is said on stderr
 */
static int
log_check(void)
{
        const int err = __atomic_load_n(&m_log_failed, __ATOMIC_RELAXED);

        if (err == 0)
                return 0;
        /* named as selected: a log file opened with descriptor 1 closed is
         * given that descriptor, and is not standard output
         */
        fprintf(stderr, "Failed to write the log to %s%s%s\n",
                sel_log_file == NULL ? "standard output" : sel_log_file,
                err > 0 ? ": " : "", err > 0 ? strerror(err) : "");
        return -1;
}

int
main(int argc, char **argv)
{
        struct pqos_config cfg;
        const struct pqos_sysconfig *p_sys = NULL;
        const struct pqos_capability *cap_mon = NULL;
        const struct pqos_capability *cap_l3ca = NULL;
        const struct pqos_capability *cap_l2ca = NULL;
        const struct pqos_capability *cap_mba = NULL;
        const struct pqos_capability *cap_smba = NULL;
        unsigned l3cat_id_count, *l3cat_ids = NULL;
        int cmd, ret, exit_val = EXIT_SUCCESS;
        int monitored = 0;
        int opt_index = 0;

        m_cmd_name = argv[0];

        memset(&cfg, 0, sizeof(cfg));
        m_log_fd = -1;
        m_log_failed = 0;

        while ((cmd = getopt_long(argc, argv,
                                  ":Hhf:i:m:Tt:l:o:u:e:c:a:p:sdDr:vVIPR:",
                                  long_cmd_opts, &opt_index)) != -1) {
                switch (cmd) {
                case 'h':
                        print_help(1);
                        return EXIT_SUCCESS;
                case 'H':
                        selfn_profile_list(NULL);
                        break;
                case OPTION_VERSION:
                        selfn_print_version(NULL);
                        break;
                case 'f':
                        if (sel_config_file != NULL) {
                                printf("Only one config file argument is "
                                       "accepted!\n");
                                return EXIT_FAILURE;
                        }
                        if (optarg == NULL)
                                return EXIT_FAILURE;
                        selfn_strdup(&sel_config_file, optarg);
                        parse_config_file(sel_config_file);
                        break;
                case 'i':
                        if (optarg == NULL)
                                return EXIT_FAILURE;
                        selfn_monitor_interval(optarg);
                        break;
                case 'p':
                        if (optarg != NULL && *optarg == '-' &&
                            optarg_is_next_word(argv)) {
                                /**
                                 * Next switch option wrongly assumed to be
                                 * argument to '-p'.
                                 * In order to fix it, we are handling this as
                                 * '-p' without parameters (as it should be)
                                 * to start top-pids monitoring mode.
                                 * Have to rewind \a optind as well.
                                 */
                                selfn_monitor_top_pids();
                                optind--;
                                break;
                        }
                        selfn_monitor_pids(optarg);
                        break;
                case 'P':
                        optfn_percent_llc(NULL);
                        break;
                case 'm':
                        selfn_monitor_cores(optarg);
                        break;
                case OPTION_MON_UNCORE:
                        optfn_mon_uncore(optarg);
                        break;
                case 't':
                        selfn_monitor_time(optarg);
                        break;
                case 'T':
                        selfn_monitor_top_like(NULL);
                        break;
                case 'l':
                        if (optarg == NULL)
                                return EXIT_FAILURE;
                        selfn_log_file(optarg);
                        break;
                case 'o':
                        selfn_monitor_file(optarg);
                        break;
                case 'u':
                        selfn_monitor_file_type(optarg);
                        break;
                case 'e':
                        selfn_allocation_class(optarg);
                        break;
                case 'r':
                        /*
                         * Next switch option wrongly assumed
                         * to be argument to '-r'.
                         */
                        if (optarg != NULL && *optarg == '-' &&
                            optarg_is_next_word(argv)) {
                                selfn_reset_mon(NULL);
                                optind--;
                                break;
                        }
                        selfn_reset_mon(optarg);
                        break;
                case 'R':
                        if (optarg != NULL) {
                                if (*optarg == '-' &&
                                    optarg_is_next_word(argv)) {
                                        /**
                                         * Next switch option wrongly assumed
                                         * to be argument to '-R'.
                                         * Pass NULL as argument to
                                         * '-R' function and rewind \a optind.
                                         */
                                        selfn_reset_alloc(NULL);
                                        optind--;
                                } else {
                                        selfn_reset_alloc(optarg);
                                }
                        } else
                                selfn_reset_alloc(NULL);
                        break;
                case ':':
                        /**
                         * This is handler for missing mandatory argument
                         * (enabled by leading ':' in getopt() argument).
                         * -R and -p are only allowed switch for optional args.
                         * Other switches need to report error.
                         */
                        if (optopt == 'R') {
                                selfn_reset_alloc(NULL);
                        } else if (optopt == 'r') {
                                selfn_reset_mon(NULL);
                        } else if (optopt == 'p') {
                                /**
                                 * Top pids mode - in case of '-I -p' top N
                                 * pids (by CPU usage) will be displayed and
                                 * monitored for cache/mbm/misses
                                 */
                                selfn_monitor_top_pids();
                        } else {
                                fprintf(stderr,
                                        "Option -%c is missing required "
                                        "argument\n",
                                        optopt);
                                return EXIT_FAILURE;
                        }
                        break;
                case 'a':
                        selfn_allocation_assoc(optarg);
                        break;
                case 'c':
                        selfn_allocation_select(optarg);
                        break;
                case 's':
                        selfn_show_allocation(NULL);
                        break;
                case 'd':
                        selfn_display(NULL);
                        break;
                case 'D':
                        selfn_display_verbose(NULL);
                        break;
                case 'v':
                        selfn_verbose_mode(NULL);
                        break;
                case 'V':
                        selfn_super_verbose_mode(NULL);
                        break;
                case 'I':
                        if (sel_interface_selected) {
                                printf("Only single interface selection "
                                       "argument is accepted!\n");
                                return EXIT_FAILURE;
                        }
                        selfn_iface_os(NULL);
                        break;
                case OPTION_INTERFACE:
                        if (sel_interface_selected) {
                                printf("Only single interface selection "
                                       "argument is accepted!\n");
                                return EXIT_FAILURE;
                        }
                        if (optarg == NULL)
                                return EXIT_FAILURE;
                        selfn_iface(optarg);
                        break;
                case OPTION_DISABLE_MON_IPC:
                        selfn_monitor_disable_ipc(NULL);
                        break;
                case OPTION_DISABLE_MON_LLC_MISS:
                        selfn_monitor_disable_llc_miss(NULL);
                        break;
                case OPTION_MON_DEVS:
                        selfn_monitor_devs(optarg);
                        break;
                case OPTION_MON_CHANNELS:
                        selfn_monitor_channels(optarg);
                        break;
                case OPTION_MON_MEM_REGIONS:
                        optfn_mon_mem_regions(optarg);
                        break;
#ifdef PQOS_RMID_CUSTOM
                case OPTION_RMID:
                        selfn_monitor_rmid_cores(optarg);
                        break;
                case OPTION_RMID_CHANNELS:
                        selfn_monitor_rmid_channels(optarg);
                        break;
#endif
                case OPTION_PRINT_MEM_REGIONS:
                        optfn_print_mem_regions(NULL);
                        break;
                case OPTION_PRINT_TOPOLOGY:
                        optfn_print_topology(NULL);
                        break;
                case OPTION_ALLOC_MEM_REGIONS:
                        optfn_alloc_mem_regions(optarg);
                        break;
                case OPTION_ALLOC_OPT_BW:
                        optfn_alloc_opt_bw(NULL);
                        break;
                case OPTION_ALLOC_MIN_BW:
                        optfn_alloc_min_bw(NULL);
                        break;
                case OPTION_ALLOC_MAX_BW:
                        optfn_alloc_max_bw(NULL);
                        break;
                case OPTION_ALLOC_DOMAIN_ID:
                        optfn_alloc_domain_id(optarg);
                        break;
                case OPTION_PRINT_DUMP_INFO:
                        optfn_print_dump_info(NULL);
                        break;
                case OPTION_DUMP:
                        optfn_dump(NULL);
                        break;
                case OPTION_DUMP_SOCKET:
                        optfn_dump_socket(optarg);
                        break;
                case OPTION_DUMP_DOMAIN_ID:
                        optfn_dump_domain_id(optarg);
                        break;
                case OPTION_DUMP_SPACE:
                        optfn_dump_space(optarg);
                        break;
                case OPTION_DUMP_WIDTH:
                        optfn_dump_width(optarg);
                        break;
                case OPTION_DUMP_BINARY:
                        optfn_dump_binary(NULL);
                        break;
                case OPTION_DUMP_LE:
                        optfn_dump_le(NULL);
                        break;
                case OPTION_DUMP_OFFSET:
                        optfn_dump_offset(optarg);
                        break;
                case OPTION_DUMP_LENGTH:
                        optfn_dump_length(optarg);
                        break;
                case OPTION_DUMP_RMID_REGS:
                        optfn_dump_rmid_regs(NULL);
                        break;
                case OPTION_DUMP_RMIDS:
                        optfn_dump_rmids(optarg);
                        break;
                case OPTION_DUMP_RMID_DOMAIN_IDS:
                        optfn_dump_rmid_domain_ids(optarg);
                        break;
                case OPTION_DUMP_RMID_MEM_REGIONS:
                        optfn_dump_rmid_mem_regions(optarg);
                        break;
                case OPTION_DUMP_RMID_TYPE:
                        optfn_dump_rmid_type(optarg);
                        break;
                case OPTION_DUMP_RMID_BINARY:
                        optfn_dump_rmid_binary(NULL);
                        break;
                case OPTION_DUMP_RMID_UPSCALING:
                        optfn_dump_rmid_upscaling(NULL);
                        break;
                case OPTION_PRINT_IO_DEVS:
                        optfn_print_io_devs(NULL);
                        break;
                case OPTION_PRINT_IO_DEV:
                        optfn_print_io_dev(optarg);
                        break;
                case OPTION_ENUM_HYBRID_CORES:
                        /* the list may be the word after the option */
                        if (optarg == NULL && optind < argc &&
                            argv[optind][0] != '-')
                                optarg = argv[optind++];
                        selfn_enum_hybrid_cores(optarg);
                        break;
                default:
                        fprintf(stderr,
                                "Internal error: unsupported option code %d\n",
                                cmd);
                        return EXIT_FAILURE;
                case '?':
                        if (optopt != 0)
                                fprintf(stderr,
                                        "Unknown option '-%c'. Use -h for "
                                        "help.\n",
                                        optopt);
                        else
                                fprintf(stderr,
                                        "Unknown option '%s'. Use -h for "
                                        "help.\n",
                                        optind > 0 && optind <= argc
                                            ? argv[optind - 1]
                                            : "<unknown>");
                        return EXIT_FAILURE;
                }
        }

        /*
         * Resolve the final interface from the per-option constraints
         * accumulated above. This replaces the older ad-hoc check that
         * verified -p/--mon-pid implied OS only: any interface conflict
         * (PID, MMIO-only options, etc.) is now reported by
         * resolve_interface() with a unified error message.
         */
        resolve_interface();

        /*
         * The allocation options are checked here, with the interface, rather
         * than where they are applied: everything below this point either
         * resets the configuration, prints it and exits, or opens the library,
         * so a command line missing its -e has to be rejected first. A profile
         * counts as the class it will become: profile_l3ca_apply() turns it
         * into -e definitions, but only once the library is up.
         */
        if (alloc_check_options(sel_allocation_profile != NULL) != 0)
                return EXIT_FAILURE;

        if (check_print_and_exit_options() != 0)
                return EXIT_FAILURE;

        if (check_read_only_print_options() != 0)
                return EXIT_FAILURE;

        /* The asymmetric capabilities are CPUID's answer and do not depend on
         * an interface, so this mode asks the library for them directly and
         * exits: pqos_init() would open MSR devices, mount resctrl and write a
         * schemata to probe it, and program the monitoring and bandwidth mode
         * on an ERDT platform, none of which reading CPUID needs. It also runs
         * before the library is initialized so that a platform whose interface
         * cannot be brought up still answers what CPUID says.
         */
        if (sel_enum_hybrid_cores) {
                struct pqos_hybrid_capabilities *hybrid = NULL;

                ret = pqos_hybrid_discover(&hybrid);
                if (ret != PQOS_RETVAL_OK) {
                        fprintf(stderr,
                                "Error discovering hybrid capabilities: %s "
                                "(%d)!\n",
                                pqos_retval_to_string(ret), ret);
                        return EXIT_FAILURE;
                }

                exit_val = hybrid_enum_cores(hybrid, sel_hybrid_core_list) == 0
                               ? EXIT_SUCCESS
                               : EXIT_FAILURE;
                pqos_hybrid_free(hybrid);
                free(sel_hybrid_core_list);
                sel_hybrid_core_list = NULL;
                return exit_val;
        }

        /* the profiles are the utility's own, so they are listed without the
         * library and before anything is reset, printed or applied
         */
        if (sel_profile_list) {
                profile_l3ca_list();
                return EXIT_SUCCESS;
        }

        if (ignore_sigpipe() != 0)
                return EXIT_FAILURE;

        cfg.verbose = sel_verbose_mode;
        cfg.interface = sel_interface;
        /**
         * Set up file descriptor for message log
         */
        if (sel_log_file == NULL) {
                m_log_fd = STDOUT_FILENO;
        } else {
                m_log_fd = pqos_open(sel_log_file, O_WRONLY | O_CREAT,
                                     FILE_READ_WRITE);
                if (m_log_fd == -1) {
                        printf("Error opening %s log file: %s!\n", sel_log_file,
                               strerror(errno));
                        exit_val = EXIT_FAILURE;
                        goto error_exit_1;
                }
        }
        /* written through log_write(), which keeps a failure for the exit
         * status
         */
        cfg.fd_log = -1;
        cfg.callback_log = log_write;
        cfg.context_log = NULL;

        if (sel_print_version)
                print_tool_version();

        ret = pqos_init(&cfg);
        if (ret != PQOS_RETVAL_OK) {
                printf("Error initializing PQoS library!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_1;
        }

        ret = pqos_inter_get(&sel_interface);
        if (ret != PQOS_RETVAL_OK) {
                printf("Error retrieving PQoS interface!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_sysconfig_get(&p_sys);
        if (ret != PQOS_RETVAL_OK) {
                printf("Error retrieving PQoS capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        l3cat_ids = pqos_cpu_get_l3cat_ids(p_sys->cpu, &l3cat_id_count);
        if (l3cat_ids == NULL) {
                printf("Error retrieving CPU socket information!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_cap_get_type(p_sys->cap, PQOS_CAP_TYPE_MON, &cap_mon);
        if (ret == PQOS_RETVAL_PARAM) {
                printf("Error retrieving monitoring capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_cap_get_type(p_sys->cap, PQOS_CAP_TYPE_L3CA, &cap_l3ca);
        if (ret == PQOS_RETVAL_PARAM) {
                printf("Error retrieving L3 allocation capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_cap_get_type(p_sys->cap, PQOS_CAP_TYPE_L2CA, &cap_l2ca);
        if (ret == PQOS_RETVAL_PARAM) {
                printf("Error retrieving L2 allocation capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_cap_get_type(p_sys->cap, PQOS_CAP_TYPE_MBA, &cap_mba);
        if (ret == PQOS_RETVAL_PARAM) {
                printf("Error retrieving MB allocation capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        ret = pqos_cap_get_type(p_sys->cap, PQOS_CAP_TYPE_SMBA, &cap_smba);
        if (ret == PQOS_RETVAL_PARAM) {
                printf("Error retrieving SMBA allocation capabilities!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        if (sel_print_version) {
                print_lib_version(p_sys->cap);
                exit_val = EXIT_SUCCESS;
                goto error_exit_2;
        }

        if (sel_mon_reset && cap_mon != NULL) {
                ret = pqos_mon_reset_config(&sel_mon_config);
                if (sel_interface != PQOS_INTER_MSR &&
                    ret == PQOS_RETVAL_RESOURCE) {
                        exit_val = EXIT_FAILURE;
                        printf("Monitoring cannot be reset on systems "
                               "without resctrl monitoring capability. "
                               "Required kernel version 4.14 or newer.\n");
                } else if (ret != PQOS_RETVAL_OK) {
                        exit_val = EXIT_FAILURE;
                        printf("CMT/MBM reset failed!\n");
                } else {
                        printf("CMT/MBM reset successful\n");
                }
        }

        if (sel_reset_alloc) {
                /**
                 * Reset allocation configuration to after-reset state and exit
                 */
                ret = pqos_alloc_reset_config(&sel_alloc_config);
                if (ret != PQOS_RETVAL_OK) {
                        exit_val = EXIT_FAILURE;
                        printf("Allocation reset failed!\n");
                } else
                        printf("Allocation reset successful\n");
        }

        /**
         * Show info about allocation config and exit
         */
        if (sel_show_allocation_config) {
                if (sel_interface == PQOS_INTER_MMIO)
                        print_domain_alloc_config(cap_mon, cap_l3ca, cap_l2ca,
                                                  cap_mba, p_sys);
                else
                        alloc_print_config(cap_mon, cap_l3ca, cap_l2ca, cap_mba,
                                           cap_smba, p_sys, sel_verbose_mode);
                goto allocation_exit;
        }

        if (sel_display || sel_display_verbose) {
                /**
                 * Display info about supported capabilities
                 */
                cap_print_features(p_sys, sel_display_verbose);
                goto allocation_exit;
        }

        if (sel_print_mem_regions) {
                cap_print_mem_regions(p_sys);
                goto allocation_exit;
        }

        if (sel_print_topology) {
                cap_print_topology(p_sys);
                goto allocation_exit;
        }

        if (sel_print_dump_info) {
                if (pqos_print_dump_info(p_sys) != PQOS_RETVAL_OK)
                        exit_val = EXIT_FAILURE;
                goto allocation_exit;
        }

        if (sel_dump) {
                if (dump_mmio_regs(p_sys) != PQOS_RETVAL_OK)
                        exit_val = EXIT_FAILURE;
                goto allocation_exit;
        }

        if (sel_dump_rmid_regs) {
                if (dump_rmid_regs(p_sys) != PQOS_RETVAL_OK)
                        exit_val = EXIT_FAILURE;
                goto allocation_exit;
        }

        if (sel_print_io_devs) {
                if (cap_print_io_devs(p_sys) != PQOS_RETVAL_OK)
                        exit_val = EXIT_FAILURE;
                goto allocation_exit;
        }

        if (sel_print_io_dev) {
                if (cap_print_io_dev(p_sys) != PQOS_RETVAL_OK)
                        exit_val = EXIT_FAILURE;
                goto allocation_exit;
        }

        if (sel_allocation_profile != NULL) {
                if (profile_l3ca_apply(sel_allocation_profile, cap_l3ca) != 0) {
                        exit_val = EXIT_FAILURE;
                        goto error_exit_2;
                }
        }

        ret = alloc_apply(cap_l3ca, cap_l2ca, cap_mba, cap_smba, p_sys->cpu,
                          p_sys->dev);
        switch (ret) {
        case 0: /* nothing to apply */
                break;
        case 1: /* new allocation config applied and all is good */
                goto allocation_exit;
                break;
        case -1: /* something went wrong */
        default:
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
                break;
        }

        /**
         * If -R was present ignore all monitoring related options
         */
        if (sel_reset_alloc)
                goto allocation_exit;

        /**
         * -r performs a monitoring reset and is complete on its own. Do not
         * fall into the monitoring loop unless monitoring was also requested,
         * otherwise the tool blocks on the sampling timer while holding the
         * library lock.
         *
         * cap_mon is part of the condition because the reset above is skipped
         * when monitoring is not detected. In that case fall through to the
         * capability check below so that the command still fails.
         */
        if (sel_mon_reset && cap_mon != NULL && !monitor_requested())
                goto allocation_exit;

        /**
         * Just monitoring option left on the table now
         */
        if (cap_mon == NULL) {
                printf("Monitoring capability not detected!\n");
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }

        if (monitor_setup(p_sys->cpu, cap_mon, p_sys->dev) != 0) {
                exit_val = EXIT_FAILURE;
                goto error_exit_2;
        }
        monitored = 1;
        if (monitor_loop() != 0)
                exit_val = EXIT_FAILURE;
        monitor_stop();

allocation_exit:
error_exit_2:
        ret = pqos_fini();
        ASSERT(ret == PQOS_RETVAL_OK);
        if (ret != PQOS_RETVAL_OK)
                printf("Error shutting down PQoS library!\n");
        /* the end of the monitoring output, which the loop left to be
         * written here, and a write that failed, which it left to be said:
         * a reader that stopped reading can hold the process here, but no
         * longer its groups or the library lock
         */
        if (monitor_flush() != 0)
                exit_val = EXIT_FAILURE;

error_exit_1:
        monitor_cleanup();

        /* what monitoring wrote, monitor_flush() has checked */
        if (!monitored && stdout_check() != 0)
                exit_val = EXIT_FAILURE;

        /* the library's log, which the library is done with: pqos_fini() waits
         * for the messages on their way
         */
        if (log_check() != 0)
                exit_val = EXIT_FAILURE;

        /**
         * Close file descriptor for message log
         */
        if (sel_log_file != NULL && m_log_fd != -1)
                close(m_log_fd);

        /**
         * Free allocated memory
         */
        if (sel_allocation_profile != NULL)
                free(sel_allocation_profile);
        if (sel_log_file != NULL)
                free(sel_log_file);
        if (sel_config_file != NULL)
                free(sel_config_file);
        if (l3cat_ids != NULL)
                free(l3cat_ids);
        return exit_val;
}
