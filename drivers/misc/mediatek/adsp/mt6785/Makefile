# SPDX-License-Identifier: GPL-2.0

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/adsp/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/adsp/mt6785
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/audio_ipi/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/sound/soc/mediatek/common
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/spm
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/aee/aed

obj-$(CONFIG_MTK_AUDIODSP_SUPPORT) += adsp.o
adsp-objs := \
	adsp_core.o \
	adsp_fs.o \
	adsp_semaphore.o \
	adsp_logger.o \
	adsp_feature_table.o \
	adsp_timesync.o \
	adsp_awake.o \
	adsp_clk.o \
	adsp_bus_monitor.o \
	adsp_reserved_mem.o \
	adsp_platform_driver.o \
	adsp_platform.o \
	adsp_ipi.o \
	adsp_excep.o
