#
# Makefile for the fingerprint device.
#

# Each configuration option enables a list of files.
#include $(srctree)/drivers/misc/mediatek/Makefile.custom

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/tee/teei/400/tz_driver/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/tee/teei/400/common/include/
ifneq ($(CONFIG_DEVICE_MODULES_SPI_MT65XX),)
ccflags-y += -DCONFIG_SPI_MT65XX
endif
ifneq ($(CONFIG_DRM_MEDIATEK_V2),)
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/gpu/drm/mediatek/mediatek_v2/
endif

obj-$(CONFIG_GOODIX_FINGERPRINT)	+= goodix_fp.o
goodix_fp-y := gf_spi_tee.o gf_spi_factory.o


