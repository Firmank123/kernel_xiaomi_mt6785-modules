// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019-2021 MediaTek Inc.
 */

#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>

#include "cmdq_reg.h"
#include "mdp_common.h"
#include "iommu_debug.h"
#undef MTK_M4U_ID
#include <dt-bindings/memory/mt6785-larb-port.h>
#include "mtk-interconnect.h"
#include <soc/mediatek/smi.h>
#include "mdp_engine_mt6785.h"
#include "mdp_base_mt6785.h"
#include <cmdq-util.h>
#include "cmdq_device.h"
#ifdef CMDQ_SECURE_PATH_SUPPORT
#include "cmdq-sec-iwc-common.h"
#endif

/* iommu larb (MDP RDMA0/1 and WROT0/1 live on SMI LARB1 on MT6785) */
static struct device *larb1;
int gCmdqRdmaPrebuiltSupport;
int gMdpRegMSBSupport;
#if IS_ENABLED(CONFIG_DEVICE_MODULES_MTK_SMI)
static atomic_t mdp_smi_clk_usage;
#endif

#define CMDQ_FOREACH_MODULE_PRINT(ACTION)\
{		\
ACTION(CMDQ_ENG_ISP_IMGI,   ISP_IMGI)	\
ACTION(CMDQ_ENG_MDP_RDMA0,  MDP_RDMA0)	\
ACTION(CMDQ_ENG_MDP_RDMA1,  MDP_RDMA1)	\
ACTION(CMDQ_ENG_MDP_RSZ0,   MDP_RSZ0)	\
ACTION(CMDQ_ENG_MDP_RSZ1,   MDP_RSZ1)	\
ACTION(CMDQ_ENG_MDP_TDSHP0, MDP_TDSHP0)	\
ACTION(CMDQ_ENG_MDP_AAL0,   MDP_AAL0)	\
ACTION(CMDQ_ENG_MDP_HDR0,   MDP_HDR0)	\
ACTION(CMDQ_ENG_MDP_WROT0,  MDP_WROT0)	\
ACTION(CMDQ_ENG_MDP_WROT1,  MDP_WROT1)	\
}

struct CmdqMdpModuleBaseVA {
	long MDP_RDMA0;
	long MDP_RDMA1;
	long MDP_RSZ0;
	long MDP_RSZ1;
	long MDP_TDSHP;
	long MDP_COLOR;
	long MDP_AAL;
	long MDP_HDR;
	long MDP_WROT0;
	long MDP_WROT1;
	long VENC;
	long MM_MUTEX;
};
static struct CmdqMdpModuleBaseVA gCmdqMdpModuleBaseVA;

struct CmdqMdpModuleClock {
	struct clk *clk_CAM_MDP_TX;
	struct clk *clk_CAM_MDP_RX;
	struct clk *clk_CAM_MDP2_TX;
	struct clk *clk_CAM_MDP2_RX;
	struct clk *clk_MDP_RDMA0;
	struct clk *clk_MDP_RDMA1;
	struct clk *clk_MDP_RSZ0;
	struct clk *clk_MDP_RSZ1;
	struct clk *clk_MDP_WROT0;
	struct clk *clk_MDP_WROT1;
	struct clk *clk_MDP_TDSHP;
	struct clk *clk_MDP_COLOR;
	struct clk *clk_MDP_AAL;
	struct clk *clk_MDP_HDR;
};
static struct CmdqMdpModuleClock gCmdqMdpModuleClock;

#define IMP_ENABLE_MDP_HW_CLOCK(FN_NAME, HW_NAME)	\
static uint32_t cmdq_mdp_enable_clock_##FN_NAME(bool enable)	\
{		\
	return cmdq_dev_enable_device_clock(enable,	\
		gCmdqMdpModuleClock.clk_##HW_NAME, #HW_NAME "-clk");	\
}
#define IMP_MDP_HW_CLOCK_IS_ENABLE(FN_NAME, HW_NAME)	\
static bool cmdq_mdp_clock_is_enable_##FN_NAME(void)	\
{		\
	return cmdq_dev_device_clock_is_enable(		\
		gCmdqMdpModuleClock.clk_##HW_NAME);	\
}

IMP_ENABLE_MDP_HW_CLOCK(CAM_MDP_TX, CAM_MDP_TX);
IMP_ENABLE_MDP_HW_CLOCK(CAM_MDP_RX, CAM_MDP_RX);
IMP_ENABLE_MDP_HW_CLOCK(CAM_MDP2_TX, CAM_MDP2_TX);
IMP_ENABLE_MDP_HW_CLOCK(CAM_MDP2_RX, CAM_MDP2_RX);
IMP_ENABLE_MDP_HW_CLOCK(MDP_RDMA0, MDP_RDMA0);
IMP_ENABLE_MDP_HW_CLOCK(MDP_RDMA1, MDP_RDMA1);
IMP_ENABLE_MDP_HW_CLOCK(MDP_RSZ0, MDP_RSZ0);
IMP_ENABLE_MDP_HW_CLOCK(MDP_RSZ1, MDP_RSZ1);
IMP_ENABLE_MDP_HW_CLOCK(MDP_AAL, MDP_AAL);
IMP_ENABLE_MDP_HW_CLOCK(MDP_HDR, MDP_HDR);
IMP_ENABLE_MDP_HW_CLOCK(MDP_WROT0, MDP_WROT0);
IMP_ENABLE_MDP_HW_CLOCK(MDP_WROT1, MDP_WROT1);
IMP_ENABLE_MDP_HW_CLOCK(MDP_TDSHP0, MDP_TDSHP);
IMP_ENABLE_MDP_HW_CLOCK(MDP_COLOR0, MDP_COLOR);

IMP_MDP_HW_CLOCK_IS_ENABLE(CAM_MDP_TX, CAM_MDP_TX);
IMP_MDP_HW_CLOCK_IS_ENABLE(CAM_MDP2_TX, CAM_MDP2_TX);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_RDMA0, MDP_RDMA0);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_RDMA1, MDP_RDMA1);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_RSZ0, MDP_RSZ0);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_RSZ1, MDP_RSZ1);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_AAL, MDP_AAL);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_HDR, MDP_HDR);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_WROT0, MDP_WROT0);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_WROT1, MDP_WROT1);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_TDSHP0, MDP_TDSHP);
IMP_MDP_HW_CLOCK_IS_ENABLE(MDP_COLOR0, MDP_COLOR);
#undef IMP_ENABLE_MDP_HW_CLOCK
#undef IMP_MDP_HW_CLOCK_IS_ENABLE

