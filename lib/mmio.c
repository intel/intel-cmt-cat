/*
 * BSD LICENSE
 *
 * Copyright(c) 2017-2026 Intel Corporation. All rights reserved.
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
 *
 */

/**
 * @brief implementation of MMIO functions.
 */

#include "mmio.h"

#include "common.h"
#include "log.h"

#include <inttypes.h>
#include <string.h>

/* Helper functions for MMIO data retrieval */

static uint64_t *
_get_clos_addr_by_region(uint64_t *mem,
                         int region_num,
                         unsigned int clos_number)
{
        LOG_INFO("%s(): mem: %p, region_num: %d, clos_number: %u\n", __func__,
                 (const void *)mem, region_num, clos_number);
        return (uint64_t *)((uint8_t *)mem +
                            (region_num / 4) * BYTES_PER_REGION_SET +
                            clos_number * BYTES_PER_CLOS_ENTRY);
}

int
mba_clos_in_block(const struct pqos_erdt_marc *marc,
                  int region_num,
                  unsigned int clos_number)
{
        const uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;
        uint64_t offset;

        if (region_num < 0)
                return 0;

        /* a bank holds 64 classes: a class past them would land on the next
         * bank's registers rather than on one of its own
         */
        if (clos_number >= BYTES_PER_REGION_SET / BYTES_PER_CLOS_ENTRY)
                return 0;

        offset = (uint64_t)(region_num / 4) * BYTES_PER_REGION_SET +
                 (uint64_t)clos_number * BYTES_PER_CLOS_ENTRY;

        return offset + BYTES_PER_CLOS_ENTRY <= size;
}

uint64_t
iol3_ways_mask(const unsigned int num_ways)
{
        if (num_ways >= IOL3_CBM_MAX_WAYS)
                return (1ULL << IOL3_CBM_MAX_WAYS) - 1ULL;

        return (1ULL << num_ways) - 1ULL;
}

int
iol3_cat_aligned(const struct pqos_erdt_card *card)
{
        /* the mapping keeps the base address's offset within its page, and
         * the pages of the block are multiples of the register's size, so
         * the alignment of every register is that of the base plus the offset
         */
        return (card->reg_base_addr + card->cat_reg_offset) %
                   BYTES_PER_CLOS_ENTRY ==
               0;
}

int
iol3_clos_in_block(const struct pqos_erdt_card *card, unsigned int clos_number)
{
        const uint64_t offset = (uint64_t)card->cat_reg_offset +
                                (uint64_t)clos_number * BYTES_PER_CLOS_ENTRY;

        /* a register is accessed as a 64-bit word, so it has to be naturally
         * aligned
         */
        return card->reg_block_size > 0 && iol3_cat_aligned(card) &&
               offset + BYTES_PER_CLOS_ENTRY <= PAGE_SIZE;
}

/**
 * @brief Checks a region and a class against the MARC's register block
 *
 * @param [in] func the accessor, for the message
 * @param [in] marc MARC information
 * @param [in] region_num memory region
 * @param [in] clos_number class of service
 *
 * @return Operation status
 * @retval PQOS_RETVAL_OK the register exists
 * @retval PQOS_RETVAL_ERROR it does not
 */
static int
_mba_clos_check(const char *func,
                const struct pqos_erdt_marc *marc,
                int region_num,
                unsigned int clos_number)
{
        if (region_num < 0 || region_num >= PQOS_MAX_MEM_REGIONS) {
                LOG_ERROR("%s: wrong region number provided: %d. "
                          "Available region numbers are 0 to %d\n",
                          func, region_num, PQOS_MAX_MEM_REGIONS - 1);
                return PQOS_RETVAL_ERROR;
        }

        if (!mba_clos_in_block(marc, region_num, clos_number)) {
                LOG_ERROR("%s: CLOS%u of region %d lies past the MBA register "
                          "block of %u page(s)\n",
                          func, clos_number, region_num, marc->reg_block_size);
                return PQOS_RETVAL_ERROR;
        }

        return PQOS_RETVAL_OK;
}

