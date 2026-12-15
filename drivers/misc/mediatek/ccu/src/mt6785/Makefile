# SPDX-License-Identifier: GPL-2.0
#
# Copyright (C) 2019 MediaTek Inc.
#

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/iommu/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/imgsensor/inc
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/mmp/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/ccu/inc/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/ccu/src/mt6785/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/ccu/src/mt6785/ccu_ext_interface/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/mtk-interconnect/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/i2c/busses/
ccflags-y += -I$(DEVICE_MODULES_PATH)/include/dt-bindings/memory/

obj-$(CONFIG_MTK_CCU_MT6785) += ccu_mt6785.o

ccu_mt6785-objs += \
	ccu_drv.o \
	ccu_n3d_a.o \
	ccu_i2c.o \
	ccu_hw.o \
	ccu_reg.o \
	ccu_kd_mailbox.o \
	ccu_i2c_hw.o \
	ccu_sw_ver.o \
	ccu_imgsensor.o \
	ccu_mva.o \
	ccu_qos.o \
	ccu_ipc.o