static const uint64_t gCmdqEngineGroupBits[CMDQ_MAX_GROUP_COUNT] = {
	CMDQ_ENG_ISP_GROUP_BITS,
	CMDQ_ENG_MDP_GROUP_BITS,
	CMDQ_ENG_DISP_GROUP_BITS,
	CMDQ_ENG_JPEG_GROUP_BITS,
	CMDQ_ENG_VENC_GROUP_BITS,
	CMDQ_ENG_DPE_GROUP_BITS,
	CMDQ_ENG_RSC_GROUP_BITS,
	CMDQ_ENG_GEPF_GROUP_BITS,
	CMDQ_ENG_WPE_GROUP_BITS,
	CMDQ_ENG_OWE_GROUP_BITS,
	CMDQ_ENG_MFB_GROUP_BITS,
};

#define MMSYS_CONFIG_BASE	cmdq_mdp_get_module_base_VA_MMSYS_CONFIG()
#define MDP_RDMA0_BASE		(gCmdqMdpModuleBaseVA.MDP_RDMA0)
#define MDP_RDMA1_BASE		(gCmdqMdpModuleBaseVA.MDP_RDMA1)
#define MDP_RSZ0_BASE		(gCmdqMdpModuleBaseVA.MDP_RSZ0)
#define MDP_RSZ1_BASE		(gCmdqMdpModuleBaseVA.MDP_RSZ1)
#define MDP_TDSHP_BASE		(gCmdqMdpModuleBaseVA.MDP_TDSHP)
#define MDP_COLOR_BASE		(gCmdqMdpModuleBaseVA.MDP_COLOR)
#define MDP_AAL_BASE		(gCmdqMdpModuleBaseVA.MDP_AAL)
#define MDP_HDR_BASE		(gCmdqMdpModuleBaseVA.MDP_HDR)
#define MDP_WROT0_BASE		(gCmdqMdpModuleBaseVA.MDP_WROT0)
#define MDP_WROT1_BASE		(gCmdqMdpModuleBaseVA.MDP_WROT1)
#define VENC_BASE		(gCmdqMdpModuleBaseVA.VENC)
#define MM_MUTEX_BASE		(gCmdqMdpModuleBaseVA.MM_MUTEX)

struct RegDef {
	int offset;
	const char *name;
};

static void cmdq_mdp_dump_mmsys_config(const struct cmdqRecStruct *handle)
{
	int i;
	uint32_t value;
	static const struct RegDef configRegisters[] = {
		{0x100, "MMSYS Clock Gating Config_0"},
		{0x110, "MMSYS Clock Gating Config_1"},
		{0xF00, "ISP_MOUT_EN"},
		{0xF04, "MDP_RDMA0_MOUT_EN"},
		{0xF08, "MDP_RDMA1_MOUT_EN"},
		{0xF0C, "MDP_PRZ0_MOUT_EN"},
		{0xF10, "MDP_PRZ1_MOUT_EN"},
		{0xF14, "MDP_COLOR_MOUT_EN"},
		{0xF18, "IPU_MOUT_EN"},
		{0xF38, "MDP_PRZ0_SEL_IN"},
		{0xF3C, "MDP_PRZ1_SEL_IN"},
		{0xF40, "MDP_TDSHP_SEL_IN"},
		{0xF44, "MDP_PATH0_SEL_IN"},
		{0xF48, "MDP_PATH1_SEL_IN"},
		{0xF4C, "MDP_WROT0_SEL_IN"},
		{0xF50, "MDP_WROT1_SEL_IN"},
		{0xF54, "MDP_COLOR_OUT_SEL_IN"},
		{0xF58, "MDP_AAL_SEL_IN"},
		{0xF5C, "MDP_HDR_SEL_IN"},
		{0xFB0, "MDP_DL_VALID_0"},
		{0xFB4, "MDP_DL_VALID_1"},
		{0xFC0, "MDP_DL_READY_0"},
		{0xFC4, "MDP_DL_READY_1"},
		{0x0F0, "MMSYS_MISC"},
	};

	if (!(handle->engineFlag & CMDQ_ENG_MDP_GROUP_BITS))
		return;

	CMDQ_ERR("==========[CMDQ] MMSYS_CONFIG ==========\n");
	if (!MMSYS_CONFIG_BASE) {
		CMDQ_ERR("mmsys not mapped\n");
		return;
	}

	for (i = 0; i < ARRAY_SIZE(configRegisters); i++) {
		value = CMDQ_REG_GET32(MMSYS_CONFIG_BASE + configRegisters[i].offset);
		CMDQ_ERR("%s: 0x%08x\n", configRegisters[i].name, value);
	}
}

static int32_t cmdq_mdp_reset_with_mmsys(const uint64_t engineToResetAgain)
{
	long MMSYS_SW0_RST_B_REG = MMSYS_CONFIG_BASE + 0x140;
	long MMSYS_SW1_RST_B_REG = MMSYS_CONFIG_BASE + 0x144;
	int i;
	uint32_t reset_bits0 = 0, reset_bits1 = 0;
	static const int engineResetBit0[32] = {
		-1, -1, -1,
		CMDQ_ENG_MDP_CAMIN,	/* bit  3 : CAM_MDP */
		CMDQ_ENG_MDP_CAMIN2,	/* bit  4 : CAM2_MDP */
		CMDQ_ENG_MDP_RDMA0,	/* bit  5 : MDP_RDMA0 */
		CMDQ_ENG_MDP_RDMA1,	/* bit  6 : MDP_RDMA1 */
		CMDQ_ENG_MDP_RSZ0,	/* bit  7 : MDP_RSZ0 */
		CMDQ_ENG_MDP_RSZ1,	/* bit  8 : MDP_RSZ1 */
		CMDQ_ENG_MDP_TDSHP0,	/* bit  9 : MDP_TDSHP0 */
		CMDQ_ENG_MDP_WROT0,	/* bit 10 : MDP_WROT0 */
		CMDQ_ENG_MDP_WROT1,	/* bit 11 : MDP_WROT1 */
		[12 ... 31] = -1
	};
	static const int engineResetBit1[32] = {
		[0 ... 9] = -1,
		CMDQ_ENG_MDP_CAMIN,	/* bit 10 : CAM_MDP */
		CMDQ_ENG_MDP_CAMIN2,	/* bit 11 : CAM2_MDP */
		-1, -1,
		CMDQ_ENG_MDP_AAL0,	/* bit 14 : MDP_AAL */
		CMDQ_ENG_MDP_HDR0,	/* bit 15 : MDP_HDR */
		[16 ... 31] = -1
	};

	if (!MMSYS_CONFIG_BASE)
		return 0;

	for (i = 0; i < 32; ++i) {
		if (engineResetBit0[i] >= 0 &&
		    (engineToResetAgain & (1LL << engineResetBit0[i])))
			reset_bits0 |= (1U << i);
		if (engineResetBit1[i] >= 0 &&
		    (engineToResetAgain & (1LL << engineResetBit1[i])))
			reset_bits1 |= (1U << i);
	}
	if (reset_bits0) {
		CMDQ_REG_SET32(MMSYS_SW0_RST_B_REG, ~reset_bits0);
		CMDQ_REG_SET32(MMSYS_SW0_RST_B_REG, ~0U);
	}
	if (reset_bits1) {
		CMDQ_REG_SET32(MMSYS_SW1_RST_B_REG, ~reset_bits1);
		CMDQ_REG_SET32(MMSYS_SW1_RST_B_REG, ~0U);
	}
	return 0;
}

