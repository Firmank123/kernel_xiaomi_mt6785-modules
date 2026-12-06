// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/compat.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include "inc/cam_qos.h"

/* MT6785 ISP clock OPP steps (Hz) */
static const unsigned int mt6785_isp_clk_steps[] = {
	320000000,
	416000000,
	546000000,
};

static unsigned int target_clk = 546000000;

int ISP_SetPMQOS(enum E_QOS_OP cmd, enum ISP_IRQ_TYPE_ENUM module,
		 unsigned int *pvalue)
{
	int i;

	switch (cmd) {
	case E_BW_REMOVE:
	case E_BW_ADD:
	case E_BW_UPDATE:
	case E_BW_CLR:
	case E_CLK_ADD:
	case E_CLK_CLR:
	case E_CLK_REMOVE:
		return 0;
	case E_CLK_UPDATE:
		if (pvalue && *pvalue)
			target_clk = *pvalue;
		return 0;
	case E_CLK_SUPPORTED:
		if (!pvalue)
			return -EINVAL;
		for (i = 0; i < ARRAY_SIZE(mt6785_isp_clk_steps); i++)
			pvalue[i] = mt6785_isp_clk_steps[i];
		target_clk = mt6785_isp_clk_steps[ARRAY_SIZE(mt6785_isp_clk_steps) - 1];
		return ARRAY_SIZE(mt6785_isp_clk_steps);
	case E_CLK_CUR:
		if (!pvalue)
			return -EINVAL;
		pvalue[0] = target_clk;
		pvalue[1] = target_clk;
		return 0;
	default:
		return -EINVAL;
	}
}

int SV_SetPMQOS(enum E_QOS_OP cmd, enum ISP_IRQ_TYPE_ENUM module,
		unsigned int *pvalue)
{
	switch (cmd) {
	case E_BW_REMOVE:
	case E_BW_ADD:
	case E_BW_UPDATE:
	case E_BW_CLR:
		return 0;
	default:
		return -EINVAL;
	}
}
