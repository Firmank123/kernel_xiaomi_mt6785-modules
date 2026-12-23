// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021 MediaTek Inc.
 */

#include <linux/clk.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#ifndef DRM_CMDQ_DISABLE
#include <linux/soc/mediatek/mtk-cmdq-ext.h>
#else
#include "../mtk-cmdq-ext.h"
#endif

#include "../mtk_drm_ddp.h"
#include "../mtk_drm_crtc.h"
#include "../mtk_drm_drv.h"
#include "../mtk_drm_ddp_comp.h"
#include "../mtk_dump.h"
#include "../mtk_disp_ovl.h"
#include "../mtk_disp_wdma.h"
#include "../mtk_mipi_tx.h"
#include "mtk_drm_6785.h"

const struct mtk_disp_wdma_data mt6785_wdma_driver_data = {
	.fifo_size_1plane = 297,
	.fifo_size_uv_1plane = 1,
	.fifo_size_2plane = 197,
	.fifo_size_uv_2plane = 97,
	.fifo_size_3plane = 197,
	.fifo_size_uv_3plane = 47,
	.sodi_config = mt6785_mtk_sodi_config,
	.support_shadow = false,
	.need_bypass_shadow = false,
	.is_support_34bits = false,
};

const struct mtk_disp_rdma_data mt6785_rdma_driver_data = {
	.fifo_size = SZ_8K + SZ_16K,
	.pre_ultra_low_us = 250,
	.pre_ultra_high_us = 260,
	.ultra_low_us = 230,
	.ultra_high_us = 250,
	.urgent_low_us = 110,
	.urgent_high_us = 120,
	.sodi_config = mt6785_mtk_sodi_config,
	.shadow_update_reg = 0x00bc,
	.support_shadow = false,
	.need_bypass_shadow = false,
	.has_greq_urg_num = true,
	.is_support_34bits = false,
	.dsi_buffer = false,
	.disable_underflow = false,
};

const struct mtk_disp_rsz_data mt6785_rsz_driver_data = {
	.tile_length = 1200,
	.in_max_height = 4096,
	.support_shadow = false,
	.need_bypass_shadow = true,
};

const struct mtk_disp_postmask_data mt6785_postmask_driver_data = {
	.is_support_34bits = false,
	.need_bypass_shadow = false,
};

const struct mtk_disp_aal_data mt6785_aal_driver_data = {
	.support_shadow = false,
	.need_bypass_shadow = true,
	.aal_dre_hist_start = 1536,
	.aal_dre_hist_end = 4604,
	.aal_dre_gain_start = 4608,
	.aal_dre_gain_end = 6780,
	.bitShift = 16,
};

const struct mtk_disp_ccorr_data mt6785_ccorr_driver_data = {
	.support_shadow = false,
	.need_bypass_shadow = true,
};

#define DISP_COLOR_START_MT6785 0x0c00
const struct mtk_disp_color_data mt6785_color_driver_data = {
	.color_offset = DISP_COLOR_START_MT6785,
	.support_color21 = true,
	.support_color30 = false,
	.color_window = 0x40185E57,
	.support_shadow = false,
	.need_bypass_shadow = true,
};

const struct mtk_disp_dither_data mt6785_dither_driver_data = {
	.support_shadow = false,
	.need_bypass_shadow = false,
};

const struct mtk_dsi_driver_data mt6785_dsi_driver_data = {
	.reg_cmdq0_ofs = 0x200,
	.reg_cmdq1_ofs = 0x204,
	.reg_vm_cmd_con_ofs = 0x130,
	.reg_vm_cmd_data0_ofs = 0x134,
	.reg_vm_cmd_data10_ofs = 0x180,
	.reg_vm_cmd_data20_ofs = 0x1a0,
	.reg_vm_cmd_data30_ofs = 0x1b0,
	.poll_for_idle = mtk_dsi_poll_for_idle,
	.irq_handler = mtk_dsi_irq_status,
	.esd_eint_compat = "mediatek, DSI_TE-eint",
	.support_shadow = false,
	.need_bypass_shadow = true,
	.need_wait_fifo = true,
	.dsi_buffer = false,
	.buffer_unit = 18,
	.sram_unit = 18,
	.max_vfp = 0,
	.mmclk_by_datarate = mtk_dsi_set_mmclk_by_datarate_V1,
};