static int cmdq_TranslationFault_callback(int port, dma_addr_t mva, void *data)
{
	char dispatchModel[MDP_DISPATCH_KEY_STR_LEN] = "MDP";

	CMDQ_ERR("================= [MDP M4U] Dump Begin ================\n");
	CMDQ_ERR("[MDP M4U]fault call port=%d, mva=%pa\n", port, &mva);
	cmdq_core_dump_tasks_info();
	switch (port) {
	case M4U_PORT_MDP_RDMA0:
		cmdq_mdp_dump_rdma(MDP_RDMA0_BASE, "RDMA0");
		break;
	case M4U_PORT_MDP_RDMA1:
		cmdq_mdp_dump_rdma(MDP_RDMA1_BASE, "RDMA1");
		break;
	case M4U_PORT_MDP_WROT0_R:
	case M4U_PORT_MDP_WROT0_W:
		cmdq_mdp_dump_rot(MDP_WROT0_BASE, "WROT0");
		break;
	case M4U_PORT_MDP_WROT1_R:
	case M4U_PORT_MDP_WROT1_W:
		cmdq_mdp_dump_rot(MDP_WROT1_BASE, "WROT1");
		break;
	default:
		CMDQ_ERR("[MDP M4U]fault callback port %d\n", port);
		break;
	}
	cmdq_mdp_check_TF_address(mva, dispatchModel);
	CMDQ_ERR("================= [MDP M4U] Dump End ================\n");
	return 0;
}

static void cmdq_mdp_init_module_base_VA(void)
{
	memset(&gCmdqMdpModuleBaseVA, 0, sizeof(gCmdqMdpModuleBaseVA));

	gCmdqMdpModuleBaseVA.MDP_RDMA0 = cmdq_dev_alloc_reference_VA_by_name("mdp_rdma0");
	gCmdqMdpModuleBaseVA.MDP_RDMA1 = cmdq_dev_alloc_reference_VA_by_name("mdp_rdma1");
	gCmdqMdpModuleBaseVA.MDP_RSZ0 = cmdq_dev_alloc_reference_VA_by_name("mdp_rsz0");
	gCmdqMdpModuleBaseVA.MDP_RSZ1 = cmdq_dev_alloc_reference_VA_by_name("mdp_rsz1");
	gCmdqMdpModuleBaseVA.MDP_WROT0 = cmdq_dev_alloc_reference_VA_by_name("mdp_wrot0");
	gCmdqMdpModuleBaseVA.MDP_WROT1 = cmdq_dev_alloc_reference_VA_by_name("mdp_wrot1");
	gCmdqMdpModuleBaseVA.MDP_TDSHP = cmdq_dev_alloc_reference_VA_by_name("mdp_tdshp0");
	gCmdqMdpModuleBaseVA.MDP_COLOR = cmdq_dev_alloc_reference_VA_by_name("mdp_color0");
	gCmdqMdpModuleBaseVA.MDP_AAL = cmdq_dev_alloc_reference_VA_by_name("mdp_aal0");
	gCmdqMdpModuleBaseVA.MDP_HDR = cmdq_dev_alloc_reference_VA_by_name("mdp_hdr0");
	gCmdqMdpModuleBaseVA.MM_MUTEX = cmdq_dev_alloc_reference_VA_by_name("mm-mutex");
}

static void cmdq_mdp_deinit_module_base_VA(void)
{
	cmdq_dev_free_module_base_VA(MDP_RDMA0_BASE);
	cmdq_dev_free_module_base_VA(MDP_RDMA1_BASE);
	cmdq_dev_free_module_base_VA(MDP_RSZ0_BASE);
	cmdq_dev_free_module_base_VA(MDP_RSZ1_BASE);
	cmdq_dev_free_module_base_VA(MDP_WROT0_BASE);
	cmdq_dev_free_module_base_VA(MDP_WROT1_BASE);
	cmdq_dev_free_module_base_VA(MDP_TDSHP_BASE);
	cmdq_dev_free_module_base_VA(MDP_COLOR_BASE);
	cmdq_dev_free_module_base_VA(MDP_AAL_BASE);
	cmdq_dev_free_module_base_VA(MDP_HDR_BASE);
	memset(&gCmdqMdpModuleBaseVA, 0, sizeof(gCmdqMdpModuleBaseVA));
}

