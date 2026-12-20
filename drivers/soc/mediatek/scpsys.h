/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2019 MediaTek Inc.
 */
#ifndef __SOC_MEDIATEK_SCPSYS_H
#define __SOC_MEDIATEK_SCPSYS_H

#define _BUS_PROT_DEP(_type, _set_ofs, _clr_ofs,		\
		_en_ofs, _sta_ofs, _mask, _ack_mask,		\
		_ignore_clr_ack, _ack_dep_sta_mask) {		\
		.type = _type,					\
		.set_ofs = _set_ofs,				\
		.clr_ofs = _clr_ofs,				\
		.en_ofs = _en_ofs,				\
		.sta_ofs = _sta_ofs,				\
		.mask = _mask,					\
		.ack_mask = _ack_mask,				\
		.ignore_clr_ack = _ignore_clr_ack,		\
		.ack_dep_sta_mask = _ack_dep_sta_mask,		\
	}

#define _BUS_PROT(_type, _set_ofs, _clr_ofs,			\
		_en_ofs, _sta_ofs, _mask, _ack_mask,		\
		_ignore_clr_ack)				\
		_BUS_PROT_DEP(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _ack_mask,		\
		_ignore_clr_ack, 0)

#define BUS_PROT(_type, _set_ofs, _clr_ofs,		\
		_en_ofs, _sta_ofs, _mask)		\
		_BUS_PROT(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _mask, false)

#define BUS_PROT_IGN(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask)		\
		_BUS_PROT(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _mask, true)

#define BUS_PROT_IGN_DEP_STA(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _ack_dep_sta_mask)	\
		_BUS_PROT_DEP(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _mask, true,		\
		_ack_dep_sta_mask)

#define BUS_PROT_CON(_type, _set_ofs, _clr_ofs,	\
		_en_ofs, _sta_ofs, _mask, _ack_mask)		\
		_BUS_PROT(_type, 0x0, 0x0,			\
		_en_ofs, _sta_ofs, _mask, _ack_mask, true)

#define MT2701_TOP_AXI_PROT_EN_MM_M0		BIT(1)
#define MT2701_TOP_AXI_PROT_EN_CONN_M		BIT(2)
#define MT2701_TOP_AXI_PROT_EN_CONN_S		BIT(8)

#define MT6785_TOP_AXI_PROT_EN_MD		BIT(7)
#define MT6785_TOP_AXI_PROT_EN_1_MD		(BIT(3) | BIT(4))
#define MT6785_TOP_AXI_PROT_EN_1_MD_2ND		BIT(6)
#define MT6785_TOP_AXI_PROT_EN_CONN		(BIT(13) | BIT(18))
#define MT6785_TOP_AXI_PROT_EN_CONN_2ND		BIT(14)
#define MT6785_TOP_AXI_PROT_EN_1_CONN		BIT(10)
#define MT6785_TOP_AXI_PROT_EN_MM_DISP		(BIT(0) | BIT(1) | BIT(3) | \
						 BIT(4) | BIT(5))
#define MT6785_TOP_AXI_PROT_EN_1_DISP		(BIT(16) | BIT(17))
#define MT6785_TOP_AXI_PROT_EN_DISP		(BIT(10) | BIT(11))
#define MT6785_TOP_AXI_PROT_EN_DISP_2ND		BIT(6)
#define MT6785_TOP_AXI_PROT_EN_MM_ISP		(BIT(3) | BIT(8))
#define MT6785_TOP_AXI_PROT_EN_MM_ISP_2ND	BIT(10)
#define MT6785_TOP_AXI_PROT_EN_MM_VEN		BIT(0)
#define MT6785_TOP_AXI_PROT_EN_MM_VDE		BIT(1)
#define MT6785_TOP_AXI_PROT_EN_MM_CAM		(BIT(4) | BIT(5) | BIT(9) | \
						 BIT(13))
#define MT6785_TOP_AXI_PROT_EN_CAM		BIT(28)
#define MT6785_TOP_AXI_PROT_EN_MM_CAM_2ND	BIT(11)
#define MT6785_TOP_AXI_PROT_EN_AUDIO		BIT(31)
#define MT6785_TOP_AXI_PROT_EN_1_MFG1		(BIT(19) | BIT(20) | BIT(21))
#define MT6785_TOP_AXI_PROT_EN_MFG1		(BIT(21) | BIT(22))
#define MT6785_TOP_AXI_PROT_EN_MM_VPU_CONN	(BIT(8) | BIT(9) | BIT(12))
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CONN	(BIT(12) | BIT(13))
#define MT6785_TOP_AXI_PROT_EN_2_VPU_CONN	(BIT(0) | BIT(1) | BIT(6))
#define MT6785_TOP_AXI_PROT_EN_MM_VPU_CONN_2ND	(BIT(10) | BIT(11))
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CORE0	BIT(6)
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CORE0_2ND	(BIT(0) | BIT(2) | \
						 BIT(4) | BIT(14))
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CORE1	BIT(7)
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CORE1_2ND	(BIT(1) | BIT(3) | \
						 BIT(5) | BIT(15))
