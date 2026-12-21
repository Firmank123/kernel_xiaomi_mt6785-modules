/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MTK_CP_POLICY_H
#define _MTK_CP_POLICY_H

#ifdef __KERNEL__
#include <linux/limits.h>
#include <linux/stddef.h>
#include <linux/types.h>
#else
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#endif

/* 4.19 JEITA thresholds; recovery values add hysteresis at the band edges */
#define JEITA_T2_C         15
#define JEITA_T3_C         48
#define JEITA_T2_RECOVER_C 17
#define JEITA_T3_RECOVER_C 46

enum jeita_band {
	JEITA_ABOVE_T4,
	JEITA_T3_T4,
	JEITA_T2_T3,
	JEITA_T1P5_T2,
	JEITA_T1_T1P5,
	JEITA_T0_T1,
	JEITA_TN1_T0,
	JEITA_BELOW_T0,
};

static inline enum jeita_band
jeita_next(enum jeita_band prev, int temp_c)
{
	if (temp_c >= 60)
		return JEITA_ABOVE_T4;
	if (temp_c > JEITA_T3_C) {
		if (prev == JEITA_ABOVE_T4 && temp_c >= 58)
			return JEITA_ABOVE_T4;
		return JEITA_T3_T4;
	}
	if (temp_c >= JEITA_T2_C) {
		if (prev == JEITA_T3_T4 && temp_c >= JEITA_T3_RECOVER_C)
			return JEITA_T3_T4;
		if (prev == JEITA_T1P5_T2 && temp_c <= JEITA_T2_RECOVER_C)
			return JEITA_T1P5_T2;
		return JEITA_T2_T3;
	}
	if (temp_c >= 10) {
		if (prev == JEITA_T2_T3 && temp_c < 13)
			return JEITA_T2_T3;
		if ((prev == JEITA_T1_T1P5 ||
		     prev == JEITA_T0_T1) && temp_c <= 11)
			return prev;
		return JEITA_T1P5_T2;
	}
	if (temp_c >= 5) {
		if ((prev == JEITA_T0_T1 ||
		     prev == JEITA_TN1_T0 ||
		     prev == JEITA_BELOW_T0) && temp_c <= 5)
			return prev;
		return JEITA_T1_T1P5;
	}
	if (temp_c >= 0) {
		if ((prev == JEITA_BELOW_T0 ||
		     prev == JEITA_TN1_T0) && temp_c <= 1)
			return prev;
		return JEITA_T0_T1;
	}
	if (temp_c >= -10) {
		if (prev == JEITA_BELOW_T0 && temp_c <= -9)
			return JEITA_BELOW_T0;
		return JEITA_TN1_T0;
	}
	return JEITA_BELOW_T0;
}

static inline int jeita_cv_mv(enum jeita_band state, bool ffc)
{
	switch (state) {
	case JEITA_ABOVE_T4:
	case JEITA_T3_T4:
		return 4100;
	case JEITA_T2_T3:
		return ffc ? 4480 : 4450;
	default:
		return 4450;
	}
}

static inline int jeita_fcc_ua(enum jeita_band state)
{
	switch (state) {
	case JEITA_T3_T4:
		return 2450000;
	case JEITA_T2_T3:
		return 6000000;
	case JEITA_T1P5_T2:
		return 3900000;
	case JEITA_T1_T1P5:
		return 2450000;
	case JEITA_T0_T1:
		return 1000000;
	case JEITA_TN1_T0:
		return 500000;
	default:
		return 0;
	}
}

static inline bool jeita_charging_allowed(enum jeita_band state)
{
	return state != JEITA_ABOVE_T4 && state != JEITA_BELOW_T0;
}

static inline int effective_fcc_ua(const int *voters, size_t count,
				   int current_max_ua)
{
	int fcc = current_max_ua;
	size_t i;

	for (i = 0; i < count; i++)
		if (voters[i] > 0 && voters[i] < fcc)
			fcc = voters[i];
	return fcc;
}

#define UNVERIFIED_FCC_UA 4800000

static inline int unverified_fcc_ua(bool verified)
{
	return verified ? INT_MAX : UNVERIFIED_FCC_UA;
}