static bool cmdq_mdp_clock_is_on(u32 engine)
{
	switch (engine) {
	case CMDQ_ENG_MDP_CAMIN:
		return cmdq_mdp_clock_is_enable_CAM_MDP_TX();
	case CMDQ_ENG_MDP_CAMIN2:
		return cmdq_mdp_clock_is_enable_CAM_MDP2_TX();
	case CMDQ_ENG_MDP_RDMA0:
		return cmdq_mdp_clock_is_enable_MDP_RDMA0();
	case CMDQ_ENG_MDP_RDMA1:
		return cmdq_mdp_clock_is_enable_MDP_RDMA1();
	case CMDQ_ENG_MDP_RSZ0:
		return cmdq_mdp_clock_is_enable_MDP_RSZ0();
	case CMDQ_ENG_MDP_RSZ1:
		return cmdq_mdp_clock_is_enable_MDP_RSZ1();
	case CMDQ_ENG_MDP_WROT0:
		return cmdq_mdp_clock_is_enable_MDP_WROT0();
	case CMDQ_ENG_MDP_WROT1:
		return cmdq_mdp_clock_is_enable_MDP_WROT1();
	case CMDQ_ENG_MDP_TDSHP0:
		return cmdq_mdp_clock_is_enable_MDP_TDSHP0();
	case CMDQ_ENG_MDP_COLOR0:
		return cmdq_mdp_clock_is_enable_MDP_COLOR0();
	case CMDQ_ENG_MDP_AAL0:
		return cmdq_mdp_clock_is_enable_MDP_AAL();
	case CMDQ_ENG_MDP_HDR0:
		return cmdq_mdp_clock_is_enable_MDP_HDR();
	default:
		return false;
	}
}

static void cmdq_mdp_enable_clock(bool enable, u32 engine)
{
	switch (engine) {
	case CMDQ_ENG_MDP_CAMIN:
		cmdq_mdp_enable_clock_CAM_MDP_TX(enable);
		cmdq_mdp_enable_clock_CAM_MDP_RX(enable);
		break;
	case CMDQ_ENG_MDP_CAMIN2:
		cmdq_mdp_enable_clock_CAM_MDP2_TX(enable);
		cmdq_mdp_enable_clock_CAM_MDP2_RX(enable);
		break;
	case CMDQ_ENG_MDP_RDMA0:
		cmdq_mdp_enable_clock_MDP_RDMA0(enable);
		break;
	case CMDQ_ENG_MDP_RDMA1:
		cmdq_mdp_enable_clock_MDP_RDMA1(enable);
		break;
	case CMDQ_ENG_MDP_RSZ0:
		cmdq_mdp_enable_clock_MDP_RSZ0(enable);
		break;
	case CMDQ_ENG_MDP_RSZ1:
		cmdq_mdp_enable_clock_MDP_RSZ1(enable);
		break;
	case CMDQ_ENG_MDP_WROT0:
		cmdq_mdp_enable_clock_MDP_WROT0(enable);
		break;
	case CMDQ_ENG_MDP_WROT1:
		cmdq_mdp_enable_clock_MDP_WROT1(enable);
		break;
	case CMDQ_ENG_MDP_TDSHP0:
		cmdq_mdp_enable_clock_MDP_TDSHP0(enable);
		break;
	case CMDQ_ENG_MDP_COLOR0:
		cmdq_mdp_enable_clock_MDP_COLOR0(enable);
		break;
	case CMDQ_ENG_MDP_AAL0:
		cmdq_mdp_enable_clock_MDP_AAL(enable);
		break;
	case CMDQ_ENG_MDP_HDR0:
		cmdq_mdp_enable_clock_MDP_HDR(enable);
		break;
	default:
		break;
	}
}

static void cmdq_mdp_init_module_clk(void)
{
	cmdq_dev_get_module_clock_by_name("mdpsys_config", "CAM_MDP_TX",
					  &gCmdqMdpModuleClock.clk_CAM_MDP_TX);
	cmdq_dev_get_module_clock_by_name("mdpsys_config", "CAM_MDP_RX",
					  &gCmdqMdpModuleClock.clk_CAM_MDP_RX);
	cmdq_dev_get_module_clock_by_name("mdpsys_config", "CAM_MDP2_TX",
					  &gCmdqMdpModuleClock.clk_CAM_MDP2_TX);
	cmdq_dev_get_module_clock_by_name("mdpsys_config", "CAM_MDP2_RX",
					  &gCmdqMdpModuleClock.clk_CAM_MDP2_RX);
	cmdq_dev_get_module_clock_by_name("mdp_rdma0", "MDP_RDMA0",
					  &gCmdqMdpModuleClock.clk_MDP_RDMA0);
	cmdq_dev_get_module_clock_by_name("mdp_rdma1", "MDP_RDMA1",
					  &gCmdqMdpModuleClock.clk_MDP_RDMA1);
	cmdq_dev_get_module_clock_by_name("mdp_rsz0", "MDP_RSZ0",
					  &gCmdqMdpModuleClock.clk_MDP_RSZ0);
	cmdq_dev_get_module_clock_by_name("mdp_rsz1", "MDP_RSZ1",
					  &gCmdqMdpModuleClock.clk_MDP_RSZ1);
	cmdq_dev_get_module_clock_by_name("mdp_wrot0", "MDP_WROT0",
					  &gCmdqMdpModuleClock.clk_MDP_WROT0);
	cmdq_dev_get_module_clock_by_name("mdp_wrot1", "MDP_WROT1",
					  &gCmdqMdpModuleClock.clk_MDP_WROT1);
	cmdq_dev_get_module_clock_by_name("mdp_tdshp0", "MDP_TDSHP",
					  &gCmdqMdpModuleClock.clk_MDP_TDSHP);
	cmdq_dev_get_module_clock_by_name("mdp_aal0", "MDP_AAL",
					  &gCmdqMdpModuleClock.clk_MDP_AAL);
	cmdq_dev_get_module_clock_by_name("mdp_hdr0", "MDP_HDR",
					  &gCmdqMdpModuleClock.clk_MDP_HDR);
}

static void cmdq_mdp_dump_rsz(const unsigned long base, const char *label)
{
	uint32_t value[8] = { 0 };

	if (!base)
		return;
	value[0] = CMDQ_REG_GET32(base + 0x004);
	value[1] = CMDQ_REG_GET32(base + 0x008);
	value[2] = CMDQ_REG_GET32(base + 0x010);
	value[3] = CMDQ_REG_GET32(base + 0x014);
	value[4] = CMDQ_REG_GET32(base + 0x018);
	CMDQ_ERR("=============== [CMDQ] %s Status ===============\n", label);
	CMDQ_ERR("RSZ_CTRL1: 0x%08x, CTRL2: 0x%08x, IN_SIZE: 0x%08x, OUT_SIZE: 0x%08x\n",
		 value[0], value[1], value[2], value[3]);
}

static void cmdq_mdp_dump_tdshp(const unsigned long base, const char *label)
{
	if (!base)
		return;
	CMDQ_ERR("=============== [CMDQ] %s Status ===============\n", label);
	CMDQ_ERR("TDSHP_CTRL: 0x%08x, STATUS: 0x%08x\n",
		 CMDQ_REG_GET32(base + 0x110), CMDQ_REG_GET32(base + 0x108));
}