static int
_get_clos_region_value(uint64_t clos_value, int region_num, unsigned int *value)
{
        LOG_INFO("%s(): clos_value: %#" PRIx64 ", region_num: %d\n", __func__,
                 clos_value, region_num);

        switch (region_num) {
        case 0:
                *value = (unsigned int)(clos_value & MBA_BW_ALL_BR0_MASK);
                break;
        case 1:
                *value = (unsigned int)((clos_value & MBA_BW_ALL_BR1_MASK) >>
                                        MBA_BW_ALL_BR1_SHIFT);
                break;
        case 2:
                *value = (unsigned int)((clos_value & MBA_BW_ALL_BR2_MASK) >>
                                        MBA_BW_ALL_BR2_SHIFT);
                break;
        case 3:
                *value = (unsigned int)((clos_value & MBA_BW_ALL_BR3_MASK) >>
                                        MBA_BW_ALL_BR3_SHIFT);
                break;
        default:
                LOG_ERROR("%s: wrong region number provided: %d. "
                          "Available region numbers are 0 to %d\n",
                          __func__, region_num, PQOS_MAX_MEM_REGIONS - 1);
                return PQOS_RETVAL_ERROR;
        }

        LOG_INFO("%s(): output_value: %u\n", __func__, *value);

        return PQOS_RETVAL_OK;
}

static int
_set_clos_region_value(uint64_t *clos_addr, int region_num, uint64_t value)
{
        uint64_t clos_value = *clos_addr;

        LOG_INFO("%s(): clos addr %p , region_num: %d, value %#" PRIx64 "\n",
                 __func__, (void *)clos_addr, region_num, value);

        switch (region_num) {
        case 0:
                *clos_addr =
                    (uint64_t)((clos_value & MBA_BW_ALL_BR0_RESET_MASK) |
                               value);
                break;
        case 1:
                *clos_addr =
                    (uint64_t)((clos_value & MBA_BW_ALL_BR1_RESET_MASK) |
                               value << MBA_BW_ALL_BR1_SHIFT);
                break;
        case 2:
                *clos_addr =
                    (uint64_t)((clos_value & MBA_BW_ALL_BR2_RESET_MASK) |
                               value << MBA_BW_ALL_BR2_SHIFT);
                break;
        case 3:
                *clos_addr =
                    (uint64_t)((clos_value & MBA_BW_ALL_BR3_RESET_MASK) |
                               value << MBA_BW_ALL_BR3_SHIFT);
                break;
        default:
                LOG_ERROR("%s: wrong region number provided: %d\n", __func__,
                          region_num);
                return PQOS_RETVAL_ERROR;
        }

        LOG_INFO("%s(): output_value %#" PRIx64 "\n", __func__,
                 *(uint64_t *)clos_addr);

        return PQOS_RETVAL_OK;
}

