// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/cpumask.h>
#include <linux/limits.h>
#include <linux/minmax.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/version.h>

#include "mtk_idle.h"
#include "mtk_mcdi.h"
#include "mtk_mcdi_governor.h"
#include "mtk_mcdi_state.h"
#include "mtk_mcdi_plat.h"

static int mcdi_idle_state_mapping[NR_TYPES] = {
	MCDI_STATE_DPIDLE,		/* IDLE_TYPE_DP */
	MCDI_STATE_SODI3,		/* IDLE_TYPE_SO3 */
	MCDI_STATE_SODI,		/* IDLE_TYPE_SO */
	MCDI_STATE_CLUSTER_OFF		/* IDLE_TYPE_RG */
};

int mcdi_state_table_idx_map[NF_CPU] = {
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_0,
	MCDI_STATE_TABLE_SET_1,
	MCDI_STATE_TABLE_SET_1
};

static int mtk_rgidle_enter(struct cpuidle_device *dev,
			    struct cpuidle_driver *drv, int index);
static int mtk_mcidle_enter(struct cpuidle_device *dev,
			    struct cpuidle_driver *drv, int index);

static struct cpuidle_driver mtk_cpuidle_driver_set_0 = {
	.name             = "mtk_acao_cpuidle_set_0",
	.owner            = THIS_MODULE,
	.states[0] = {
		.enter			= mtk_rgidle_enter,
		.exit_latency		= 1,
		.target_residency	= 1,
		.name			= "rgidle",
		.desc			= "wfi"
	},
	.states[1] = {
		.enter			= mtk_mcidle_enter,
		.exit_latency		= 300,
		.target_residency	= 4000,
		.flags			= CPUIDLE_FLAG_TIMER_STOP,
		.name			= "mcdi",
		.desc			= "mcdi",
	},
	.state_count = 2,
	.safe_state_index = 0,
};

static struct cpuidle_driver mtk_cpuidle_driver_set_1 = {
	.name             = "mtk_acao_cpuidle_set_1",
	.owner            = THIS_MODULE,
	.states[0] = {
		.enter			= mtk_rgidle_enter,
		.exit_latency		= 1,
		.target_residency	= 1,
		.name			= "rgidle",
		.desc			= "wfi"
	},
	.states[1] = {
		.enter			= mtk_mcidle_enter,
		.exit_latency		= 300,
		.target_residency	= 4000,
		.flags			= CPUIDLE_FLAG_TIMER_STOP,
		.name			= "mcdi",
		.desc			= "mcdi",
	},
	.state_count = 2,
	.safe_state_index = 0,
};

/*
 * Used for mcdi_governor
 * only use exit_latency & target_residency
 */
static struct cpuidle_driver
	mtk_acao_mcdi_state[NF_MCDI_STATE_TABLE_TYPE] = {
	[0] = {
		.name             = "mtk_acao_mcdi_set_0",
		.owner            = THIS_MODULE,
		.states[0] = {
			.enter              = NULL,
			.exit_latency       = 1,
			.target_residency   = 1,
			.name               = "wfi",
			.desc               = "wfi"
		},
		.states[1] = {
			.enter              = NULL,
			.exit_latency       = 300,
			.target_residency   = 4000,
			.name               = "cpu_off",
			.desc               = "cpu_off",
		},
		.states[2] = {
			.enter              = NULL,
			.exit_latency       = 300,
			.target_residency   = 12500,
			.name               = "cluster_off",
			.desc               = "cluster_off",
		},
		.states[3] = {
			.enter              = NULL,
			.exit_latency       = 1300,
			.target_residency   = 1900,
			.name               = "IdleDram",
			.desc               = "IdleDram",
		},
		.states[4] = {
			.enter              = NULL,
			.exit_latency       = 1300,
			.target_residency   = 1900,
			.name               = "IdleSyspll",
			.desc               = "IdleSyspll",
		},
		.states[5] = {
			.enter              = NULL,
			.exit_latency       = 4800,
			.target_residency   = 1,
			.name               = "IdleBus26m",
			.desc               = "IdleBus26m",
		},
		.state_count = 6,
		.safe_state_index = 0,
	},
	[1] = {
		.name             = "mtk_acao_mcdi_set_1",
		.owner            = THIS_MODULE,
		.states[0] = {
			.enter              = NULL,
			.exit_latency       = 1,
			.target_residency   = 1,
			.name               = "wfi",
			.desc               = "wfi"
		},
		.states[1] = {
			.enter              = NULL,
			.exit_latency       = 300,
			.target_residency   = 4000,
			.name               = "cpu_off",
			.desc               = "cpu_off",
		},
		.states[2] = {
			.enter              = NULL,
			.exit_latency       = 300,
			.target_residency   = 12500,
			.name               = "cluster_off",
			.desc               = "cluster_off",
		},
		.states[3] = {
			.enter              = NULL,
			.exit_latency       = 1300,
			.target_residency   = 2300,
			.name               = "IdleDram",
			.desc               = "IdleDram",
		},
		.states[4] = {
			.enter              = NULL,
			.exit_latency       = 1300,
			.target_residency   = 2300,
			.name               = "IdleSyspll",
			.desc               = "IdleSyspll",
		},
		.states[5] = {
			.enter              = NULL,
			.exit_latency       = 4800,
			.target_residency   = 1,
			.name               = "IdleBus26m",
			.desc               = "IdleBus26m",
		},
		.state_count = 6,
		.safe_state_index = 0,
	}
};