int32_t cmdqMdpClockOn(uint64_t engineFlag)
{
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_CAMIN);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_CAMIN2);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_RDMA0);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_RDMA1);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_RSZ0);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_RSZ1);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_TDSHP0);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_WROT0);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_WROT1);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_AAL0);
	cmdq_mdp_enable(engineFlag, CMDQ_ENG_MDP_HDR0);
	return 0;
}

int32_t cmdqMdpDumpInfo(uint64_t engineFlag, int logLevel)
{
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA0))
		cmdq_mdp_dump_rdma(MDP_RDMA0_BASE, "RDMA0");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA1))
		cmdq_mdp_dump_rdma(MDP_RDMA1_BASE, "RDMA1");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ0))
		cmdq_mdp_dump_rsz(MDP_RSZ0_BASE, "RSZ0");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ1))
		cmdq_mdp_dump_rsz(MDP_RSZ1_BASE, "RSZ1");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_TDSHP0))
		cmdq_mdp_dump_tdshp(MDP_TDSHP_BASE, "TDSHP0");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT0))
		cmdq_mdp_dump_rot(MDP_WROT0_BASE, "WROT0");
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT1))
		cmdq_mdp_dump_rot(MDP_WROT1_BASE, "WROT1");
	return 0;
}

enum MOUT_BITS {
	MOUT_BITS_IPU_MDP = 8,
	MOUT_BITS_ISP_MDP = 9,
	MOUT_BITS_MDP_AAL = 10,
	MOUT_BITS_MDP_COLOR = 11,
	MOUT_BITS_MDP_RDMA0 = 12,
	MOUT_BITS_MDP_RDMA1 = 13,
	MOUT_BITS_MDP_PRZ0 = 14,
	MOUT_BITS_MDP_PRZ1 = 15,
};

int32_t cmdqMdpResetEng(uint64_t engineFlag)
{
	int status = 0;
	int64_t engineToResetAgain = 0LL;
	uint32_t mout_bits_old = 0, mout_bits = 0;
	long MMSYS_MOUT_RST_REG = MMSYS_CONFIG_BASE + 0x050;

	if (!MMSYS_CONFIG_BASE)
		return 0;

	mout_bits_old = CMDQ_REG_GET32(MMSYS_MOUT_RST_REG);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA0)) {
		mout_bits |= (1U << MOUT_BITS_MDP_RDMA0);
		if (MDP_RDMA0_BASE) {
			status = cmdq_mdp_loop_reset(CMDQ_ENG_MDP_RDMA0,
				MDP_RDMA0_BASE + 0x8, MDP_RDMA0_BASE + 0x408,
				0x7FF00, 0x100, false);
			if (status)
				engineToResetAgain |= (1LL << CMDQ_ENG_MDP_RDMA0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA1)) {
		mout_bits |= (1U << MOUT_BITS_MDP_RDMA1);
		if (MDP_RDMA1_BASE) {
			status = cmdq_mdp_loop_reset(CMDQ_ENG_MDP_RDMA1,
				MDP_RDMA1_BASE + 0x8, MDP_RDMA1_BASE + 0x408,
				0x7FF00, 0x100, false);
			if (status)
				engineToResetAgain |= (1LL << CMDQ_ENG_MDP_RDMA1);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ0)) {
		mout_bits |= (1U << MOUT_BITS_MDP_PRZ0);
		if (MDP_RSZ0_BASE && cmdq_mdp_clock_is_on(CMDQ_ENG_MDP_RSZ0)) {
			CMDQ_REG_SET32(MDP_RSZ0_BASE, 0x0);
			CMDQ_REG_SET32(MDP_RSZ0_BASE, 0x10000);
			CMDQ_REG_SET32(MDP_RSZ0_BASE, 0x0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ1)) {
		mout_bits |= (1U << MOUT_BITS_MDP_PRZ1);
		if (MDP_RSZ1_BASE && cmdq_mdp_clock_is_on(CMDQ_ENG_MDP_RSZ1)) {
			CMDQ_REG_SET32(MDP_RSZ1_BASE, 0x0);
			CMDQ_REG_SET32(MDP_RSZ1_BASE, 0x10000);
			CMDQ_REG_SET32(MDP_RSZ1_BASE, 0x0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT0)) {
		if (MDP_WROT0_BASE) {
			status = cmdq_mdp_loop_reset(CMDQ_ENG_MDP_WROT0,
				MDP_WROT0_BASE + 0x10, MDP_WROT0_BASE + 0x14,
				0x1, 0x1, true);
			if (status)
				engineToResetAgain |= (1LL << CMDQ_ENG_MDP_WROT0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT1)) {
		if (MDP_WROT1_BASE) {
			status = cmdq_mdp_loop_reset(CMDQ_ENG_MDP_WROT1,
				MDP_WROT1_BASE + 0x10, MDP_WROT1_BASE + 0x14,
				0x1, 0x1, true);
			if (status)
				engineToResetAgain |= (1LL << CMDQ_ENG_MDP_WROT1);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_TDSHP0)) {
		if (MDP_TDSHP_BASE && cmdq_mdp_clock_is_on(CMDQ_ENG_MDP_TDSHP0)) {
			CMDQ_REG_SET32(MDP_TDSHP_BASE + 0x100, 0x0);
			CMDQ_REG_SET32(MDP_TDSHP_BASE + 0x100, 0x2);
			CMDQ_REG_SET32(MDP_TDSHP_BASE + 0x100, 0x0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_AAL0)) {
		mout_bits |= (1U << MOUT_BITS_MDP_AAL);
		if (MDP_AAL_BASE && cmdq_mdp_clock_is_on(CMDQ_ENG_MDP_AAL0)) {
			CMDQ_REG_SET32(MDP_AAL_BASE + 0x04, 0x1);
			CMDQ_REG_SET32(MDP_AAL_BASE + 0x04, 0x0);
		}
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_CAMIN))
		mout_bits |= (1U << MOUT_BITS_ISP_MDP);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_CAMIN2))
		mout_bits |= (1U << MOUT_BITS_IPU_MDP);

	if (engineToResetAgain)
		cmdq_mdp_reset_with_mmsys(engineToResetAgain);

	if (mout_bits) {
		CMDQ_REG_SET32(MMSYS_MOUT_RST_REG, (mout_bits_old & (~mout_bits)));
		CMDQ_REG_SET32(MMSYS_MOUT_RST_REG, (mout_bits_old | mout_bits));
		CMDQ_REG_SET32(MMSYS_MOUT_RST_REG, (mout_bits_old & (~mout_bits)));
	}
	return status;
}

int32_t cmdqMdpClockOff(uint64_t engineFlag)
{
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT0)) {
		if (MDP_WROT0_BASE)
			cmdq_mdp_loop_off(CMDQ_ENG_MDP_WROT0,
				MDP_WROT0_BASE + 0x10, MDP_WROT0_BASE + 0x14,
				0x1, 0x1, true);
		else
			cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_WROT0);
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_WROT1)) {
		if (MDP_WROT1_BASE)
			cmdq_mdp_loop_off(CMDQ_ENG_MDP_WROT1,
				MDP_WROT1_BASE + 0x10, MDP_WROT1_BASE + 0x14,
				0x1, 0x1, true);
		else
			cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_WROT1);
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_TDSHP0))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_TDSHP0);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ1))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_RSZ1);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RSZ0))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_RSZ0);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_AAL0))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_AAL0);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_HDR0))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_HDR0);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA1)) {
		if (MDP_RDMA1_BASE)
			cmdq_mdp_loop_off(CMDQ_ENG_MDP_RDMA1,
				MDP_RDMA1_BASE + 0x8, MDP_RDMA1_BASE + 0x408,
				0x7FF00, 0x100, false);
		else
			cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_RDMA1);
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_RDMA0)) {
		if (MDP_RDMA0_BASE)
			cmdq_mdp_loop_off(CMDQ_ENG_MDP_RDMA0,
				MDP_RDMA0_BASE + 0x8, MDP_RDMA0_BASE + 0x408,
				0x7FF00, 0x100, false);
		else
			cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_RDMA0);
	}
	if (engineFlag & (1LL << CMDQ_ENG_MDP_CAMIN2))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_CAMIN2);
	if (engineFlag & (1LL << CMDQ_ENG_MDP_CAMIN))
		cmdq_mdp_enable_clock(false, CMDQ_ENG_MDP_CAMIN);
	return 0;
}