static int
_copy_generic_rmid_range(unsigned int rmid_first,
                         unsigned int rmid_last,
                         uint64_t *register_base_address,
                         uint16_t register_clump_size,
                         uint16_t register_clump_stride,
                         uint16_t register_offset,
                         uint64_t mapped_size,
                         void *rmids_val)
{
        uint64_t rmid_count;
        uint64_t current_rmid;
        uint8_t *output = (uint8_t *)rmids_val;

        LOG_INFO("%s(): rmid_first: %u, rmid_last: %u,"
                 " register_base_address: %p,"
                 " register_clump_size: %u,"
                 " register_clump_stride: %u,"
                 " register_offset: %u,"
                 " rmids_val: %p\n",
                 __func__, rmid_first, rmid_last, (void *)register_base_address,
                 register_clump_size, register_clump_stride, register_offset,
                 rmids_val);

        if (register_base_address == NULL || rmids_val == NULL ||
            register_clump_size == 0 || register_clump_stride == 0 ||
            mapped_size == 0 || rmid_first > rmid_last)
                return PQOS_RETVAL_PARAM;

        current_rmid = rmid_first;
        rmid_count = (uint64_t)rmid_last - rmid_first + 1;
        while (rmid_count > 0) {
                const unsigned int rmid_idx =
                    current_rmid % register_clump_size;
                const unsigned int available = register_clump_size - rmid_idx;
                const uint64_t copy_count =
                    rmid_count < available ? rmid_count : available;
                const uint64_t clump_offset =
                    (current_rmid / register_clump_size) *
                        register_clump_stride +
                    register_offset;
                const uint64_t data_offset =
                    clump_offset + rmid_idx * BYTES_PER_RMID_ENTRY;
                const uint64_t copy_size = copy_count * BYTES_PER_RMID_ENTRY;
                const uint8_t *clump;

                if (data_offset > mapped_size ||
                    copy_size > mapped_size - data_offset)
                        return PQOS_RETVAL_PARAM;

                clump = (const uint8_t *)register_base_address + clump_offset;

                memcpy(output, clump + rmid_idx * BYTES_PER_RMID_ENTRY,
                       copy_size);

                output += copy_size;
                current_rmid += copy_count;
                rmid_count -= copy_count;
        }

        return PQOS_RETVAL_OK;
}

/* MMIO data retrieval functions */

int
get_mba_mode_v1(const struct pqos_erdt_rmdd *rmdd, uint64_t *value)
{
        uint64_t *mem;

        if (rmdd == NULL || value == NULL)
                return PQOS_RETVAL_PARAM;

        mem = (uint64_t *)pqos_mmap_read(rmdd->control_reg_base_addr,
                                         RDT_REG_SIZE);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        *value = *mem;

        pqos_munmap(mem, RDT_REG_SIZE);

        return PQOS_RETVAL_OK;
}

int
set_mbm_mba_mode_v1(const struct pqos_erdt_rmdd *rmdd, unsigned int value)
{

        uint64_t *mem;

        if (rmdd == NULL || value > 1)
                return PQOS_RETVAL_PARAM;

        mem = (uint64_t *)pqos_mmap_write(rmdd->control_reg_base_addr,
                                          RDT_REG_SIZE);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        *mem = (*mem & RDT_CTRL_TME_RESET_MASK) | (value << RDT_CTRL_TME_SHIFT);

        pqos_munmap(mem, RDT_REG_SIZE);

        return PQOS_RETVAL_OK;
}

int
get_l3_cmt_rmid_range_v1(const struct pqos_erdt_cmrc *cmrc,
                         unsigned int rmid_first,
                         unsigned int rmid_last,
                         l3_cmt_rmid_t *rmids_val)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size;

        if (cmrc == NULL || rmids_val == NULL || cmrc->block_size == 0)
                return PQOS_RETVAL_PARAM;
        size = (uint64_t)cmrc->block_size * PAGE_SIZE;

        mem = (uint64_t *)pqos_mmap_read(cmrc->block_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): cmrc: %p, rmid_first: %u, rmid_last: %u, rmids_val:"
                 " %p\n",
                 __func__, (const void *)cmrc, rmid_first, rmid_last,
                 rmids_val);

        LOG_INFO("Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u, Clump size:"
                 " %u, Clump Stride: %u\n",
                 cmrc->block_base_addr, cmrc->block_size, cmrc->clump_size,
                 cmrc->clump_stride);

        ret = _copy_generic_rmid_range(rmid_first, rmid_last, mem,
                                       cmrc->clump_size, cmrc->clump_stride, 0,
                                       size, (void *)rmids_val);

        pqos_munmap(mem, size);

        return ret;
}

