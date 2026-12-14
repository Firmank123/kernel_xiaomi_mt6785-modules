/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2020 MediaTek Inc.
 */

#ifndef __ADSP_RESERVEDMEM_DEFINE_H__
#define __ADSP_RESERVEDMEM_DEFINE_H__

#include <linux/platform_device.h>
#include <adsp_helper.h>

//#define MEM_DEBUG

/* emi mpu define */
#define MPU_PROCT_REGION_ADSP_SHARED      30
#define MPU_PROCT_D0_AP                   0
#define MPU_PROCT_D10_ADSP                10

/* adsp mpu alignment = 4KB */
#define RSV_BLOCK_ALIGN                   0x1000

struct adsp_reserve_mblock {
	phys_addr_t phys_addr;
	void *virt_addr;
	size_t size;
	char *name;
};

struct adsp_mpu_info_t {
	u32 prog_addr;
	u32 prog_size;
	u32 data_addr;
	u32 data_size;
	u32 share_dram_addr;
	u32 share_dram_size;
};

struct adsp_priv;

/* Reserved Memory Method */
phys_addr_t adsp_get_reserve_mem_phys(enum adsp_reserve_mem_id_t id);
void *adsp_get_reserve_mem_virt(enum adsp_reserve_mem_id_t id);
size_t adsp_get_reserve_mem_size(enum adsp_reserve_mem_id_t id);
int adsp_mem_device_probe(struct platform_device *pdev);
void adsp_init_reserve_memory(void);
ssize_t adsp_reserve_memory_dump(char *buffer, int size);

void adsp_set_emimpu_shared_region(void);
void adsp_update_mpu_memory_info(struct adsp_priv *pdata);

#endif /* __ADSP_RESERVEDMEM_DEFINE_H__ */