static s32 mdp_is_mod_suspend(struct EngineStruct *engine_list)
{
	s32 status = 0;
	u32 i;
	static const u32 non_suspend_engine[] = {
		CMDQ_ENG_ISP_IMGI,
		CMDQ_ENG_MDP_RDMA0,
		CMDQ_ENG_MDP_RDMA1,
		CMDQ_ENG_MDP_RSZ0,
		CMDQ_ENG_MDP_RSZ1,
		CMDQ_ENG_MDP_TDSHP0,
		CMDQ_ENG_MDP_WROT0,
		CMDQ_ENG_MDP_WROT1,
	};

	for (i = 0; i < ARRAY_SIZE(non_suspend_engine); i++) {
		u32 e = non_suspend_engine[i];

		if (engine_list[e].userCount != 0)
			status = -EBUSY;
	}
	return status;
}

static s32 mdp_dump_engine_usage(struct EngineStruct *engine_list)
{
	const u32 engine_enum[] = CMDQ_FOREACH_MODULE_PRINT(GENERATE_ENUM);
	static const char *const engine_names[] = CMDQ_FOREACH_MODULE_PRINT(GENERATE_STRING);
	u32 i;

	CMDQ_ERR("====== Engine Usage =======\n");
	for (i = 0; i < ARRAY_SIZE(engine_enum); i++) {
		struct EngineStruct *engine = &engine_list[engine_enum[i]];

		if (engine->userCount ||
		    engine->currOwner != CMDQ_INVALID_THREAD ||
		    engine->failCount || engine->resetCount)
			CMDQ_ERR("%s: count:%d owner:%d fail:%d reset:%d\n",
				 engine_names[i], engine->userCount,
				 engine->currOwner, engine->failCount,
				 engine->resetCount);
	}
	return 0;
}

static bool mdp_is_mtee(struct cmdqRecStruct *handle)
{
	return (handle->engineFlag & CMDQ_ENG_MTEE_GROUP_BITS) != 0;
}

static bool mdp_is_isp_img(struct cmdqRecStruct *handle)
{
	return (handle->engineFlag & (1LL << CMDQ_ENG_ISP_IMGI)) &&
	       (handle->engineFlag & (1LL << CMDQ_ENG_ISP_IMGO)) &&
	       (handle->engineFlag & (1LL << CMDQ_ENG_ISP_IMG2O));
}

static u64 cmdq_mdp_get_isp_flag(void)
{
	return CMDQ_ENG_ISP_GROUP_ALL_BITS;
}

static bool mdp_is_isp_camin(struct cmdqRecStruct *handle)
{
	return (handle->engineFlag &
		((1LL << CMDQ_ENG_MDP_CAMIN) | (1LL << CMDQ_ENG_MDP_CAMIN2) |
		 CMDQ_ENG_ISP_GROUP_BITS)) != 0;
}

static struct device *mdp_init_larb(struct platform_device *pdev, u8 idx)
{
	struct device_node *node;
	struct platform_device *larb_pdev;

	node = of_parse_phandle(pdev->dev.of_node, "mediatek,larb", idx);
	if (!node) {
		CMDQ_ERR("%s fail to parse mediatek,larb\n", __func__);
		return NULL;
	}
	larb_pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!larb_pdev) {
		CMDQ_ERR("%s no larb for idx %hhu\n", __func__, idx);
		return NULL;
	}
	return &larb_pdev->dev;
}

static s16 mt6785_v3_events[CMDQ_MAX_HW_EVENT_COUNT];

static void mdp_read_v3_event(struct device_node *node, u16 event,
			      const char *property)
{
	u32 hw_id;

	if (!of_property_read_u32(node, property, &hw_id) &&
	    hw_id < CMDQ_MAX_HW_EVENT_COUNT)
		mt6785_v3_events[event] = hw_id;
}