#define DISP_REG_CONFIG_MMSYS_CG_CON0_MT6785	0x100
#define DISP_REG_CONFIG_MMSYS_CG_CON1_MT6785	0x110
#define MT6785_DISP_REG_CONFIG_DL_VALID_0	0x8cc
#define MT6785_DISP_REG_CONFIG_DL_VALID_1	0x8d0
#define MT6785_DISP_REG_CONFIG_DL_READY_0	0x8e0
#define MT6785_DISP_REG_CONFIG_DL_READY_1	0x8e4
#define MT6785_DISP_REG_CONFIG_SMI_LARB_GREQ	0x8f4

static const unsigned int mt6785_mutex_mod[DDP_COMPONENT_ID_MAX] = {
	[DDP_COMPONENT_RDMA0] = MT6785_MUTEX_MOD_DISP_RDMA0,
	[DDP_COMPONENT_RDMA1] = MT6785_MUTEX_MOD_DISP_RDMA1,
	[DDP_COMPONENT_OVL0] = MT6785_MUTEX_MOD_DISP_OVL0,
	[DDP_COMPONENT_OVL0_2L] = MT6785_MUTEX_MOD_DISP_OVL0_2L,
	[DDP_COMPONENT_OVL1_2L] = MT6785_MUTEX_MOD_DISP_OVL1_2L,
	[DDP_COMPONENT_WDMA0] = MT6785_MUTEX_MOD_DISP_WDMA0,
	[DDP_COMPONENT_COLOR0] = MT6785_MUTEX_MOD_DISP_COLOR0,
	[DDP_COMPONENT_CCORR0] = MT6785_MUTEX_MOD_DISP_CCORR0,
	[DDP_COMPONENT_AAL0] = MT6785_MUTEX_MOD_DISP_AAL0,
	[DDP_COMPONENT_GAMMA0] = MT6785_MUTEX_MOD_DISP_GAMMA0,
	[DDP_COMPONENT_DITHER0] = MT6785_MUTEX_MOD_DISP_DITHER0,
	[DDP_COMPONENT_PWM0] = MT6785_MUTEX_MOD_DISP_PWM0,
	[DDP_COMPONENT_DSI0] = MT6785_MUTEX_MOD_DISP_DSI0,
	[DDP_COMPONENT_DPI0] = MT6785_MUTEX_MOD_DISP_DPI0,
	[DDP_COMPONENT_POSTMASK0] = MT6785_MUTEX_MOD_DISP_POSTMASK0,
	[DDP_COMPONENT_RSZ0] = MT6785_MUTEX_MOD_DISP_RSZ0,
};

static const unsigned int mt6785_mutex_sof[DDP_MUTEX_SOF_MAX] = {
	[DDP_MUTEX_SOF_SINGLE_MODE] = MT6785_MUTEX_SOF_SINGLE_MODE,
	[DDP_MUTEX_SOF_DSI0] =
		MT6785_MUTEX_SOF_DSI0 | MT6785_MUTEX_EOF_DSI0,
};

const struct mtk_disp_ddp_data mt6785_ddp_driver_data = {
	.mutex_mod = mt6785_mutex_mod,
	.mutex_sof = mt6785_mutex_sof,
	.mutex_mod_reg = {MT6785_DISP_MUTEX0_MOD0, 0},
	.mutex_sof_reg = MT6785_DISP_MUTEX0_SOF,
	.mutex_rst_reg = MT6785_DISP_MUTEX0_RST,
};

const struct mtk_mmsys_reg_data mt6785_mmsys_reg_data = {
	.ovl0_mout_en = MT6785_DISP_REG_CONFIG_DISP_OVL0_MOUT_EN,
	.rdma0_sout_sel_in = MT6785_DISP_REG_CONFIG_DISP_RDMA0_SOUT_SEL_IN,
	.rdma0_sout_color0 = MT6785_RDMA0_SOUT_TO_COLOR0,
};

