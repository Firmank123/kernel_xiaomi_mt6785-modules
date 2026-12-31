// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/compat.h>
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/interconnect.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/regulator/consumer.h>
#include <linux/types.h>
#include "inc/cam_qos.h"

#define CAM_MODULE_CNT		(ISP_IRQ_TYPE_INT_CAM_C_ST + 1)
#define CAMSV_MODULE_CNT	(ISP_IRQ_TYPE_INT_CAMSV_3_ST - \
				 ISP_IRQ_TYPE_INT_CAMSV_0_ST + 1)

#define MT6785_VCORE_OPP2_UV	650000
#define MT6785_VCORE_OPP1_UV	725000
#define MT6785_VCORE_OPP0_UV	825000

/* The camera HAL passes ISP clock levels in MHz. */
static const unsigned int mt6785_isp_clk_steps[] = {
	320,
	416,
	546,
};

struct cam_module_bw {
	u32 avg_mbps;
	u32 hrt_mbps;
};

static DEFINE_MUTEX(cam_qos_lock);
static struct device *cam_qos_dev;
static struct icc_path *cam_hrt_path;
static struct icc_path *cam_srt_path;
static struct regulator *cam_vcore_reg;
static bool cam_hrt_failed;
static bool cam_srt_failed;
static bool cam_vcore_failed;

static struct cam_module_bw cam_bw[CAM_MODULE_CNT];
static struct cam_module_bw sv_bw[CAMSV_MODULE_CNT];
static u32 last_hrt_mbps;
static u32 last_srt_mbps;
static int last_vcore_uv = -1;
static unsigned int cur_clk = 320;
static unsigned int target_clk = 546;

static void cam_qos_acquire_locked(void)
{
	struct icc_path *path;
	struct regulator *reg;

	if (!cam_qos_dev)
		return;

	if (!cam_hrt_path && !cam_hrt_failed) {
		path = of_icc_get(cam_qos_dev, "cam-hrt-bw");
		if (IS_ERR(path)) {
			if (PTR_ERR(path) != -EPROBE_DEFER) {
				dev_warn(cam_qos_dev,
					 "cam_qos: cam-hrt-bw unavailable (%ld)\n",
					 PTR_ERR(path));
				cam_hrt_failed = true;
			}
		} else {
			cam_hrt_path = path;
		}
	}

	if (!cam_srt_path && !cam_srt_failed) {
		path = of_icc_get(cam_qos_dev, "cam-srt-bw");
		if (IS_ERR(path)) {
			if (PTR_ERR(path) != -EPROBE_DEFER) {
				dev_warn(cam_qos_dev,
					 "cam_qos: cam-srt-bw unavailable (%ld)\n",
					 PTR_ERR(path));
				cam_srt_failed = true;
			}
		} else {
			cam_srt_path = path;
		}
	}

	if (!cam_vcore_reg && !cam_vcore_failed) {
		reg = regulator_get_optional(cam_qos_dev, "dvfsrc-vcore");
		if (IS_ERR(reg)) {
			if (PTR_ERR(reg) != -EPROBE_DEFER) {
				dev_warn(cam_qos_dev,
					 "cam_qos: dvfsrc-vcore unavailable (%ld)\n",
					 PTR_ERR(reg));
				cam_vcore_failed = true;
			}
		} else {
			cam_vcore_reg = reg;
		}
	}
}

void cam_qos_init(struct device *dev)
{
	mutex_lock(&cam_qos_lock);
	cam_qos_dev = dev;
	cam_qos_acquire_locked();
	mutex_unlock(&cam_qos_lock);
}

static void cam_qos_commit_bw_locked(void)
{
	u64 total_avg = 0;
	u64 total_hrt = 0;
	u32 weighted_hrt;
	u32 srt_mbps;
	int i;

	cam_qos_acquire_locked();

	for (i = 0; i < CAM_MODULE_CNT; i++) {
		total_avg += cam_bw[i].avg_mbps;
		total_hrt += cam_bw[i].hrt_mbps;
	}
	for (i = 0; i < CAMSV_MODULE_CNT; i++) {
		total_avg += sv_bw[i].avg_mbps;
		total_hrt += sv_bw[i].hrt_mbps;
	}

	/* Match MT6785 dram_write_weight() = 6/5 on camera HRT write BW. */
	total_hrt = div_u64(total_hrt * 6, 5);
	weighted_hrt = (u32)min_t(u64, total_hrt, U32_MAX / 1000);
	srt_mbps = (u32)min_t(u64, total_avg, U32_MAX / 1000);

	if (cam_hrt_path && weighted_hrt != last_hrt_mbps) {
		if (!icc_set_bw(cam_hrt_path, MBps_to_icc(weighted_hrt), 0))
			last_hrt_mbps = weighted_hrt;
	}

	if (cam_srt_path && srt_mbps != last_srt_mbps) {
		if (!icc_set_bw(cam_srt_path, MBps_to_icc(srt_mbps), 0))
			last_srt_mbps = srt_mbps;
	}
}

static int cam_clk_to_vcore_uv(unsigned int clk_mhz)
{
	if (clk_mhz > mt6785_isp_clk_steps[1])
		return MT6785_VCORE_OPP0_UV;
	if (clk_mhz > mt6785_isp_clk_steps[0])
		return MT6785_VCORE_OPP1_UV;
	return MT6785_VCORE_OPP2_UV;
}

