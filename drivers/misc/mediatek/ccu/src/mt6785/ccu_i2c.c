// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/types.h>
#include <linux/device.h>
#include <linux/cdev.h>
#include <linux/platform_device.h>
#include <linux/delay.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/printk.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/i2c.h>
#include <linux/of_address.h>
#include <linux/dma-mapping.h>
#include <linux/mm.h>

#include "ccu_cmn.h"
#include "ccu_i2c.h"
#include "ccu_i2c_hw.h"
#include "ccu_mva.h"

extern int mtk_i2c_clock_enable_ex(struct i2c_adapter *adap);
extern int mtk_i2c_clock_disable_ex(struct i2c_adapter *adap);

#define MAX_I2C_CMD_LEN 255
#define CCU_I2C_APDMA_TXLEN 128
#define I2C_MAX_CHANNEL 10

#define CCU_I2C_2_HW_DRVNAME  "ccu_i2c_2_hwtrg"
#define CCU_I2C_4_HW_DRVNAME  "ccu_i2c_4_hwtrg"
#define CCU_I2C_7_HW_DRVNAME  "ccu_i2c_7_hwtrg"

static DEFINE_MUTEX(ccu_i2c_mutex);

static int ccu_i2c_probe_2(struct i2c_client *client);
static int ccu_i2c_probe_4(struct i2c_client *client);
static int ccu_i2c_probe_7(struct i2c_client *client);
static void ccu_i2c_remove(struct i2c_client *client);
static struct i2c_client *get_ccu_i2c_client(uint32_t i2c_id);
static int ccu_i2c_controller_en(uint32_t i2c_id, int enable);
static int ccu_i2c_controller_uninit(uint32_t i2c_id);

static struct i2c_client *g_ccuI2cClient2;
static struct i2c_client *g_ccuI2cClient4;
static struct i2c_client *g_ccuI2cClient7;
static void __iomem *g_ccu_i2c_base[I2C_MAX_CHANNEL];
static struct page *g_i2c_dma_page[IMGSENSOR_SENSOR_IDX_MAX_NUM];
static dma_addr_t g_i2c_dma_mva[IMGSENSOR_SENSOR_IDX_MAX_NUM];
static bool ccu_i2c_initialized[I2C_MAX_CHANNEL];

static const struct i2c_device_id ccu_i2c_2_ids[] = {
	{CCU_I2C_2_HW_DRVNAME, 0}, {}
};
static const struct i2c_device_id ccu_i2c_4_ids[] = {
	{CCU_I2C_4_HW_DRVNAME, 0}, {}
};
static const struct i2c_device_id ccu_i2c_7_ids[] = {
	{CCU_I2C_7_HW_DRVNAME, 0}, {}
};

#ifdef CONFIG_OF
static const struct of_device_id ccu_i2c_2_driver_of_ids[] = {
	{.compatible = "mediatek,ccu_sensor_i2c_2_hw",},
	{}
};

static const struct of_device_id ccu_i2c_4_driver_of_ids[] = {
	{.compatible = "mediatek,ccu_sensor_i2c_4_hw",},
	{}
};

static const struct of_device_id ccu_i2c_7_driver_of_ids[] = {
	{.compatible = "mediatek,ccu_sensor_i2c_7_hw",},
	{}
};
#endif

struct i2c_driver ccu_i2c_2_driver = {
	.probe = ccu_i2c_probe_2,
	.remove = ccu_i2c_remove,
	.driver = {
		.name = CCU_I2C_2_HW_DRVNAME,
		.owner = THIS_MODULE,
#ifdef CONFIG_OF
		.of_match_table = ccu_i2c_2_driver_of_ids,
#endif
	},
	.id_table = ccu_i2c_2_ids,
};

struct i2c_driver ccu_i2c_4_driver = {
	.probe = ccu_i2c_probe_4,
	.remove = ccu_i2c_remove,
	.driver = {
		.name = CCU_I2C_4_HW_DRVNAME,
		.owner = THIS_MODULE,
#ifdef CONFIG_OF
		.of_match_table = ccu_i2c_4_driver_of_ids,
#endif
	},
	.id_table = ccu_i2c_4_ids,
};