int
get_l3_mbm_region_rmid_range_v1(const struct pqos_erdt_mmrc *mmrc,
                                int region_num,
                                unsigned int rmid_first,
                                unsigned int rmid_last,
                                l3_mbm_rmid_t *rmids_val)
{
        uint64_t rmid_count;
        uint64_t rmid_block_addr;
        uint64_t rmid_offset;
        uint64_t copy_size;
        uint64_t *mem;
        uint64_t size;

        if (mmrc == NULL || rmids_val == NULL || mmrc->reg_block_size == 0 ||
            rmid_first > rmid_last)
                return PQOS_RETVAL_PARAM;
        size = (uint64_t)mmrc->reg_block_size * PAGE_SIZE;
        rmid_count = (uint64_t)rmid_last - rmid_first + 1;

        if (region_num < 0 || region_num >= PQOS_MAX_MEM_REGIONS) {
                LOG_ERROR("%s: wrong region number provided: %d. "
                          "Available region numbers are 0 to %d\n",
                          __func__, region_num, PQOS_MAX_MEM_REGIONS - 1);
                return PQOS_RETVAL_ERROR;
        }

        mem = (uint64_t *)pqos_mmap_read(mmrc->reg_block_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): rmid_first: %u, rmid_last: %u,"
                 " region_num: %d, rmids_val ptr: %p\n",
                 __func__, rmid_first, rmid_last, region_num,
                 (void *)rmids_val);

        LOG_INFO("%s(): mmrc->reg_block_base_addr:\n"
                 "Physical: %#" PRIx64 "\n"
                 "Virtual: %p\n"
                 "Block size in 4k pages: %u\n",
                 __func__, mmrc->reg_block_base_addr, (void *)mem,
                 mmrc->reg_block_size);

        rmid_block_addr = ((rmid_first % 32) / 8) * 4 * PAGE_SIZE;
        rmid_offset = (((uint64_t)rmid_first / 32 * BYTES_PER_RMID_ENTRY +
                        rmid_first % 8) *
                       BYTES_PER_RMID_ENTRY) +
                      region_num * MBM_REGION_SIZE;
        copy_size = rmid_count * BYTES_PER_RMID_ENTRY;

        if (rmid_block_addr > size || rmid_offset > size - rmid_block_addr ||
            copy_size > size - rmid_block_addr - rmid_offset) {
                pqos_munmap(mem, size);
                return PQOS_RETVAL_PARAM;
        }

        LOG_INFO("%s(): rmid_block_addr: %#" PRIx64 ", "
                 "rmid_offset: %#" PRIx64 "\n"
                 " rmids val virtual address: %p\n",
                 __func__, rmid_block_addr, rmid_offset,
                 (void *)((uint8_t *)mem + rmid_block_addr + rmid_offset));

        memcpy(rmids_val,
               (const void *)((uint8_t *)mem + rmid_block_addr + rmid_offset),
               copy_size);

        LOG_INFO("%s(): rmid_first value: %#" PRIx64 "\n", __func__,
                 *(uint64_t *)rmids_val);

        pqos_munmap(mem, size);

        return PQOS_RETVAL_OK;
}

int
get_mba_optimal_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                                  int region_num,
                                  unsigned int clos_number,
                                  unsigned int *value)
{
        unsigned int ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_read(marc->opt_bw_reg_block_base_addr, size);

        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value addr: %p\n",
                 __func__, (const void *)marc, region_num, clos_number,
                 (void *)value);

        LOG_INFO("Optimal Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n",
                 marc->opt_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _get_clos_region_value(
            *_get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);
        pqos_munmap(mem, size);

        return ret;
}

int
set_mba_optimal_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                                  int region_num,
                                  unsigned int clos_number,
                                  unsigned int value)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_write(marc->opt_bw_reg_block_base_addr, size);

        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value: %u\n",
                 __func__, (const void *)marc, region_num, clos_number, value);

        LOG_INFO("Optimal Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n",
                 marc->opt_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _set_clos_region_value(
            _get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);

        pqos_munmap(mem, size);

        return ret;
}