static const char *ddp_get_mutex_module0_name_mt6785(unsigned int bit)
{
	switch (bit) {
	case 0:
		return "rdma0";
	case 1:
		return "rdma1";
	case 9:
		return "ovl0";
	case 10:
		return "ovl0_2l";
	case 11:
		return "ovl1_2l";
	case 12:
		return "wdma0";
	case 13:
		return "color0";
	case 14:
		return "ccorr0";
	case 15:
		return "aal0";
	case 16:
		return "gamma0";
	case 17:
		return "dither0";
	case 18:
		return "pwm0";
	case 19:
		return "dsi0";
	case 20:
		return "dpi0";
	case 21:
		return "postmask0";
	case 22:
		return "rsz0";
	default:
		return "mutex-unknown";
	}
}

int mtk_ddp_mout_en_MT6785(const struct mtk_mmsys_reg_data *data,
			   enum mtk_ddp_comp_id cur, enum mtk_ddp_comp_id next,
			   unsigned int *addr)
{
	int value;

	if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_OVL0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_2L_WCG_MOUT_EN;
		value = MT6785_OVL0_2L_WCG_MOUT_TO_OVL0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_2L_MOUT_EN;
		value = MT6785_OVL0_2L_MOUT_TO_RDMA0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_2L_MOUT_EN;
		value = MT6785_OVL0_2L_MOUT_TO_WDMA0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_2L_MOUT_EN;
		value = MT6785_OVL0_2L_MOUT_TO_RSZ0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_OVL0_2L) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_WCG_MOUT_EN;
		value = MT6785_OVL0_WCG_MOUT_TO_OVL0_2L;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_MOUT_EN;
		value = MT6785_OVL0_MOUT_TO_RDMA0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_MOUT_EN;
		value = MT6785_OVL0_MOUT_TO_WDMA0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_MOUT_EN;
		value = MT6785_OVL0_MOUT_TO_RSZ0;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_OVL0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_MOUT_EN;
		value = MT6785_RSZ0_MOUT_TO_OVL0;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_OVL0_2L) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_MOUT_EN;
		value = MT6785_RSZ0_MOUT_TO_OVL0_2L;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_MOUT_EN;
		value = MT6785_RSZ0_MOUT_TO_RDMA0;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_MOUT_EN;
		value = MT6785_RSZ0_MOUT_TO_WDMA0;
	} else if (cur == DDP_COMPONENT_DITHER0 && next == DDP_COMPONENT_DSI0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_DITHER0_MOUT_EN;
		value = MT6785_DITHER0_MOUT_TO_DSI0;
	} else if (cur == DDP_COMPONENT_DITHER0 && next == DDP_COMPONENT_DPI0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_DITHER0_MOUT_EN;
		value = MT6785_DITHER0_MOUT_TO_DPI0;
	} else if (cur == DDP_COMPONENT_DITHER0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_DITHER0_MOUT_EN;
		value = MT6785_DITHER0_MOUT_TO_WDMA0;
	} else {
		value = -1;
	}

	return value;
}

int mtk_ddp_sel_in_MT6785(const struct mtk_mmsys_reg_data *data,
			  enum mtk_ddp_comp_id cur, enum mtk_ddp_comp_id next,
			  unsigned int *addr)
{
	int value;

	if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_OVL0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_WCG_SEL_IN;
		value = MT6785_OVL0_WCG_FROM_OVL0_2L;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_OVL0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_WCG_SEL_IN;
		value = MT6785_OVL0_WCG_FROM_RSZ0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_OVL0_2L) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_OVL0_2L_WCG_SEL_IN;
		value = MT6785_OVL0_2L_WCG_FROM_OVL0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_SEL_IN;
		value = MT6785_RSZ0_FROM_OVL0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_SEL_IN;
		value = MT6785_RSZ0_FROM_OVL0_2L;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RSZ_SEL_IN;
		value = MT6785_RSZ0_FROM_RDMA0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_PATH0_SEL_IN;
		value = MT6785_PATH0_FROM_OVL0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_PATH0_SEL_IN;
		value = MT6785_PATH0_FROM_OVL0_2L;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_RDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_PATH0_SEL_IN;
		value = MT6785_PATH0_FROM_RSZ0;
	} else if (cur == DDP_COMPONENT_COLOR0 && next == DDP_COMPONENT_CCORR0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_COLOR_OUT_SEL_IN;
		value = MT6785_CCORR0_FROM_COLOR0;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_CCORR0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_COLOR_OUT_SEL_IN;
		value = MT6785_CCORR0_FROM_RDMA0;
	} else if (cur == DDP_COMPONENT_DITHER0 && next == DDP_COMPONENT_DSI0) {
		*addr = MT6785_DISP_REG_CONFIG_DSI0_SEL_IN;
		value = MT6785_DSI0_FROM_DITHER0;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_DSI0) {
		*addr = MT6785_DISP_REG_CONFIG_DSI0_SEL_IN;
		value = MT6785_DSI0_FROM_RDMA0;
	} else if ((cur == DDP_COMPONENT_OVL0 || cur == DDP_COMPONENT_OVL0_2L ||
		    cur == DDP_COMPONENT_RSZ0 || cur == DDP_COMPONENT_DITHER0) &&
		   next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_WDMA0_SEL_IN;
		value = MT6785_WDMA0_FROM_PRE_SEL;
	} else {
		value = -1;
	}

	return value;
}

