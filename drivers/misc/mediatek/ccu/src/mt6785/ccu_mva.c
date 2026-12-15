// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/fdtable.h>
#include <linux/dma-mapping.h>
#include <linux/dma-buf.h>
#include "ccu_cmn.h"
#include "ccu_mva.h"
#include "ccu_platform_def.h"

struct CcuMemHandle ccu_buffer_handle[2];

int ccu_ion_init(void)
{
	return 0;
}

int ccu_ion_uninit(void)
{
	return 0;
}

int ccu_config_m4u_port(void)
{
	return 0;
}

int ccu_allocate_mva(uint32_t *mva, void *va, int buffer_size)
{
	dma_addr_t dma_addr;

	if (!g_ccu_device || !g_ccu_device->dev || !va || !mva)
		return -EINVAL;

	dma_addr = dma_map_single(g_ccu_device->dev, va, buffer_size,
				  DMA_BIDIRECTIONAL);
	if (dma_mapping_error(g_ccu_device->dev, dma_addr)) {
		LOG_ERR("dma_map_single failed!\n");
		return -ENOMEM;
	}
	*mva = (uint32_t)dma_addr;
	return 0;
}

int ccu_deallocate_mva(uint32_t mva)
{
	if (!g_ccu_device || !g_ccu_device->dev || mva == 0)
		return 0;

	dma_unmap_single(g_ccu_device->dev, (dma_addr_t)mva, PAGE_SIZE,
			 DMA_BIDIRECTIONAL);
	return 0;
}

int ccu_dma_import_handle(struct ccu_import_handle *ih, int fd)
{
	struct dma_buf *buf;
	struct dma_buf_attachment *attach;
	struct sg_table *sgt;

	if (!ih || !g_ccu_device || !g_ccu_device->dev)
		return -EINVAL;

	buf = dma_buf_get(fd);
	if (IS_ERR(buf)) {
		LOG_ERR("dma_buf_get failed fd=%d\n", fd);
		return PTR_ERR(buf);
	}

	attach = dma_buf_attach(buf, g_ccu_device->dev);
	if (IS_ERR(attach)) {
		LOG_ERR("dma_buf_attach failed fd=%d\n", fd);
		dma_buf_put(buf);
		return PTR_ERR(attach);
	}

	sgt = dma_buf_map_attachment_unlocked(attach, DMA_BIDIRECTIONAL);
	if (IS_ERR(sgt)) {
		LOG_ERR("dma_buf_map_attachment failed fd=%d\n", fd);
		dma_buf_detach(buf, attach);
		dma_buf_put(buf);
		return PTR_ERR(sgt);
	}

	ih->dmabuf = buf;
	ih->attach = attach;
	ih->sgt = sgt;
	ih->dma_addr = sg_dma_address(sgt->sgl);
	ih->active = true;
	return 0;
}

void ccu_dma_free_import_handle(struct ccu_import_handle *ih)
{
	if (!ih || !ih->active)
		return;

	if (ih->sgt && ih->attach)
		dma_buf_unmap_attachment_unlocked(ih->attach, ih->sgt,
						  DMA_BIDIRECTIONAL);
	if (ih->dmabuf && ih->attach)
		dma_buf_detach(ih->dmabuf, ih->attach);
	if (ih->dmabuf)
		dma_buf_put(ih->dmabuf);

	memset(ih, 0, sizeof(*ih));
}

int ccu_allocate_mem(struct CcuMemHandle *memHandle, int size, bool cached)
{
	int ssize = size << 1;
	dma_addr_t dsize = size;

	if (!g_ccu_device || !g_ccu_device->dev)
		return -1;

	if (memHandle == NULL)
		return -2;

	LOG_DBG("size(%d) cached(%d)\n", ssize, cached);
	memHandle->meminfo.size = ssize;
	memHandle->meminfo.cached = (cached) ? 1 : 0;

	memHandle->meminfo.va = dma_alloc_attrs(g_ccu_device->dev, ssize,
		&memHandle->mva, GFP_KERNEL, DMA_ATTR_WRITE_COMBINE);

	if (memHandle->meminfo.va == NULL) {
		LOG_ERR("fail to get buffer kernel virtual address\n");
		return -1;
	}

	memHandle->align_mva = (memHandle->mva + (dsize - 1)) & ~(dsize - 1);

	LOG_INF_MUST(
		"success:share_fd(%d),size(%x),cached(%d),va(%p),mva(%llx),align_mva(%llx)\n",
		memHandle->meminfo.shareFd, memHandle->meminfo.size,
		memHandle->meminfo.cached, memHandle->meminfo.va,
		(u64)memHandle->mva, (u64)memHandle->align_mva);

	memHandle->meminfo.mva = (uint32_t)memHandle->mva;
	memHandle->meminfo.align_mva = (uint32_t)memHandle->align_mva;

	ccu_buffer_handle[memHandle->meminfo.cached] = *memHandle;

	return 0;
}

int ccu_deallocate_mem(struct CcuMemHandle *memHandle)
{
	struct CcuMemHandle *handle;

	if (!g_ccu_device || !g_ccu_device->dev)
		return -1;

	if (memHandle == NULL)
		return -2;

	handle = &ccu_buffer_handle[(memHandle->meminfo.cached) ? 1 : 0];

	if (handle->meminfo.va != NULL) {
		dma_free_attrs(g_ccu_device->dev, handle->meminfo.size,
			       handle->meminfo.va, handle->mva,
			       DMA_ATTR_WRITE_COMBINE);
	}
	memset(handle, 0, sizeof(struct CcuMemHandle));

	return 0;
}

struct CcuMemInfo *ccu_get_binary_memory(void)
{
	if (ccu_buffer_handle[0].meminfo.va != NULL)
		return &ccu_buffer_handle[0].meminfo;
	LOG_ERR("ccu ddr va not found!\n");
	return NULL;
}
