/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2019 MediaTek Inc.
*/

#ifndef _CCU_MVA_H_
#define _CCU_MVA_H_

#include <linux/dma-buf.h>
#include <linux/iommu.h>
#include <dt-bindings/memory/mt6785-larb-port.h>

struct CcuMemInfo {
	int shareFd;
	unsigned int align_mva;
	unsigned int mva;
	unsigned int size;
	unsigned int occupiedSize;
	unsigned int cached;
	bool ion_log;
	char *va;
};

struct CcuMemHandle {
	dma_addr_t mva;
	dma_addr_t align_mva;
	struct CcuMemInfo meminfo;
};

struct ccu_import_handle {
	bool active;
	struct dma_buf *dmabuf;
	struct dma_buf_attachment *attach;
	struct sg_table *sgt;
	dma_addr_t dma_addr;
};

int ccu_ion_init(void);
int ccu_ion_uninit(void);
int ccu_allocate_mva(uint32_t *mva, void *va, int buffer_size);
int ccu_deallocate_mva(uint32_t mva);
int ccu_dma_import_handle(struct ccu_import_handle *ih, int fd);
void ccu_dma_free_import_handle(struct ccu_import_handle *ih);
int ccu_config_m4u_port(void);
int ccu_allocate_mem(struct CcuMemHandle *memHandle, int size, bool cached);
int ccu_deallocate_mem(struct CcuMemHandle *memHandle);

struct CcuMemInfo *ccu_get_binary_memory(void);

#endif