int
get_mba_min_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                              int region_num,
                              unsigned int clos_number,
                              unsigned int *value)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_read(marc->min_bw_reg_block_base_addr, size);

        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value addr: %p\n",
                 __func__, (const void *)marc, region_num, clos_number,
                 (void *)value);

        LOG_INFO("Min Base Addr: %#" PRIx64 ", Block size in 4k pages: %u\n",
                 marc->min_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _get_clos_region_value(
            *_get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);

        pqos_munmap(mem, size);

        return ret;
}

int
set_mba_min_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                              int region_num,
                              unsigned int clos_number,
                              unsigned int value)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_write(marc->min_bw_reg_block_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value: %u\n",
                 __func__, (const void *)marc, region_num, clos_number, value);

        LOG_INFO("Minimal Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n",
                 marc->min_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _set_clos_region_value(
            _get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);

        pqos_munmap(mem, size);

        return ret;
}

int
get_mba_max_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                              int region_num,
                              unsigned int clos_number,
                              unsigned int *value)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_read(marc->max_bw_reg_block_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value: %p\n",
                 __func__, (const void *)marc, region_num, clos_number,
                 (void *)value);

        LOG_INFO("Max Base Addr: %#" PRIx64 ", Block size in 4k pages: %u\n",
                 marc->max_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _get_clos_region_value(
            *_get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);
        pqos_munmap(mem, size);

        return ret;
}

int
set_mba_max_bw_region_clos_v1(const struct pqos_erdt_marc *marc,
                              int region_num,
                              unsigned int clos_number,
                              unsigned int value)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size = (uint64_t)marc->reg_block_size * PAGE_SIZE;

        ret = _mba_clos_check(__func__, marc, region_num, clos_number);
        if (ret != PQOS_RETVAL_OK)
                return ret;

        mem =
            (uint64_t *)pqos_mmap_write(marc->max_bw_reg_block_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): marc: %p, region_num: %d, clos_number: %u "
                 "value: %u\n",
                 __func__, (const void *)marc, region_num, clos_number, value);

        LOG_INFO("Maximal Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n",
                 marc->max_bw_reg_block_base_addr, marc->reg_block_size);

        ret = _set_clos_region_value(
            _get_clos_addr_by_region(mem, region_num, clos_number), region_num,
            value);

        pqos_munmap(mem, size);

        return ret;
}

int
get_iol3_cmt_rmid_range_v1(const struct pqos_erdt_cmrd *cmrd,
                           unsigned int rmid_first,
                           unsigned int rmid_last,
                           iol3_cmt_rmid_t *rmids_val)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size;

        if (cmrd == NULL || rmids_val == NULL || cmrd->reg_block_size == 0)
                return PQOS_RETVAL_PARAM;
        size = (uint64_t)cmrd->reg_block_size * PAGE_SIZE;

        mem = (uint64_t *)pqos_mmap_read(cmrd->reg_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): cmrd: %p, rmid_first: %u, rmid_last: %u, rmids_val: "
                 " %p\n",
                 __func__, (const void *)cmrd, rmid_first, rmid_last,
                 (void *)rmids_val);

        LOG_INFO("Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u, Offset for IO: "
                 " %u, Clump Size: %u\n",
                 cmrd->reg_base_addr, cmrd->reg_block_size, cmrd->offset,
                 cmrd->clump_size);

        ret = _copy_generic_rmid_range(rmid_first, rmid_last, mem,
                                       cmrd->clump_size, PAGE_SIZE,
                                       cmrd->offset, size, (void *)rmids_val);
        pqos_munmap(mem, size);

        return ret;
}