static void cam_qos_commit_clk_locked(unsigned int clk_mhz)
{
	int uv = cam_clk_to_vcore_uv(clk_mhz);

	cam_qos_acquire_locked();
	cur_clk = clk_mhz ? clk_mhz : mt6785_isp_clk_steps[0];

	if (cam_vcore_reg && uv != last_vcore_uv) {
		if (!regulator_set_voltage(cam_vcore_reg, uv, INT_MAX))
			last_vcore_uv = uv;
	}
}

EXPORT_SYMBOL_GPL(cam_qos_init);

int ISP_SetPMQOS(enum E_QOS_OP cmd, enum ISP_IRQ_TYPE_ENUM module,
		 unsigned int *pvalue)
{
	int i;

	if ((unsigned int)module > ISP_IRQ_TYPE_INT_CAM_C_ST)
		return -EINVAL;

	switch (cmd) {
	case E_BW_ADD:
		mutex_lock(&cam_qos_lock);
		cam_bw[module].avg_mbps = 0;
		cam_bw[module].hrt_mbps = 0;
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_BW_UPDATE:
		if (!pvalue)
			return -EINVAL;
		mutex_lock(&cam_qos_lock);
		{
			struct ISP_BW *ptr = (struct ISP_BW *)pvalue;
			u32 avg = 0;
			u32 hrt = 0;

			for (i = 0; i < _cam_max_; i++) {
				avg += ptr[i].avg;
				hrt += ptr[i].peak;
			}
			cam_bw[module].avg_mbps = avg;
			cam_bw[module].hrt_mbps = hrt;
			cam_qos_commit_bw_locked();
		}
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_BW_CLR:
		if (pvalue && pvalue[0] != 0)
			return 0;
		fallthrough;
	case E_BW_REMOVE:
		mutex_lock(&cam_qos_lock);
		cam_bw[module].avg_mbps = 0;
		cam_bw[module].hrt_mbps = 0;
		cam_qos_commit_bw_locked();
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_CLK_ADD:
		return 0;
	case E_CLK_CLR:
	case E_CLK_REMOVE:
		mutex_lock(&cam_qos_lock);
		cam_qos_commit_clk_locked(0);
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_CLK_UPDATE:
		mutex_lock(&cam_qos_lock);
		if (pvalue && *pvalue) {
			target_clk = *pvalue;
			cam_qos_commit_clk_locked(target_clk);
		} else {
			cam_qos_commit_clk_locked(0);
		}
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_CLK_SUPPORTED:
		if (!pvalue)
			return -EINVAL;
		mutex_lock(&cam_qos_lock);
		for (i = 0; i < ARRAY_SIZE(mt6785_isp_clk_steps); i++)
			pvalue[i] = mt6785_isp_clk_steps[i];
		target_clk = mt6785_isp_clk_steps[ARRAY_SIZE(mt6785_isp_clk_steps) - 1];
		mutex_unlock(&cam_qos_lock);
		return ARRAY_SIZE(mt6785_isp_clk_steps);
	case E_CLK_CUR:
		if (!pvalue)
			return -EINVAL;
		mutex_lock(&cam_qos_lock);
		pvalue[0] = cur_clk;
		pvalue[1] = target_clk;
		mutex_unlock(&cam_qos_lock);
		return 0;
	default:
		return -EINVAL;
	}
}

EXPORT_SYMBOL_GPL(ISP_SetPMQOS);

int SV_SetPMQOS(enum E_QOS_OP cmd, enum ISP_IRQ_TYPE_ENUM module,
		unsigned int *pvalue)
{
	unsigned int idx;
	int i;

	if (module < ISP_IRQ_TYPE_INT_CAMSV_0_ST ||
	    module > ISP_IRQ_TYPE_INT_CAMSV_5_ST)
		return -EINVAL;

	/* CAMSV4 and CAMSV5 have no bandwidth ports on MT6785. */
	if (module > ISP_IRQ_TYPE_INT_CAMSV_3_ST) {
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

	idx = module - ISP_IRQ_TYPE_INT_CAMSV_0_ST;

	switch (cmd) {
	case E_BW_ADD:
		mutex_lock(&cam_qos_lock);
		sv_bw[idx].avg_mbps = 0;
		sv_bw[idx].hrt_mbps = 0;
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_BW_UPDATE:
		if (!pvalue)
			return -EINVAL;
		mutex_lock(&cam_qos_lock);
		{
			struct ISP_BW *ptr = (struct ISP_BW *)pvalue;
			u32 avg = 0;
			u32 hrt = 0;

			for (i = 0; i < _camsv_max_; i++) {
				avg += ptr[i].avg;
				hrt += ptr[i].peak;
			}
			sv_bw[idx].avg_mbps = avg;
			sv_bw[idx].hrt_mbps = hrt;
			cam_qos_commit_bw_locked();
		}
		mutex_unlock(&cam_qos_lock);
		return 0;
	case E_BW_CLR:
		if (pvalue && pvalue[0] != 0)
			return 0;
		fallthrough;
	case E_BW_REMOVE:
		mutex_lock(&cam_qos_lock);
		sv_bw[idx].avg_mbps = 0;
		sv_bw[idx].hrt_mbps = 0;
		cam_qos_commit_bw_locked();
		mutex_unlock(&cam_qos_lock);
		return 0;
	default:
		return -EINVAL;
	}
}
EXPORT_SYMBOL_GPL(SV_SetPMQOS);

MODULE_LICENSE("GPL");