struct cp_limits {
	int bat_volt_lp_mv;
	int bat_curr_lp_ma;
	int apdo_max_curr_ma;
	int apdo_max_volt_mv;
};

struct cp_sample {
	int vbat_mv;
	int ibat_ma;
	int ibus_ma;
	int vbus_mv;
	bool vbat_reg;
	bool ibat_reg;
	bool bus_ocp_alarm;
	bool bus_ovp_alarm;
};

static inline int cp_servo_step(const struct cp_limits *l,
				const struct cp_sample *s)
{
	int step_vbat = 0, step_ibat = 0, step_ibus = 0;
	int ibus_limit = l->apdo_max_curr_ma;

	if (s->vbat_mv > l->bat_volt_lp_mv)
		step_vbat = -1;
	else if (s->vbat_mv < l->bat_volt_lp_mv - 10)
		step_vbat = 1;

	if (s->ibat_ma < l->bat_curr_lp_ma - 50)
		step_ibat = 1;
	else if (s->ibat_ma > l->bat_curr_lp_ma)
		step_ibat = -1;

	if (s->ibus_ma < ibus_limit)
		step_ibus = 1;
	else if (s->ibus_ma > ibus_limit + 50)
		step_ibus = -1;

	if (s->vbat_reg)
		step_vbat = -3;
	if (s->ibat_reg)
		step_ibat = 1;
	if (s->bus_ocp_alarm || s->bus_ovp_alarm)
		step_ibus = -1;

	if (step_vbat < step_ibus && step_vbat < step_ibat)
		return step_vbat;
	if (step_ibus < step_ibat)
		return step_ibus;
	return step_ibat;
}

static inline int cp_request_mv(int current_mv, int step,
				const struct cp_limits *l)
{
	int mv = current_mv + step * 20;

	if (mv < 0)
		mv = 0;
	if (mv > l->apdo_max_volt_mv)
		mv = l->apdo_max_volt_mv;
	return mv;
}

/*
 * 4.19 cp_qc30 taper: VBAT above the loop limit minus 50 mV, IBAT under
 * 1.5 A, sustained for 11 consecutive 500 ms polls.
 */
#define CP_TAPER_VBAT_HYS_MV 50
#define CP_TAPER_IBAT_MA     1500
#define CP_TAPER_MS          5500

static inline bool cp_taper_done(int vbat_mv, int cv_mv, int ibat_ma,
				 int elapsed_ms)
{
	return vbat_mv > cv_mv - CP_TAPER_VBAT_HYS_MV &&
	       ibat_ma < CP_TAPER_IBAT_MA &&
	       elapsed_ms >= CP_TAPER_MS;
}

enum cp_id {
	CP_NONE,
	CP_BQ,
	CP_LN8000,
};

/*
 * 4.19 order: the bq2597x psy is looked up first, ln8000 only when bq did
 * not probe. Inputs are probe results, not DT availability.
 */
static inline enum cp_id
cp_select(bool bq_present, bool ln_present)
{
	if (bq_present)
		return CP_BQ;
	if (ln_present)
		return CP_LN8000;
	return CP_NONE;
}

/*
 * QC charge-pump limits from the 4.19 mt6785.dts cp_qc30 node. The 27 W
 * (class B) and QC3+ rows are only used when the adapter is classified;
 * otherwise they stay DT parity with the base QC3 row.
 */
enum cp_qc_type {
	CP_QC_NONE,
	CP_QC2,
	CP_QC3,
	CP_QC3_CLASSB,
	CP_QC3P,
};

struct cp_qc_limits {
	int bat_volt_max_mv;
	int bat_curr_max_ma;
	int bus_volt_max_mv;
	int bus_curr_max_ma;
};

static inline struct cp_qc_limits
cp_qc3_limits(enum cp_qc_type type)
{
	struct cp_qc_limits l = { 4460, 3600, 12000, 2100 };

	switch (type) {
	case CP_QC3_CLASSB:
		l.bat_curr_max_ma = 5400;
		l.bus_curr_max_ma = 2700;
		break;
	case CP_QC3P:
		l.bat_curr_max_ma = 4500;
		l.bus_curr_max_ma = 2300;
		break;
	default:
		break;
	}
	return l;
}

#endif
