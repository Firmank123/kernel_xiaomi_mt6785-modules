# SPDX-License-Identifier: GPL-2.0

ccflags-y := -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/elliptic -Wall -Werror
IO_MODULE := mtk

ifeq ($(IO_MODULE), mtk)
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/scp/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/scp/cm4
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/audio_ipi/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/sensor/1.0/hwmon/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/sensor/1.0/sensorHub/inc_v1
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/sensor/2.0/core
endif

obj-$(CONFIG_MTK_ELLIPTIC_USND_PROXIMITY) += elliptic_driver.o
elliptic_driver-y := elliptic.o \
	elliptic_mixer_controls.o \
	io_modules/$(IO_MODULE)/elliptic_data_$(IO_MODULE)_io.o \
	elliptic_sysfs.o
