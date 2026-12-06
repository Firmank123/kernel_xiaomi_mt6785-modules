/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2022 MediaTek Inc.
 */
#ifndef IOMMU_PSEUDO_H
#define IOMMU_PSEUDO_H

#include <public/trusted_mem_api.h>

enum mtk_iommu_sec_id {
	SEC_ID_SEC_CAM = 0,
	SEC_ID_SVP,
	SEC_ID_SDSP,
	SEC_ID_WFD,
	SEC_ID_COUNT
};

#if IS_ENABLED(CONFIG_MTK_IOMMU_MISC) && !IS_ENABLED(CONFIG_DEVICE_MODULES_ARM_SMMU_V3)
int mtk_iommu_sec_init(int mtk_iommu_sec_id);
bool is_disable_map_sec(void);
int tmem_type2sec_id(enum TRUSTED_MEM_REQ_TYPE tmem);
bool is_iommu_sec_on_mtee(void);
#else
static inline int mtk_iommu_sec_init(int mtk_iommu_sec_id)
{
	return -1;
}
static inline bool is_disable_map_sec(void)
{
	return false;
}
static inline int tmem_type2sec_id(enum TRUSTED_MEM_REQ_TYPE tmem)
{
	return -1;
}
static inline bool is_iommu_sec_on_mtee(void)
{
	return false;
}
#endif

#endif