int mtk_ddp_sout_sel_MT6785(const struct mtk_mmsys_reg_data *data,
			    enum mtk_ddp_comp_id cur, enum mtk_ddp_comp_id next,
			    unsigned int *addr)
{
	int value;

	if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_DSI0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RDMA0_SOUT_SEL_IN;
		value = MT6785_RDMA0_SOUT_TO_DSI0;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_COLOR0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RDMA0_SOUT_SEL_IN;
		value = MT6785_RDMA0_SOUT_TO_COLOR0;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_CCORR0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RDMA0_SOUT_SEL_IN;
		value = MT6785_RDMA0_SOUT_TO_CCORR0;
	} else if (cur == DDP_COMPONENT_RDMA0 && next == DDP_COMPONENT_RSZ0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_RDMA0_RSZ_IN_SOUT_SEL_IN;
		value = MT6785_RDMA0_RSZ_IN_SOUT_TO_RSZ0;
	} else if (cur == DDP_COMPONENT_OVL0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_OVL_TO_WDMA_SEL_IN;
		value = MT6785_OVL_TO_WDMA_FROM_OVL0;
	} else if (cur == DDP_COMPONENT_OVL0_2L && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_OVL_TO_WDMA_SEL_IN;
		value = MT6785_OVL_TO_WDMA_FROM_OVL0_2L;
	} else if (cur == DDP_COMPONENT_RSZ0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_OVL_TO_WDMA_SEL_IN;
		value = MT6785_OVL_TO_WDMA_FROM_RSZ0;
	} else if (cur == DDP_COMPONENT_DITHER0 && next == DDP_COMPONENT_WDMA0) {
		*addr = MT6785_DISP_REG_CONFIG_DISP_WDMA0_PRE_SEL_IN;
		value = MT6785_WDMA0_PRE_FROM_DITHER0;
	} else {
		value = -1;
	}

	return value;
}

void mutex_dump_analysis_mt6785(struct mtk_disp_mutex *mutex)
{
#define LEN 512
	struct mtk_ddp *ddp =
		container_of(mutex, struct mtk_ddp, mutex[mutex->id]);
	int i, j;
	char mutex_module[LEN] = {'\0'};
	int n;
	unsigned int val;

	DDPDUMP("== DISP Mutex Analysis ==\n");
	for (i = 0; i < 5; i++) {
		unsigned int mod0;

		n = 0;
		mod0 = readl_relaxed(ddp->regs + DISP_REG_MUTEX_MOD(0, ddp->data, i));
		if (mod0 == 0)
			continue;

		val = readl_relaxed(ddp->regs + DISP_REG_MUTEX_SOF(ddp->data, i));
		n += snprintf(mutex_module + n, LEN - n,
			      "MUTEX%d:SOF=%s,EOF=%s,WAIT=%d,module=(", i,
			      mtk_ddp_get_mutex_sof_name(
				      REG_FLD_VAL_GET(SOF_FLD_MUTEX0_SOF, val)),
			      mtk_ddp_get_mutex_sof_name(
				      REG_FLD_VAL_GET(SOF_FLD_MUTEX0_EOF, val)),
			      REG_FLD_VAL_GET(SOF_FLD_MUTEX0_SOF_WAIT, val));

		for (j = 0; j < 32; j++) {
			if (mod0 & (1 << j)) {
				n += snprintf(mutex_module + n, LEN - n, "%s,",
					      ddp_get_mutex_module0_name_mt6785(j));
			}
		}
		DDPDUMP("%s)\n", mutex_module);
	}
#undef LEN
}

