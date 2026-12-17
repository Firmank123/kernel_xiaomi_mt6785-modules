// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/of_device.h>
#include <linux/kthread.h>

#include <sspm_ipi.h>
#include <sspm_ipi_pin.h>

#include <linux/arm-smccc.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>

#include "mtk_qos_ipi.h"
#include "mtk_qos_sram.h"
#include "mtk_qos_common.h"

static const struct qos_ipi_cmd qos_legacy_ipi_pin[] = {
	[QOS_IPI_QOS_ENABLE] = {
			.id = 0,
			.valid = true,
		},
	[QOS_IPI_QOS_BOUND] = {
			.id = 0x100,
			.valid = false,
		},
	[QOS_IPI_QOS_BOUND_ENABLE] = {
			.id = 0x100,
			.valid = false,
		},
	[QOS_IPI_QOS_BOUND_STRESS_ENABLE] = {
			.id = 0x100,
			.valid = false,
		},
	[QOS_IPI_SWPM_INIT] = {
			.id = 5,
			.valid = true,
		},
	[QOS_IPI_UPOWER_DATA_TRANSFER] = {
			.id = 6,
			.valid = true,
		},
	[QOS_IPI_UPOWER_DUMP_TABLE] = {
			.id = 7,
			.valid = true,
		},
	[QOS_IPI_GET_GPU_BW] = {
			.id = 8,
			.valid = true,
		},
	[QOS_IPI_SWPM_ENABLE] = {
			.id = 9,
			.valid = true,
		},
	[QOS_IPI_SMI_MET_MON] = {
			.id = 0x100,
			.valid = false,
		},
	[QOS_IPI_SETUP_GPU_INFO] = {
			.id = 0x100,
			.valid = false,
		},
	[QOS_IPI_SWPM_SET_UPDATE_CNT] = {
			.id = 0x100,
			.valid = false,
		},
};

static const struct qos_sram_addr qos_legacy_sram_pin[] = {
	[QOS_DEBUG_0] = {
			.offset = 0x38,
			.valid = true,
		},
	[QOS_DEBUG_1] = {
			.offset = 0x3C,
			.valid = true,
		},
	[QOS_DEBUG_2] = {
			.offset = 0x40,
			.valid = true,
		},
	[QOS_DEBUG_3] = {
			.offset = 0x44,
			.valid = true,
		},
	[QOS_DEBUG_4] = {
			.offset = 0x48,
			.valid = true,
		},
	[MM_SMI_VENC] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_CAM] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_IMG] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_MDP] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_CLK] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_CLR] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_EXE] = {
			.offset = 0x100,
			.valid = false,
		},
	[MM_SMI_DUMP] = {
			.offset = 0x100,
			.valid = false,
		},
	[APU_CLK] = {
			.offset = 0x100,
			.valid = false,
		},
	[APU_BW_NORD] = {
			.offset = 0x100,
			.valid = false,
		},
	[DVFSRC_TIMESTAMP_OFFSET] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_0] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_1] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_2] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_3] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_4] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_5] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_6] = {
			.offset = 0x100,
			.valid = false,
		},
	[CM_STALL_RATIO_ID_7] = {
			.offset = 0x100,
			.valid = false,
		},
	[QOS_TOTAL_BW] = {
			.offset = 0x20,
			.valid = true,
		},
};


static const struct qos_ipi_cmd qos_mt6785_ipi_pin[] = {
	[QOS_IPI_QOS_ENABLE] = {
			.id = 0,
			.valid = true,
		},
	[QOS_IPI_SWPM_INIT] = {
			.id = 5,
			.valid = true,
		},
	[QOS_IPI_UPOWER_DATA_TRANSFER] = {
			.id = 6,
			.valid = true,
		},
	[QOS_IPI_UPOWER_DUMP_TABLE] = {
			.id = 7,
			.valid = true,
		},
	[QOS_IPI_GET_GPU_BW] = {
			.id = 8,
			.valid = true,
		},
	[QOS_IPI_SWPM_ENABLE] = {
			.id = 9,
			.valid = true,
		},
	[QOS_IPI_QOS_BOUND] = {
			.id = 10,
			.valid = true,
		},
	[QOS_IPI_QOS_BOUND_ENABLE] = {
			.id = 11,
			.valid = true,
		},
	[QOS_IPI_QOS_BOUND_STRESS_ENABLE] = {
			.id = 12,
			.valid = true,
		},
	[QOS_IPI_SMI_MET_MON] = {
			.id = 13,
			.valid = true,
		},
	[QOS_IPI_SETUP_GPU_INFO] = {
			.id = 14,
			.valid = true,
		},
	[QOS_IPI_SWPM_SET_UPDATE_CNT] = {
			.id = 15,
			.valid = true,
		},
};