struct i2c_driver ccu_i2c_7_driver = {
	.probe = ccu_i2c_probe_7,
	.remove = ccu_i2c_remove,
	.driver = {
		.name = CCU_I2C_7_HW_DRVNAME,
		.owner = THIS_MODULE,
#ifdef CONFIG_OF
		.of_match_table = ccu_i2c_7_driver_of_ids,
#endif
	},
	.id_table = ccu_i2c_7_ids,
};

static void ccu_i2c_map_base(struct i2c_client *client, uint32_t bus_id)
{
	if (bus_id < I2C_MAX_CHANNEL && !g_ccu_i2c_base[bus_id] &&
	    client && client->adapter && client->adapter->dev.of_node) {
		g_ccu_i2c_base[bus_id] =
			of_iomap(client->adapter->dev.of_node, 0);
	}
}

static int ccu_i2c_probe_2(struct i2c_client *client)
{
	LOG_DBG_MUST("[ccu_i2c_probe] Attach I2C2 client %p\n", client);
	g_ccuI2cClient2 = client;
	ccu_i2c_map_base(client, 2);
	return 0;
}

static int ccu_i2c_probe_4(struct i2c_client *client)
{
	LOG_DBG_MUST("[ccu_i2c_probe] Attach I2C4 client %p\n", client);
	g_ccuI2cClient4 = client;
	ccu_i2c_map_base(client, 4);
	return 0;
}

static int ccu_i2c_probe_7(struct i2c_client *client)
{
	LOG_DBG_MUST("[ccu_i2c_probe] Attach I2C7 client %p\n", client);
	g_ccuI2cClient7 = client;
	ccu_i2c_map_base(client, 7);
	return 0;
}

static void ccu_i2c_remove(struct i2c_client *client)
{
}