int
get_total_iol3_mbm_rmid_range_v1(const struct pqos_erdt_ibrd *ibrd,
                                 unsigned int rmid_first,
                                 unsigned int rmid_last,
                                 iol3_mbm_rmid_t *rmids_val)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size;

        if (ibrd == NULL || rmids_val == NULL || ibrd->reg_block_size == 0)
                return PQOS_RETVAL_PARAM;
        size = (uint64_t)ibrd->reg_block_size * PAGE_SIZE;

        mem = (uint64_t *)pqos_mmap_read(ibrd->reg_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): ibrd: %p, rmid_first: %u, rmid_last: %u, rmids_val: "
                 "%p\n",
                 __func__, (const void *)ibrd, rmid_first, rmid_last,
                 (void *)rmids_val);

        LOG_INFO("Base Addr: %#lx, Block size in 4k pages: %u, Total IO "
                 "register offset: %u, Total IO register Clump Size: %u\n",
                 ibrd->reg_base_addr, ibrd->reg_block_size, ibrd->bw_reg_offset,
                 ibrd->bw_reg_clump_size);

        ret = _copy_generic_rmid_range(
            rmid_first, rmid_last, mem, ibrd->bw_reg_clump_size, PAGE_SIZE,
            ibrd->bw_reg_offset, size, (void *)rmids_val);
        pqos_munmap(mem, size);

        return ret;
}

int
get_miss_iol3_mbm_rmid_range_v1(const struct pqos_erdt_ibrd *ibrd,
                                unsigned int rmid_first,
                                unsigned int rmid_last,
                                iol3_mbm_rmid_t *rmids_val)
{
        unsigned ret;
        uint64_t *mem;
        uint64_t size;

        if (ibrd == NULL || rmids_val == NULL || ibrd->reg_block_size == 0)
                return PQOS_RETVAL_PARAM;
        size = (uint64_t)ibrd->reg_block_size * PAGE_SIZE;

        mem = (uint64_t *)pqos_mmap_read(ibrd->reg_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): ibrd: %p, rmid_first: %u, rmid_last: %u, rmids_val: "
                 "%p\n",
                 __func__, (const void *)ibrd, rmid_first, rmid_last,
                 (void *)rmids_val);

        LOG_INFO("Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u, IO Miss BW "
                 "register offset: %u, IO miss register Clump Size: %u\n",
                 ibrd->reg_base_addr, ibrd->reg_block_size,
                 ibrd->miss_bw_reg_offset, ibrd->bw_reg_clump_size);

        ret = _copy_generic_rmid_range(
            rmid_first, rmid_last, mem, ibrd->miss_reg_clump_size, PAGE_SIZE,
            ibrd->miss_bw_reg_offset, size, (void *)rmids_val);

        pqos_munmap(mem, size);

        return ret;
}

int
get_iol3_cbm_clos_v1(const struct pqos_erdt_card *card,
                     unsigned int clos_number,
                     unsigned int block_number,
                     uint64_t *value)
{
        uint8_t *mem;
        uint64_t size = (uint64_t)card->reg_block_size * (uint64_t)PAGE_SIZE;

        if (!iol3_clos_in_block(card, clos_number)) {
                if (!iol3_cat_aligned(card))
                        LOG_ERROR("%s: the CAT registers are not 8-byte "
                                  "aligned\n",
                                  __func__);
                else
                        LOG_ERROR("%s: CLOS%u lies past the CAT registers of "
                                  "a page of the block\n",
                                  __func__, clos_number);
                return PQOS_RETVAL_ERROR;
        }

        mem = (uint8_t *)pqos_mmap_read(card->reg_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): card: %p, clos_number: %u, value: %p\n", __func__,
                 (const void *)card, clos_number, (void *)value);

        LOG_INFO("Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n, CAT register "
                 "4k page offset for IO %u, CAT register block size: %u\n",
                 card->reg_base_addr, card->reg_block_size,
                 card->cat_reg_offset, card->cat_reg_block_size);

        *value = *(uint64_t *)(mem + card->cat_reg_offset +
                               (clos_number * BYTES_PER_CLOS_ENTRY) +
                               (PAGE_SIZE * block_number));
        *value = *value >> IOL3_CBM_SHIFT;

        pqos_munmap(mem, size);

        return PQOS_RETVAL_OK;
}

