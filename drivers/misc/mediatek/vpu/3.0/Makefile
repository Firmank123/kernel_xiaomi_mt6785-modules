# SPDX-License-Identifier: GPL-2.0
#
# Copyright (c) 2019 MediaTek Inc.
#

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/vpu/mt6785
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/iommu

obj-$(CONFIG_MTK_VPU_MT6785) += vpu_drv.o vpu_algo.o vpu_dbg.o vpu_pool.o
