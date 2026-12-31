
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/include
ifneq ($(CONFIG_DEVICE_MODULES_SPI_MT65XX),)
ccflags-y += -DCONFIG_SPI_MT65XX
endif

obj-$(CONFIG_FPC_FINGERPRINT)	+= fpc_mtk_spi.o
fpc_mtk_spi-y := mtk_spi.o