void mmsys_config_dump_analysis_mt6785(void __iomem *config_regs)
{
	unsigned int cg0 = readl_relaxed(config_regs + DISP_REG_CONFIG_MMSYS_CG_CON0_MT6785);
	unsigned int cg1 = readl_relaxed(config_regs + DISP_REG_CONFIG_MMSYS_CG_CON1_MT6785);
	unsigned int valid0 = readl_relaxed(config_regs + MT6785_DISP_REG_CONFIG_DL_VALID_0);
	unsigned int valid1 = readl_relaxed(config_regs + MT6785_DISP_REG_CONFIG_DL_VALID_1);
	unsigned int ready0 = readl_relaxed(config_regs + MT6785_DISP_REG_CONFIG_DL_READY_0);
	unsigned int ready1 = readl_relaxed(config_regs + MT6785_DISP_REG_CONFIG_DL_READY_1);
	unsigned int greq = readl_relaxed(config_regs + MT6785_DISP_REG_CONFIG_SMI_LARB_GREQ);

	DDPDUMP("== DISP MMSYS_CONFIG ANALYSIS ==\n");
	DDPDUMP("cg0=0x%08x cg1=0x%08x va0=0x%08x va1=0x%08x rd0=0x%08x rd1=0x%08x greq=0x%08x\n",
		cg0, cg1, valid0, valid1, ready0, ready1, greq);
}

void mt6785_mtk_sodi_config(struct drm_device *drm, enum mtk_ddp_comp_id id,
			    struct cmdq_pkt *handle, void *data)
{
	struct mtk_drm_private *priv = drm->dev_private;
	unsigned int val = 0, mask = 0;
	bool en = *((bool *)data);

	if (id == DDP_COMPONENT_ID_MAX) {
		if (!en)
			return;
		val = 0x0F005506;
		mask = 0xFFFFFFFF;
	} else if (id == DDP_COMPONENT_RDMA0) {
		mask |= (BIT(9) + BIT(16));
		val |= (((!(unsigned int)en) << 9) + ((en) << 16));
	} else if (id == DDP_COMPONENT_RDMA1) {
		mask |= (BIT(11) + BIT(17));
		val |= (((!(unsigned int)en) << 11) + ((en) << 17));
	} else if (id == DDP_COMPONENT_WDMA0) {
		mask |= BIT(18);
		val |= ((en) << 18);
	} else {
		return;
	}

	if (!handle) {
		unsigned int v = readl(priv->config_regs + 0xF8) & ~mask;

		v += (val & mask);
		writel_relaxed(v, priv->config_regs + 0xF8);
	} else {
		cmdq_pkt_write(handle, NULL, priv->config_regs_pa + 0xF8,
			       val, mask);
	}

	if ((id == DDP_COMPONENT_ID_MAX || id == DDP_COMPONENT_RDMA0) && en) {
		/* Match 4.19 ddp_ovl.c: route RDMA0 ultra/pre-ultra to OVLs */
		const unsigned int ultra_val = 0x01110000;
		const unsigned int ultra_mask = 0x0FFF0000;

		if (!handle) {
			unsigned int v = readl(priv->config_regs + 0xF0) & ~ultra_mask;

			writel_relaxed(v | ultra_val, priv->config_regs + 0xF0);
		} else {
			cmdq_pkt_write(handle, NULL, priv->config_regs_pa + 0xF0,
				       ultra_val, ultra_mask);
		}
	}
}

static const enum mtk_ddp_comp_id mt6785_mtk_ddp_main[] = {
	DDP_COMPONENT_OVL0_2L,
	DDP_COMPONENT_OVL0,
	DDP_COMPONENT_RDMA0,
	DDP_COMPONENT_COLOR0,
	DDP_COMPONENT_CCORR0,
	DDP_COMPONENT_AAL0,
	DDP_COMPONENT_GAMMA0,
	DDP_COMPONENT_POSTMASK0,
	DDP_COMPONENT_DITHER0,
	DDP_COMPONENT_DSI0,
};