static void mdp_init_v3_events(struct device_node *node)
{
	/* The indices are CMDQ v3 userspace IDs, not GCE hardware IDs. */
	static const struct {
		u16 event;
		const char *property;
	} events[] = {
		{ 0, "mdp-rdma0-sof" },
		{ 1, "mdp-rdma1-sof" },
		{ 2, "mdp-rsz0-sof" },
		{ 3, "mdp-rsz1-sof" },
		{ 5, "mdp-tdshp0-sof" },
		{ 10, "mdp-wrot0-sof" },
		{ 11, "mdp-wrot1-sof" },
		{ 15, "mdp-aal0-sof" },
		{ 53, "mdp-rdma0-frame-done" },
		{ 54, "mdp-rdma1-frame-done" },
		{ 55, "mdp-rsz0-frame-done" },
		{ 56, "mdp-rsz1-frame-done" },
		{ 58, "mdp-tdshp0-frame-done" },
		{ 64, "mdp-wrot0-write-frame-done" },
		{ 66, "mdp-wrot1-write-frame-done" },
		{ 68, "mdp-wrot0-write-frame-done" },
		{ 70, "mdp-wrot1-write-frame-done" },
		{ 160, "mdp-wrot0-rst-done" },
		{ 163, "mdp-rdma0-rst-done" },
		{ 267, "isp-relay-sof" },
		{ 316, "mdp-ccorr0-sof" },
		{ 317, "mdp-ccorr0-frame-done" },
		{ 318, "mdp-aal0-frame-done" },
	};
	char property[32];
	u32 i;

	memset(mt6785_v3_events, -1, sizeof(mt6785_v3_events));
	for (i = 0; i < ARRAY_SIZE(events); i++)
		mdp_read_v3_event(node, events[i].event, events[i].property);
	for (i = 0; i < 12; i++) {
		snprintf(property, sizeof(property), "stream-done-%u", i);
		mdp_read_v3_event(node, 117 + i, property);
	}
	for (i = 0; i < 19; i++) {
		snprintf(property, sizeof(property), "dip-cq-thread%u-frame-done", i);
		mdp_read_v3_event(node, 221 + i, property);
		/* DIP_CQ_THREAD and IMG1_TX name the same completion in v3. */
		mt6785_v3_events[366 + i] = mt6785_v3_events[221 + i];
	}
	cmdq_mdp_get_func()->v3_hw_events = mt6785_v3_events;
}

static void cmdqMdpInitialSetting(struct platform_device *pdev)
{
	mdp_init_v3_events(pdev->dev.of_node);
	mtk_iommu_register_fault_callback(M4U_PORT_MDP_RDMA0,
		cmdq_TranslationFault_callback, (void *)pdev, false);
	mtk_iommu_register_fault_callback(M4U_PORT_MDP_RDMA1,
		cmdq_TranslationFault_callback, (void *)pdev, false);
	mtk_iommu_register_fault_callback(M4U_PORT_MDP_WROT0_R,
		cmdq_TranslationFault_callback, (void *)pdev, false);
	mtk_iommu_register_fault_callback(M4U_PORT_MDP_WROT1_R,
		cmdq_TranslationFault_callback, (void *)pdev, false);

	larb1 = mdp_init_larb(pdev, 0);
}

uint32_t cmdq_mdp_rdma_get_reg_offset_src_addr(void)
{
	return 0xF00;
}

uint32_t cmdq_mdp_wrot_get_reg_offset_dst_addr(void)
{
	return 0xF00;
}

uint32_t cmdq_mdp_wdma_get_reg_offset_dst_addr(void)
{
	return 0xF00;
}

static const char *cmdq_mdp_parse_error_module(const struct cmdqRecStruct *task)
{
	if (task->engineFlag & (1LL << CMDQ_ENG_JPEG_ENC))
		return "JPGENC";
	if (task->engineFlag & (1LL << CMDQ_ENG_JPEG_DEC))
		return "JPGDEC";
	if (CMDQ_ENG_MDP_GROUP_FLAG(task->engineFlag))
		return "MDP";
	if (CMDQ_ENG_ISP_GROUP_FLAG(task->engineFlag))
		return "ISP";
	return "CMDQ";
}

static u64 cmdq_mdp_get_engine_group_bits(u32 engine_group)
{
	return gCmdqEngineGroupBits[engine_group];
}

static u64 cmdq_mdp_get_eng_larb(void)
{
	return MDP_ENG_LARB1;
}

static struct device *cmdq_mdp_get_larb_device(void)
{
	return larb1;
}

static void mdp_enable_larb(bool enable, struct device *larb)
{
#if IS_ENABLED(CONFIG_DEVICE_MODULES_MTK_SMI)
	s32 mdp_clk_usage;
	int ret;

	if (!larb)
		return;

	if (enable) {
		mdp_clk_usage = atomic_inc_return(&mdp_smi_clk_usage);
		if (mdp_clk_usage == 1) {
			ret = pm_runtime_resume_and_get(larb);
			if (ret)
				CMDQ_ERR("%s enable fail ret:%d\n", __func__, ret);
		}
	} else {
		mdp_clk_usage = atomic_dec_return(&mdp_smi_clk_usage);
		if (mdp_clk_usage == 0) {
			ret = pm_runtime_put_sync(larb);
			if (ret)
				CMDQ_ERR("%s disable fail ret:%d\n", __func__, ret);
		}
	}
#endif
}

static s32 cmdq_mdp_enable_common_clock(bool enable, u64 engine_flag)
{
	if (engine_flag & MDP_ENG_LARB1)
		mdp_enable_larb(enable, larb1);
	return 0;
}

static void cmdq_mdp_check_hw_status(struct cmdqRecStruct *handle)
{
}

#ifdef CMDQ_SECURE_PATH_SUPPORT
#define CMDQ_ENGINE_TRANS(eng_flags, eng_flags_sec, ENGINE) \
do {	\
	if ((1LL << CMDQ_ENG_##ENGINE) & (eng_flags)) \
		(eng_flags_sec) |= (1LL << CMDQ_SEC_##ENGINE); \
} while (0)

static u64 cmdq_mdp_get_secure_engine(u64 engine_flags)
{
	u64 sec_eng_flag = 0;

	/* MDP engines */
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, MDP_RDMA0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, MDP_RDMA1);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, MDP_WDMA);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, MDP_WROT0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, MDP_WROT1);

	/* DISP engines */
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_RDMA0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_RDMA1);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_WDMA0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_WDMA1);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_OVL0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_OVL1);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_OVL2);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_2L_OVL0);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_2L_OVL1);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DISP_2L_OVL2);

	/* ISP engines */
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_IMGI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_VIPI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_LCEI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_IMG2O);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_IMG3O);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_SMXIO);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_DMGI_DEPI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_IMGCI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, ISP_TIMGO);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, DPE);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, OWE);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, WPEI);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, WPEO);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, WPEI2);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, WPEO2);
	CMDQ_ENGINE_TRANS(engine_flags, sec_eng_flag, FDVT);

	return sec_eng_flag;
}
#endif

