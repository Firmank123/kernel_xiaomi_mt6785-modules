# SPDX-License-Identifier: GPL-2.0
#
# Copyright (c) 2019 MediaTek Inc.
#

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/smi
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/vpu/3.0
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/qos
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/iommu

obj-$(CONFIG_MTK_VPU_MT6785) += vpu_hw.o vpu_reg.o apu_dvfs.o apu_dvfs_sysfs.o
obj-$(CONFIG_MTK_VPU_MT6785) += vpu_profile.o vpu_dump.o

ifeq ($(CONFIG_MTK_QOS_V2),y)
obj-$(CONFIG_MTK_VPU_MT6785) += vpu_qos.o
endif
