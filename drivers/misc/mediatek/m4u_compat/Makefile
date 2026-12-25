# SPDX-License-Identifier: GPL-2.0
#
# Minimal /proc/m4u compatibility shim for the legacy 4.19 MTK secure video
# userspace (AVCSecureVdecCA -> M4U TA CMD_M4UTL_INIT).
#
obj-$(CONFIG_MICROTRUST_TEE_SUPPORT) += m4u_secure_compat.o

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/tee/teei/$(CONFIG_MICROTRUST_TEE_VERSION)/common/include