static u32 cmdq_mdp_qos_translate_port(u32 engine_id)
{
	switch (engine_id) {
	case CMDQ_ENG_MDP_RDMA0:
		return M4U_PORT_MDP_RDMA0;
	case CMDQ_ENG_MDP_RDMA1:
		return M4U_PORT_MDP_RDMA1;
	case CMDQ_ENG_MDP_WROT0:
		return M4U_PORT_MDP_WROT0_R;
	case CMDQ_ENG_MDP_WROT1:
		return M4U_PORT_MDP_WROT1_R;
	default:
		return 0;
	}
}

static void mdp_qos_init(struct platform_device *pdev, u32 thread_id)
{
}

static void *mdp_qos_get_path(u32 thread_id, u32 port)
{
	return NULL;
}

static void mdp_qos_clear_all(u32 thread_id)
{
}

static void mdp_qos_clear_all_isp(u32 thread_id)
{
}

static u32 mdp_get_group_max(void)
{
	return CMDQ_MAX_GROUP_COUNT;
}

static u32 mdp_get_group_isp_plat(void)
{
	return CMDQ_GROUP_ISP;
}

static u32 mdp_get_group_mdp(void)
{
	return CMDQ_GROUP_MDP;
}

static const char **const mdp_get_engine_group_name(void)
{
	static const char *const engineGroupName[] = {
		CMDQ_FOREACH_GROUP(GENERATE_STRING)
	};

	return (const char **const)engineGroupName;
}

phys_addr_t *mdp_engine_base_get(void)
{
	return (phys_addr_t *)mdp_base;
}

u32 mdp_engine_base_count(void)
{
	return (u32)ENGBASE_COUNT;
}

static void cmdq_mdp_compose_readback(struct cmdqRecStruct *handle,
				      u16 engine, dma_addr_t addr, u32 param)
{
}

static s32 mdp_get_rdma_idx(u32 eng_base)
{
	switch (eng_base) {
	case ENGBASE_MDP_RDMA0:
		return 0;
	case ENGBASE_MDP_RDMA1:
		return 1;
	default:
		return -1;
	}
}

static bool mdp_check_camin_support_virtual(void)
{
	return true;
}

static bool mdp_svp_support_meta_data(void)
{
	return true;
}

void cmdq_mdp_platform_function_setting(void)
{
	struct cmdqMDPFuncStruct *pFunc = cmdq_mdp_get_func();

	pFunc->dumpMMSYSConfig = cmdq_mdp_dump_mmsys_config;
	pFunc->initModuleBaseVA = cmdq_mdp_init_module_base_VA;
	pFunc->deinitModuleBaseVA = cmdq_mdp_deinit_module_base_VA;
	pFunc->mdpClockIsOn = cmdq_mdp_clock_is_on;
	pFunc->enableMdpClock = cmdq_mdp_enable_clock;
	pFunc->initModuleCLK = cmdq_mdp_init_module_clk;
	pFunc->mdpDumpRsz = cmdq_mdp_dump_rsz;
	pFunc->mdpDumpTdshp = cmdq_mdp_dump_tdshp;
	pFunc->mdpClockOn = cmdqMdpClockOn;
	pFunc->mdpDumpInfo = cmdqMdpDumpInfo;
	pFunc->mdpResetEng = cmdqMdpResetEng;
	pFunc->mdpClockOff = cmdqMdpClockOff;
	pFunc->mdpIsModuleSuspend = mdp_is_mod_suspend;
	pFunc->mdpDumpEngineUsage = mdp_dump_engine_usage;
	pFunc->mdpIsMtee = mdp_is_mtee;
	pFunc->mdpIsIspImg = mdp_is_isp_img;
	pFunc->mdpIsIspCamin = mdp_is_isp_camin;
	pFunc->mdpInitialSet = cmdqMdpInitialSetting;
	pFunc->rdmaGetRegOffsetSrcAddr = cmdq_mdp_rdma_get_reg_offset_src_addr;
	pFunc->wrotGetRegOffsetDstAddr = cmdq_mdp_wrot_get_reg_offset_dst_addr;
	pFunc->wdmaGetRegOffsetDstAddr = cmdq_mdp_wdma_get_reg_offset_dst_addr;
	pFunc->parseErrModByEngFlag = cmdq_mdp_parse_error_module;
	pFunc->getEngineGroupBits = cmdq_mdp_get_engine_group_bits;
	pFunc->mdpEnableCommonClock = cmdq_mdp_enable_common_clock;
	pFunc->mdpGetEngLarb = cmdq_mdp_get_eng_larb;
	pFunc->mdpGetLarbDev = cmdq_mdp_get_larb_device;
	pFunc->mdpGetIspFlag = cmdq_mdp_get_isp_flag;
	pFunc->CheckHwStatus = cmdq_mdp_check_hw_status;
#ifdef CMDQ_SECURE_PATH_SUPPORT
	pFunc->mdpGetSecEngine = cmdq_mdp_get_secure_engine;
#endif
	pFunc->qosTransPort = cmdq_mdp_qos_translate_port;
	pFunc->qosInit = mdp_qos_init;
	pFunc->qosGetPath = mdp_qos_get_path;
	pFunc->qosClearAll = mdp_qos_clear_all;
	pFunc->qosClearAllIsp = mdp_qos_clear_all_isp;
	pFunc->getGroupMax = mdp_get_group_max;
	pFunc->getGroupIsp = mdp_get_group_isp_plat;
	pFunc->getGroupMdp = mdp_get_group_mdp;
	pFunc->getEngineBase = mdp_engine_base_get;
	pFunc->getEngineBaseCount = mdp_engine_base_count;
	pFunc->getEngineGroupName = mdp_get_engine_group_name;
	pFunc->mdpComposeReadback = cmdq_mdp_compose_readback;
	pFunc->getRDMAIndex = mdp_get_rdma_idx;
	pFunc->mdpIsCaminSupport = mdp_check_camin_support_virtual;
	pFunc->mdpSvpSupportMetaData = mdp_svp_support_meta_data;
	pFunc->cmdqMdpSetResourceCallback = cmdq_mdp_set_resource_callback;
}
MODULE_LICENSE("GPL");