static const enum mtk_ddp_comp_id mt6785_mtk_ddp_third[] = {
	DDP_COMPONENT_OVL0_2L,
	DDP_COMPONENT_WDMA0,
};

static const struct mtk_addon_module_data mt6785_addon_rsz_data[] = {
	{DISP_RSZ, ADDON_BETWEEN, DDP_COMPONENT_OVL0_2L},
};

static const struct mtk_addon_scenario_data mt6785_addon_main[ADDON_SCN_NR] = {
	[NONE] = {
		.module_num = 0,
		.hrt_type = HRT_TB_TYPE_GENERAL1,
	},
	[ONE_SCALING] = {
		.module_num = ARRAY_SIZE(mt6785_addon_rsz_data),
		.module_data = mt6785_addon_rsz_data,
		.hrt_type = HRT_TB_TYPE_RPO_L0,
	},
	[TWO_SCALING] = {
		.module_num = ARRAY_SIZE(mt6785_addon_rsz_data),
		.module_data = mt6785_addon_rsz_data,
		.hrt_type = HRT_TB_TYPE_GENERAL1,
	},
};

static const struct mtk_addon_scenario_data mt6785_addon_ext[ADDON_SCN_NR] = {
	[NONE] = {
		.module_num = 0,
		.hrt_type = HRT_TB_TYPE_GENERAL0,
	},
	[TRIPLE_DISP] = {
		.module_num = 0,
		.hrt_type = HRT_TB_TYPE_GENERAL0,
	},
};

static const struct mtk_crtc_path_data mt6785_mtk_main_path_data = {
	.path[DDP_MAJOR][0] = mt6785_mtk_ddp_main,
	.path_len[DDP_MAJOR][0] = ARRAY_SIZE(mt6785_mtk_ddp_main),
	.path_req_hrt[DDP_MAJOR][0] = true,
	.wb_path[DDP_MAJOR] = NULL,
	.wb_path_len[DDP_MAJOR] = 0,
	.path[DDP_MINOR][0] = NULL,
	.path_len[DDP_MINOR][0] = 0,
	.path_req_hrt[DDP_MINOR][0] = false,
	.path[DDP_MINOR][1] = NULL,
	.path_len[DDP_MINOR][1] = 0,
	.path_req_hrt[DDP_MINOR][1] = true,
	.addon_data = mt6785_addon_main,
};

static const struct mtk_crtc_path_data mt6785_mtk_third_path_data = {
	.path[DDP_MAJOR][0] = mt6785_mtk_ddp_third,
	.path_len[DDP_MAJOR][0] = ARRAY_SIZE(mt6785_mtk_ddp_third),
	.addon_data = mt6785_addon_ext,
};

static const struct mtk_session_mode_tb mt6785_mode_tb[MTK_DRM_SESSION_NUM] = {
	[MTK_DRM_SESSION_DL] = {
		.en = 1,
		.ddp_mode = {DDP_MAJOR, DDP_NO_USE, DDP_MAJOR},
	},
	[MTK_DRM_SESSION_DOUBLE_DL] = {
		.en = 1,
		.ddp_mode = {DDP_MAJOR, DDP_MAJOR, DDP_MAJOR},
	},
	[MTK_DRM_SESSION_DC_MIRROR] = {
		.en = 1,
		.ddp_mode = {DDP_MINOR, DDP_MAJOR, DDP_NO_USE},
	},
	[MTK_DRM_SESSION_TRIPLE_DL] = {
		.en = 0,
		.ddp_mode = {DDP_MAJOR, DDP_MINOR, DDP_MAJOR},
	},
};

static const struct mtk_fake_eng_reg mt6785_fake_eng_reg[] = {
	{.CG_idx = 0, .CG_bit = 19, .share_port = false},
	{.CG_idx = 1, .CG_bit = 4, .share_port = false},
};

static const struct mtk_fake_eng_data mt6785_fake_eng_data = {
	.fake_eng_num = ARRAY_SIZE(mt6785_fake_eng_reg),
	.fake_eng_reg = mt6785_fake_eng_reg,
};

