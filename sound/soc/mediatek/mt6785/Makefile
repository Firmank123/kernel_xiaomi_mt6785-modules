# SPDX-License-Identifier: GPL-2.0

# platform driver
snd-soc-mt6785-afe-objs := \
	mt6785-afe-pcm.o \
	mt6785-afe-clk.o \
	mt6785-afe-gpio.o \
	mt6785-dai-adda.o \
	mt6785-afe-control.o \
	mt6785-dai-i2s.o \
	mt6785-dai-hw-gain.o \
	mt6785-dai-src.o \
	mt6785-dai-pcm.o \
	mt6785-dai-tdm.o \
	mt6785-dai-hostless.o \
	mt6785-misc-control.o

obj-$(CONFIG_SND_SOC_MT6785) += snd-soc-mt6785-afe.o

# machine driver
obj-$(CONFIG_SND_SOC_MT6785_MT6359) += mt6785-mt6359.o

# MENU Governor Predict(low power)
ifneq ($(CONFIG_MTK_ACAO_SUPPORT),)
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/base/power/mcdi/include/
endif

ifneq ($(CONFIG_MTK_AUDIODSP_SUPPORT),)
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/adsp/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/audio_ipi/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/sound/soc/mediatek/audio_dsp
endif

# spm
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/base/power/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat/$(MTK_PLATFORM)/include