int
set_iol3_cbm_clos_v1(const struct pqos_erdt_card *card,
                     unsigned int clos_number,
                     uint64_t value)
{
        uint64_t *clos_addr;
        uint8_t *mem;
        uint64_t size = (uint64_t)card->reg_block_size * (uint64_t)PAGE_SIZE;

        if (!iol3_clos_in_block(card, clos_number)) {
                if (!iol3_cat_aligned(card))
                        LOG_ERROR("%s: the CAT registers are not 8-byte "
                                  "aligned\n",
                                  __func__);
                else
                        LOG_ERROR("%s: CLOS%u lies past the CAT registers of "
                                  "a page of the block\n",
                                  __func__, clos_number);
                return PQOS_RETVAL_ERROR;
        }

        mem = (uint8_t *)pqos_mmap_write(card->reg_base_addr, size);
        if (mem == NULL)
                return PQOS_RETVAL_ERROR;

        LOG_INFO("%s(): card: %p, clos_number: %u, value: %lu\n", __func__,
                 (const void *)card, clos_number, value);

        LOG_INFO("Base Addr: %#" PRIx64
                 ", Block size in 4k pages: %u\n, CAT register "
                 "4k page offset for IO %u, CAT register block size: %u\n",
                 card->reg_base_addr, card->reg_block_size,
                 card->cat_reg_offset, card->cat_reg_block_size);

        if (card->reg_block_size == 0) {
                LOG_ERROR("%s: Register Block Size is 0. "
                          "Unable to write IO L3 CBM.\n",
                          __func__);
                pqos_munmap(mem, size);
                return PQOS_RETVAL_ERROR;
        }

        for (unsigned i = 0; i < card->reg_block_size; i++) {
                clos_addr = (uint64_t *)(mem + card->cat_reg_offset +
                                         (clos_number * BYTES_PER_CLOS_ENTRY) +
                                         (PAGE_SIZE * i));
                *clos_addr = (*clos_addr & IOL3_CBM_RESET_MASK) |
                             ((value << IOL3_CBM_SHIFT) & IOL3_CBM_MASK);
        }

        pqos_munmap(mem, size);

        return PQOS_RETVAL_OK;
}

/* Helper functions for handling MMIO registers formats */

uint64_t
l3_cmt_rmid_to_uint64(l3_cmt_rmid_t value)
{
        return value & L3_CMT_RMID_COUNT_MASK;
}

int
is_available_l3_cmt_rmid(l3_cmt_rmid_t value)
{
        return !(value & L3_CMT_RMID_U_MASK);
}

uint64_t
l3_mbm_rmid_to_uint64(l3_mbm_rmid_t value)
{
        return value & MBM_REGION_RMID_COUNT_MASK;
}

int
is_available_l3_mbm_rmid(l3_mbm_rmid_t value)
{
        return !(value & MBM_REGION_RMID_U_MASK);
}

int
is_overflow_l3_mbm_rmid(l3_mbm_rmid_t value)
{
        return value & MBM_REGION_RMID_O_MASK;
}

uint64_t
iol3_cmt_rmid_to_uint64(iol3_cmt_rmid_t value)
{
        return value & IOL3_CMT_RMID_COUNT_MASK;
}

int
is_available_iol3_cmt_rmid(iol3_cmt_rmid_t value)
{
        return !(value & IOL3_CMT_RMID_U_MASK);
}

uint64_t
iol3_mbm_rmid_to_uint64(iol3_mbm_rmid_t value)
{
        return value & TOTAL_IO_BW_RMID_COUNT_MASK;
}

int
is_available_iol3_mbm_rmid(iol3_mbm_rmid_t value)
{
        return !(value & TOTAL_IO_BW_RMID_U_MASK);
}

int
is_overflow_iol3_mbm_rmid(iol3_mbm_rmid_t value)
{
        return (value & TOTAL_IO_BW_RMID_O_MASK) != 0;
}