const struct mtk_mmsys_driver_data mt6785_mmsys_driver_data = {
	.main_path_data = &mt6785_mtk_main_path_data,
	.ext_path_data = &mt6785_mtk_third_path_data,
	.third_path_data = &mt6785_mtk_third_path_data,
	.fake_eng_data = &mt6785_fake_eng_data,
	.mmsys_id = MMSYS_MT6785,
	.mode_tb = mt6785_mode_tb,
	.sodi_config = mt6785_mtk_sodi_config,
	.bypass_infra_ddr_control = false,
	.has_smi_limitation = false,
	.doze_ctrl_pmic = false,
	.can_compress_rgb565 = false,
	.use_infra_mem_res = false,
};

#define RG_DSI_PLL_SDM_SSC_EN_MT6785 BIT(1)

static int mtk_mipi_tx_pll_prepare_mt6785(struct clk_hw *hw)
{
#ifndef CONFIG_FPGA_EARLY_PORTING
	struct mtk_mipi_tx *mipi_tx = mtk_mipi_tx_from_clk_hw(hw);
	unsigned int txdiv, txdiv0, tmp;
	u32 rate;

	DDPDBG("%s+\n", __func__);

	if (mtk_is_mipi_tx_enable(hw)) {
		DDPINFO("%s: mipitx already on\n", __func__);
		return 0;
	}

	rate = (mipi_tx->data_rate_adpt) ? mipi_tx->data_rate_adpt :
		mipi_tx->data_rate / 1000000;

	dev_dbg(mipi_tx->dev, "prepare: %u MHz\n", rate);
	if (rate >= 2000) {
		txdiv = 1;
		txdiv0 = 0;
	} else if (rate >= 1000) {
		txdiv = 2;
		txdiv0 = 1;
	} else if (rate >= 500) {
		txdiv = 4;
		txdiv0 = 2;
	} else if (rate > 250) {
		txdiv = 8;
		txdiv0 = 3;
	} else if (rate >= 125) {
		txdiv = 16;
		txdiv0 = 4;
	} else {
		return -EINVAL;
	}

	writel(0x0, mipi_tx->regs + MIPITX_PRESERVED);
	writel(0x00FF12E0, mipi_tx->regs + MIPITX_PLL_CON4);
	/* BG_LPF_EN / BG_CORE_EN */
	writel(0x3FFF0180, mipi_tx->regs + MIPITX_LANE_CON);
	usleep_range(500, 600);
	writel(0x3FFF0080, mipi_tx->regs + MIPITX_LANE_CON);

	/* Switch OFF SW lane control override so digital DSI owns pins */
	mtk_mipi_tx_update_bits(mipi_tx, mipi_tx->driver_data->d0_sw_ctl_en,
				FLD_DSI_SW_CTL_EN, 0);
	mtk_mipi_tx_update_bits(mipi_tx, mipi_tx->driver_data->d1_sw_ctl_en,
				FLD_DSI_SW_CTL_EN, 0);
	mtk_mipi_tx_update_bits(mipi_tx, mipi_tx->driver_data->d2_sw_ctl_en,
				FLD_DSI_SW_CTL_EN, 0);
	mtk_mipi_tx_update_bits(mipi_tx, mipi_tx->driver_data->d3_sw_ctl_en,
				FLD_DSI_SW_CTL_EN, 0);
	mtk_mipi_tx_update_bits(mipi_tx, mipi_tx->driver_data->ck_sw_ctl_en,
				FLD_DSI_SW_CTL_EN, 0);

	/* SDM_PWR_ON / SDM_ISO_EN */
	mtk_mipi_tx_update_bits(mipi_tx, MIPITX_PLL_PWR,
				FLD_AD_DSI_PLL_SDM_PWR_ON, 1);
	usleep_range(30, 100);
	mtk_mipi_tx_update_bits(mipi_tx, MIPITX_PLL_PWR,
				FLD_AD_DSI_PLL_SDM_ISO_EN, 0);

	tmp = mipi_tx->driver_data->dsi_get_pcw(rate, txdiv);
	writel(tmp, mipi_tx->regs + MIPITX_PLL_CON0);

	mtk_mipi_tx_update_bits(mipi_tx, MIPITX_PLL_CON1,
				FLD_RG_DSI_PLL_POSDIV, txdiv0 << 8);
	mtk_mipi_tx_set_bits(mipi_tx, MIPITX_PLL_CON1,
			     mipi_tx->driver_data->dsi_pll_en);

	usleep_range(50, 100);

	mtk_mipi_tx_set_bits(mipi_tx, MIPITX_SW_CTRL_CON4, 1);

	DDPDBG("%s-\n", __func__);
#endif
	return 0;
}