#define invalid_type_and_state(type, state)                \
	(state <= MCDI_STATE_WFI || state >= NF_MCDI_STATE \
		|| type < 0 || type >= NF_CPU_TYPE)

#define __mcdi_set_state(type, i, member, val)                           \
do {                                                                     \
	mtk_acao_mcdi_state[type].states[i].member = val;                \
	if (i == MCDI_STATE_CPU_OFF) {                                   \
		if (type == CPU_TYPE_L)                                  \
			mtk_cpuidle_driver_set_0.states[i].member = val; \
		else if (type == CPU_TYPE_B)                             \
			mtk_cpuidle_driver_set_1.states[i].member = val; \
	}                                                                \
} while (0)

void mcdi_set_state_lat(int cpu_type, int state, unsigned int val)
{
	if (invalid_type_and_state(cpu_type, state))
		return;

	__mcdi_set_state(cpu_type, state, exit_latency, val);
}

void mcdi_set_state_res(int cpu_type, int state, unsigned int val)
{
	if (invalid_type_and_state(cpu_type, state))
		return;

	__mcdi_set_state(cpu_type, state, target_residency, val);
}

static inline void mcdi_disable_deep_states(struct cpuidle_device *dev,
					    struct cpuidle_driver *drv)
{
	int idx;
	int first_disabled = IS_ENABLED(CONFIG_ARM64) &&
		LINUX_VERSION_CODE >= KERNEL_VERSION(7, 3, 0) ? 3 : 2;

	if (likely(!dev || drv->state_count <= first_disabled ||
		   (dev->states_usage[first_disabled].disable &
		    CPUIDLE_STATE_DISABLED_BY_DRIVER)))
		return;

	for (idx = first_disabled; idx < drv->state_count; ++idx)
		dev->states_usage[idx].disable |=
			CPUIDLE_STATE_DISABLED_BY_DRIVER;
}

static int mtk_rgidle_enter(struct cpuidle_device *dev,
			    struct cpuidle_driver *drv, int index)
{
	mcdi_disable_deep_states(dev, drv);
	mcdi_set_menu_cluster_hint(dev->cpu, false);
	wfi_enter(dev->cpu);
	return index;
}

static int mtk_mcidle_enter(struct cpuidle_device *dev,
			    struct cpuidle_driver *drv, int index)
{
	mcdi_disable_deep_states(dev, drv);
	mcdi_set_menu_cluster_hint(dev->cpu, index >= MCDI_STATE_CLUSTER_OFF);
	mcdi_enter(dev->cpu);
	return index;
}

int mcdi_get_mcdi_idle_state(int idx)
{
	int state = MCDI_STATE_CLUSTER_OFF;

	if (idx >= 0 && idx < NR_TYPES)
		state = mcdi_idle_state_mapping[idx];

	return state;
}