#define MT6785_TOP_AXI_PROT_EN_MCU_VPU_CORE2	(BIT(8) | BIT(9) | BIT(10))

#define MT6873_TOP_AXI_PROT_EN_MD		BIT(7)
#define MT6873_TOP_AXI_PROT_EN_VDNR_MD		(BIT(2) | BIT(14) | \
						 BIT(22))

#define MT7622_TOP_AXI_PROT_EN_ETHSYS		(BIT(3) | BIT(17))
#define MT7622_TOP_AXI_PROT_EN_HIF0		(BIT(24) | BIT(25))
#define MT7622_TOP_AXI_PROT_EN_HIF1		(BIT(26) | BIT(27) | \
						 BIT(28))
#define MT7622_TOP_AXI_PROT_EN_WB		(BIT(2) | BIT(6) | \
						 BIT(7) | BIT(8))

#define MT8173_TOP_AXI_PROT_EN_MM_M0		BIT(1)
#define MT8173_TOP_AXI_PROT_EN_MM_M1		BIT(2)
#define MT8173_TOP_AXI_PROT_EN_MFG_S		BIT(14)
#define MT8173_TOP_AXI_PROT_EN_MFG_M0		BIT(21)
#define MT8173_TOP_AXI_PROT_EN_MFG_M1		BIT(22)
#define MT8173_TOP_AXI_PROT_EN_MFG_SNOOP_OUT	BIT(23)

#define MT8192_TOP_AXI_PROT_EN_DISP			(BIT(6) | BIT(23))
#define MT8192_TOP_AXI_PROT_EN_CONN			(BIT(13) | BIT(18))
#define MT8192_TOP_AXI_PROT_EN_CONN_2ND		BIT(14)
#define MT8192_TOP_AXI_PROT_EN_MFG1			GENMASK(22, 21)
#define MT8192_TOP_AXI_PROT_EN_1_CONN			BIT(10)
#define MT8192_TOP_AXI_PROT_EN_1_MFG1			BIT(21)
#define MT8192_TOP_AXI_PROT_EN_1_CAM			BIT(22)
#define MT8192_TOP_AXI_PROT_EN_2_CAM			BIT(0)
#define MT8192_TOP_AXI_PROT_EN_2_ADSP			BIT(3)
#define MT8192_TOP_AXI_PROT_EN_2_AUDIO			BIT(4)
#define MT8192_TOP_AXI_PROT_EN_2_MFG1			GENMASK(6, 5)
#define MT8192_TOP_AXI_PROT_EN_2_MFG1_2ND		BIT(7)
#define MT8192_TOP_AXI_PROT_EN_MM_CAM			(BIT(0) | BIT(2))
#define MT8192_TOP_AXI_PROT_EN_MM_DISP			(BIT(0) | BIT(2) | \
							BIT(10) | BIT(12) | \
							BIT(14) | BIT(16) | \
							BIT(24) | BIT(26))
#define MT8192_TOP_AXI_PROT_EN_MM_CAM_2ND		(BIT(1) | BIT(3))
#define MT8192_TOP_AXI_PROT_EN_MM_DISP_2ND		(BIT(1) | BIT(3) | \
							BIT(15) | BIT(17) | \
							BIT(25) | BIT(27))
#define MT8192_TOP_AXI_PROT_EN_MM_ISP2			BIT(14)
#define MT8192_TOP_AXI_PROT_EN_MM_ISP2_2ND		BIT(15)
#define MT8192_TOP_AXI_PROT_EN_MM_IPE			BIT(16)
#define MT8192_TOP_AXI_PROT_EN_MM_IPE_2ND		BIT(17)
#define MT8192_TOP_AXI_PROT_EN_MM_VDEC			BIT(24)
#define MT8192_TOP_AXI_PROT_EN_MM_VDEC_2ND		BIT(25)
#define MT8192_TOP_AXI_PROT_EN_MM_VENC			BIT(26)
#define MT8192_TOP_AXI_PROT_EN_MM_VENC_2ND		BIT(27)
#define MT8192_TOP_AXI_PROT_EN_MM_2_ISP		BIT(8)
#define MT8192_TOP_AXI_PROT_EN_MM_2_DISP		(BIT(8) | BIT(12))
#define MT8192_TOP_AXI_PROT_EN_MM_2_ISP_2ND		BIT(9)
#define MT8192_TOP_AXI_PROT_EN_MM_2_DISP_2ND		(BIT(9) | BIT(13))
#define MT8192_TOP_AXI_PROT_EN_MM_2_MDP		BIT(12)
#define MT8192_TOP_AXI_PROT_EN_MM_2_MDP_2ND		BIT(13)
#define MT8192_TOP_AXI_PROT_EN_VDNR_CAM		BIT(21)

struct bus_prot {
	u32 type;
	u32 set_ofs;
	u32 clr_ofs;
	u32 en_ofs;
	u32 sta_ofs;
	u32 mask;
	u32 ack_mask;
	bool ignore_clr_ack;
	u32 ack_dep_sta_mask;
};

#endif /* __SOC_MEDIATEK_SCPSYS_H */
