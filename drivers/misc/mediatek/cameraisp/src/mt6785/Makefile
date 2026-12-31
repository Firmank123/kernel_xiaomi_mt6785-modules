# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2015 MediaTek Inc.

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/cam_timesync/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/smi/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/cameraisp/src/mt6785/
ccflags-y += -Wno-implicit-fallthrough

obj-$(CONFIG_MTK_CAMERA_ISP_RAW_SUPPORT_MT6785) += camera_isp.o cam_qos.o