static void mtk_mipi_tx_pll_unprepare_mt6785(struct clk_hw *hw)
{
#ifndef CONFIG_FPGA_EARLY_PORTING
	struct mtk_mipi_tx *mipi_tx = mtk_mipi_tx_from_clk_hw(hw);

	DDPDBG("%s+\n", __func__);
	dev_dbg(mipi_tx->dev, "unprepare\n");

	mtk_mipi_tx_clear_bits(mipi_tx, MIPITX_PLL_CON1,
			       mipi_tx->driver_data->dsi_pll_en);
	mtk_mipi_tx_clear_bits(mipi_tx, MIPITX_SW_CTRL_CON4, 1);

	mtk_mipi_tx_set_bits(mipi_tx, MIPITX_PLL_PWR, AD_DSI_PLL_SDM_ISO_EN);
	mtk_mipi_tx_clear_bits(mipi_tx, MIPITX_PLL_PWR, AD_DSI_PLL_SDM_PWR_ON);

	writel(0x3FFF0180, mipi_tx->regs + MIPITX_LANE_CON);
	writel(0x3FFF0100, mipi_tx->regs + MIPITX_LANE_CON);

	DDPINFO("%s-\n", __func__);
#endif
}

const struct mtk_mipitx_data mt6785_mipitx_data = {
	.mppll_preserve = (0 << 8),
	.dsi_pll_sdm_pcw_chg = RG_DSI_PLL_SDM_PCW_CHG,
	.dsi_pll_en = RG_DSI_PLL_EN,
	.dsi_ssc_en = RG_DSI_PLL_SDM_SSC_EN_MT6785,
	.ck_sw_ctl_en = MIPITX_CK_SW_CTL_EN,
	.d0_sw_ctl_en = MIPITX_D0_SW_CTL_EN,
	.d1_sw_ctl_en = MIPITX_D1_SW_CTL_EN,
	.d2_sw_ctl_en = MIPITX_D2_SW_CTL_EN,
	.d3_sw_ctl_en = MIPITX_D3_SW_CTL_EN,
	.d0_sw_lptx_pre_oe = MIPITX_D0_SW_LPTX_PRE_OE,
	.d0c_sw_lptx_pre_oe = MIPITX_D0C_SW_LPTX_PRE_OE,
	.d1_sw_lptx_pre_oe = MIPITX_D1_SW_LPTX_PRE_OE,
	.d1c_sw_lptx_pre_oe = MIPITX_D1C_SW_LPTX_PRE_OE,
	.d2_sw_lptx_pre_oe = MIPITX_D2_SW_LPTX_PRE_OE,
	.d2c_sw_lptx_pre_oe = MIPITX_D2C_SW_LPTX_PRE_OE,
	.d3_sw_lptx_pre_oe = MIPITX_D3_SW_LPTX_PRE_OE,
	.d3c_sw_lptx_pre_oe = MIPITX_D3C_SW_LPTX_PRE_OE,
	.ck_sw_lptx_pre_oe = MIPITX_CK_SW_LPTX_PRE_OE,
	.ckc_sw_lptx_pre_oe = MIPITX_CKC_SW_LPTX_PRE_OE,
	.pll_prepare = mtk_mipi_tx_pll_prepare_mt6785,
	.pll_unprepare = mtk_mipi_tx_pll_unprepare_mt6785,
	.dsi_get_pcw = _dsi_get_pcw,
	.dsi_get_data_rate = _dsi_get_data_rate,
	.backup_mipitx_impedance = backup_mipitx_impedance,
	.refill_mipitx_impedance = refill_mipitx_impedance,
	.mipi_tx_ssc_en = mtk_mipi_tx_ssc_en_N6,
};
