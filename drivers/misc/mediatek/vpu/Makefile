# SPDX-License-Identifier: GPL-2.0
#
# Copyright (c) 2019 MediaTek Inc.
#

MTK_VPU_CORE := 2
ccflags-y += -DMTK_VPU_CORE=$(MTK_VPU_CORE)
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/smi
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/vpu/3.0
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/vpu/mt6785
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/qos
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/iommu

obj-$(CONFIG_MTK_VPU_MT6785) += mtk_vpu_mt6785.o
mtk_vpu_mt6785-y := \
	3.0/vpu_drv.o 3.0/vpu_algo.o 3.0/vpu_dbg.o 3.0/vpu_pool.o \
	mt6785/vpu_hw.o mt6785/vpu_reg.o mt6785/apu_dvfs.o mt6785/apu_dvfs_sysfs.o \
	mt6785/vpu_profile.o mt6785/vpu_dump.o

ifneq ($(CONFIG_MTK_QOS_V2),)
mtk_vpu_mt6785-y += mt6785/vpu_qos.o
endif