int ccu_i2c_register_driver(void)
{
	mutex_lock(&ccu_i2c_mutex);
	i2c_add_driver(&ccu_i2c_2_driver);
	i2c_add_driver(&ccu_i2c_4_driver);
	i2c_add_driver(&ccu_i2c_7_driver);
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

int ccu_i2c_delete_driver(void)
{
	int i;

	mutex_lock(&ccu_i2c_mutex);
	i2c_del_driver(&ccu_i2c_2_driver);
	i2c_del_driver(&ccu_i2c_4_driver);
	i2c_del_driver(&ccu_i2c_7_driver);
	for (i = 0; i < I2C_MAX_CHANNEL; i++) {
		if (g_ccu_i2c_base[i]) {
			iounmap(g_ccu_i2c_base[i]);
			g_ccu_i2c_base[i] = NULL;
		}
	}
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

int ccu_i2c_controller_init(uint32_t i2c_id)
{
	mutex_lock(&ccu_i2c_mutex);
	if (i2c_id >= I2C_MAX_CHANNEL) {
		LOG_ERR("i2c_id %d is invalid\n", i2c_id);
		mutex_unlock(&ccu_i2c_mutex);
		return -EINVAL;
	}

	if (ccu_i2c_controller_en(i2c_id, 1) < 0) {
		LOG_DBG("ccu_i2c_controller_en 1 fail\n");
		mutex_unlock(&ccu_i2c_mutex);
		return -1;
	}

	LOG_DBG_MUST("%s done.\n", __func__);
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

int ccu_i2c_controller_uninit_all(void)
{
	int i;

	mutex_lock(&ccu_i2c_mutex);
	for (i = 0; i < I2C_MAX_CHANNEL; i++) {
		if (ccu_i2c_initialized[i])
			ccu_i2c_controller_uninit(i);
	}
	LOG_INF_MUST("%s done.\n", __func__);
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

int ccu_get_i2c_dma_buf_addr(struct ccu_i2c_buf_mva_ioarg *ioarg)
{
	struct i2c_client *pClient = NULL;
	struct page *pg;
	phys_addr_t paddr;
	dma_addr_t mva;
	void *va;
	uint32_t idx;

	if (!ioarg || !g_ccu_device || !g_ccu_device->dev)
		return -EINVAL;
	idx = ioarg->sensor_idx;
	if (idx >= IMGSENSOR_SENSOR_IDX_MAX_NUM)
		return -EINVAL;

	mutex_lock(&ccu_i2c_mutex);
	pClient = get_ccu_i2c_client(ioarg->i2c_id);
	if (!pClient) {
		LOG_ERR("ccu client is NULL\n");
		mutex_unlock(&ccu_i2c_mutex);
		return -EFAULT;
	}

	if (g_i2c_dma_mva[idx]) {
		dma_unmap_page(g_ccu_device->dev, g_i2c_dma_mva[idx],
			       PAGE_SIZE, DMA_BIDIRECTIONAL);
		g_i2c_dma_mva[idx] = 0;
	}
	if (!g_i2c_dma_page[idx]) {
		pg = alloc_page(GFP_KERNEL | __GFP_ZERO);
		if (!pg) {
			mutex_unlock(&ccu_i2c_mutex);
			return -ENOMEM;
		}
		g_i2c_dma_page[idx] = pg;
	}

	mva = dma_map_page(g_ccu_device->dev, g_i2c_dma_page[idx], 0, PAGE_SIZE,
			   DMA_BIDIRECTIONAL);
	if (dma_mapping_error(g_ccu_device->dev, mva)) {
		mutex_unlock(&ccu_i2c_mutex);
		return -ENOMEM;
	}
	g_i2c_dma_mva[idx] = mva;

	va = page_address(g_i2c_dma_page[idx]);
	paddr = page_to_phys(g_i2c_dma_page[idx]);
	ioarg->va_l = (uint32_t)paddr;
	ioarg->va_h = (uint32_t)((u64)paddr >> 32);
	ioarg->i2c_id = pClient->adapter->nr;
	ioarg->mva = (uint32_t)mva;

	LOG_DBG_MUST("$$pa(%llu), va(%p), i2c-id(%d), mva(0x%x)\n",
		     (u64)paddr, va, ioarg->i2c_id, ioarg->mva);
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

int ccu_i2c_free_dma_buf_mva_all(void)
{
	uint32_t i;

	mutex_lock(&ccu_i2c_mutex);
	for (i = 0; i < IMGSENSOR_SENSOR_IDX_MAX_NUM; i++) {
		if (g_i2c_dma_mva[i] && g_ccu_device && g_ccu_device->dev) {
			dma_unmap_page(g_ccu_device->dev, g_i2c_dma_mva[i],
				       PAGE_SIZE, DMA_BIDIRECTIONAL);
			g_i2c_dma_mva[i] = 0;
		}
		if (g_i2c_dma_page[i]) {
			__free_page(g_i2c_dma_page[i]);
			g_i2c_dma_page[i] = NULL;
		}
	}
	LOG_INF_MUST("%s done.\n", __func__);
	mutex_unlock(&ccu_i2c_mutex);
	return 0;
}

static int ccu_i2c_controller_en(uint32_t i2c_id, int enable)
{
	int ret = 0;
	struct i2c_client *pClient = get_ccu_i2c_client(i2c_id);

	LOG_INF_MUST("%s, id(%d):(%d)->(%d)\n", __func__,
		     i2c_id, ccu_i2c_initialized[i2c_id], enable);

	if (!pClient) {
		LOG_ERR("i2c_client is null\n");
		return -1;
	}

	if (enable) {
		if (!ccu_i2c_initialized[i2c_id]) {
			ret = mtk_i2c_clock_enable_ex(pClient->adapter);
			if (ret)
				return ret;
			ccu_i2c_initialized[i2c_id] = true;
			if (g_ccu_i2c_base[i2c_id])
				writew(2, g_ccu_i2c_base[i2c_id] + 0x240);
		}
	} else {
		if (ccu_i2c_initialized[i2c_id]) {
			ret = mtk_i2c_clock_disable_ex(pClient->adapter);
			ccu_i2c_initialized[i2c_id] = false;
		}
	}
	return ret;
}

static int ccu_i2c_controller_uninit(uint32_t i2c_id)
{
	if (ccu_i2c_controller_en(i2c_id, 0) < 0) {
		LOG_DBG("ccu_i2c_controller_en 0 fail\n");
		return -1;
	}
	LOG_DBG_MUST("%s done: id(%d)\n", __func__, i2c_id);
	return 0;
}

static struct i2c_client *get_ccu_i2c_client(uint32_t i2c_id)
{
	switch (i2c_id) {
	case 2:
		return g_ccuI2cClient2;
	case 4:
		return g_ccuI2cClient4;
	case 7:
		return g_ccuI2cClient7;
	default:
		return NULL;
	}
}