static const struct qos_sram_addr qos_mt6785_sram_pin[] = {
	[QOS_DEBUG_0] = { .offset = 0x0, .valid = true },
	[QOS_DEBUG_1] = { .offset = 0x4, .valid = true },
	[QOS_DEBUG_2] = { .offset = 0x8, .valid = true },
	[QOS_DEBUG_3] = { .offset = 0xC, .valid = true },
	[QOS_DEBUG_4] = { .offset = 0x10, .valid = true },
	[MM_SMI_VENC] = { .offset = 0x20, .valid = true },
	[MM_SMI_CAM] = { .offset = 0x24, .valid = true },
	[MM_SMI_IMG] = { .offset = 0x28, .valid = true },
	[MM_SMI_MDP] = { .offset = 0x2C, .valid = true },
	[MM_SMI_CLK] = { .offset = 0x30, .valid = true },
	[MM_SMI_CLR] = { .offset = 0x34, .valid = true },
	[MM_SMI_EXE] = { .offset = 0x38, .valid = true },
	[MM_SMI_DUMP] = { .offset = 0x3C, .valid = true },
	[APU_CLK] = { .offset = 0x48, .valid = true },
	[APU_BW_NORD] = { .offset = 0x4C, .valid = true },
	[DVFSRC_TIMESTAMP_OFFSET] = { .offset = 0x50, .valid = true },
	[CM_STALL_RATIO_ID_0] = { .offset = 0x60, .valid = true },
	[CM_STALL_RATIO_ID_1] = { .offset = 0x64, .valid = true },
	[CM_STALL_RATIO_ID_2] = { .offset = 0x68, .valid = true },
	[CM_STALL_RATIO_ID_3] = { .offset = 0x6C, .valid = true },
	[CM_STALL_RATIO_ID_4] = { .offset = 0x70, .valid = true },
	[CM_STALL_RATIO_ID_5] = { .offset = 0x74, .valid = true },
	[CM_STALL_RATIO_ID_6] = { .offset = 0x78, .valid = true },
	[CM_STALL_RATIO_ID_7] = { .offset = 0x7C, .valid = true },
	[QOS_TOTAL_BW] = { .offset = 0x100, .valid = false },
};

static const struct mtk_qos_soc qos_mt6785_data = {
	.ipi_pin = qos_mt6785_ipi_pin,
	.sram_pin = qos_mt6785_sram_pin,
};

static const struct mtk_qos_soc qos_legacy_data = {
	.ipi_pin = qos_legacy_ipi_pin,
	.sram_pin = qos_legacy_sram_pin,
};


static int qos_legacy_probe(struct platform_device *pdev)
{
	const struct mtk_qos_soc *soc = of_device_get_match_data(&pdev->dev);

	return mtk_qos_probe(pdev, soc ? soc : &qos_legacy_data);
}


static const struct of_device_id mtk_qos_of_match[] = {
	{
		.compatible = "mediatek,mt6761-qos",
		.data = &qos_legacy_data,
	}, {
		.compatible = "mediatek,mt6765-qos",
		.data = &qos_legacy_data,
	}, {
		.compatible = "mediatek,mt6768-qos",
		.data = &qos_legacy_data,
	}, {
		.compatible = "mediatek,mt6785-qos",
		.data = &qos_mt6785_data,
	}, {
		/* sentinel */
	},
};

static int qos_legacy_remove(struct platform_device *pdev)
{
	return 0;
}


static struct platform_driver qos_legacy_platdrv = {
	.probe	= qos_legacy_probe,
	.remove	= qos_legacy_remove,
	.driver	= {
		.name	= "qos_legacy",
		.of_match_table = mtk_qos_of_match,
	},
};

static int __init qos_legacy_init(void)
{
	int ret = 0;

	ret = platform_driver_register(&qos_legacy_platdrv);

	return ret;
}

late_initcall(qos_legacy_init)

static void __exit qos_legacy_exit(void)
{
	platform_driver_unregister(&qos_legacy_platdrv);
}
module_exit(qos_legacy_exit)