struct cpuidle_driver *mcdi_state_tbl_get(int cpu)
{
	int tbl_idx;

	tbl_idx = mcdi_state_table_idx_map[cpu];

	return &mtk_acao_mcdi_state[tbl_idx];
}

static long mcdi_do_work(void *pData)
{
	int cpu;
	int idx;
	struct cpuidle_driver *drv;
	struct cpuidle_driver *tbl;

	cpu = smp_processor_id();
	drv = cpuidle_get_driver();
	if (!drv) {
		pr_info("%s, cpuidle_idle_drv = NULL\n", __func__);
		return 0;
	}

	tbl = mcdi_state_tbl_get(cpu);
	drv->states[0].enter = mtk_rgidle_enter;
	drv->states[0].exit_latency = tbl->states[0].exit_latency;
	drv->states[0].exit_latency_ns =
			tbl->states[0].exit_latency * NSEC_PER_USEC;
	drv->states[0].target_residency = tbl->states[0].target_residency;
	drv->states[0].target_residency_ns =
			tbl->states[0].target_residency * NSEC_PER_USEC;

	if (drv->state_count > 1) {
		drv->states[1].enter = mtk_mcidle_enter;
		drv->states[1].exit_latency =
			tbl->states[MCDI_STATE_CPU_OFF].exit_latency;
		drv->states[1].exit_latency_ns =
			tbl->states[MCDI_STATE_CPU_OFF].exit_latency *
			NSEC_PER_USEC;
		drv->states[1].target_residency =
			tbl->states[MCDI_STATE_CPU_OFF].target_residency;
		drv->states[1].target_residency_ns =
			tbl->states[MCDI_STATE_CPU_OFF].target_residency *
			NSEC_PER_USEC;
	}

	/*
	 * On Linux 7.3+, expose state 2 (CLUSTER_OFF) to the cpuidle governor so
	 * it evaluates tick_nohz_get_sleep_length() before tick_nohz_idle_stop_tick()
	 * and passes the cluster residency hint via the selected state index.
	 * Deeper PSCI indices (3..N on 7.3+, 2..N on older kernels) remain unusable.
	 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(7, 3, 0)
	if (drv->state_count > 2) {
		drv->states[2].enter = mtk_mcidle_enter;
		drv->states[2].flags &= ~CPUIDLE_FLAG_UNUSABLE;
		drv->states[2].exit_latency =
			tbl->states[MCDI_STATE_CLUSTER_OFF].exit_latency;
		drv->states[2].exit_latency_ns =
			tbl->states[MCDI_STATE_CLUSTER_OFF].exit_latency *
			NSEC_PER_USEC;
		drv->states[2].target_residency =
			tbl->states[MCDI_STATE_CLUSTER_OFF].target_residency;
		drv->states[2].target_residency_ns =
			tbl->states[MCDI_STATE_CLUSTER_OFF].target_residency *
			NSEC_PER_USEC;
	}
	for (idx = 3; idx < drv->state_count; ++idx) {
#else
	for (idx = 2; idx < drv->state_count; ++idx) {
#endif
		drv->states[idx].enter = mtk_mcidle_enter;
		drv->states[idx].flags |= CPUIDLE_FLAG_UNUSABLE;
		drv->states[idx].exit_latency = INT_MAX;
		drv->states[idx].exit_latency_ns = S64_MAX;
		drv->states[idx].target_residency = INT_MAX;
		drv->states[idx].target_residency_ns = S64_MAX;
	}

	pr_info("%s, register idle for cpu %d (states=%d)\n",
		__func__, cpu, drv->state_count);
	return 0;
}

int mtk_cpuidle_register_driver(void)
{
	int cpu;

	cpuidle_pause_and_lock();
	for_each_online_cpu(cpu) {
		work_on_cpu(cpu, mcdi_do_work, NULL);
	}
	cpuidle_resume_and_unlock();

	return 0;
}
EXPORT_SYMBOL_GPL(mtk_cpuidle_register_driver);
