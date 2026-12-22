// SPDX-License-Identifier: GPL-2.0-only
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#include "mtk_charger.h"
#include "mtk_cp_direct_charge.h"
#include "mtk_cp_policy.h"

#define CP_BQ_MIN_INPUT_MA		800
/* 4.19 xm_pps_single_charger_input_current = <2980000>. */
#define CP_BQ_MAX_INPUT_UA		2980000
/* 4.19 xm_pps_single_charger_current = <6000000>. */
#define CP_BQ_TARGET_BAT_UA		6000000
/* 4.19 mi,pd-bat-volt-max / mi,pd-bat-curr-max / mi,pd-bus-curr-max. */
#define CP_BQ_PD_BAT_VOLT_MAX_MV	4460
#define CP_BQ_PD_BAT_CURR_MAX_MA	6000
#define CP_BQ_PD_BUS_CURR_MAX_MA	3000
#define CP_BQ_MIN_BAT_UV		3500000
/* The CP taper exits at CV - 50 mV, so the hard limit sits above 4.46 V. */
#define CP_BQ_MAX_BAT_UV		4550000
#define CP_BQ_MAX_BUS_UV		11000000
#define CP_BQ_MAX_PPS_DROP_UV		600000
/*
 * Software IBUS abort margin above the requested input limit (shared by
 * BQ25968 and LN8000). Must sit above cp_servo_step()'s +50 mA step-down
 * threshold so normal ADC overshoot is regulated down instead of tripping
 * -ERANGE, while remaining well below BQ25968's +750 mA hardware BUS_OCP.
 */
#define CP_BQ_IBUS_MARGIN_UA		250000
#define CP_BQ_MAX_DIE_TEMP		850
#define CP_BQ_RETRY_MS			1000
#define CP_BQ_BUS_FAULT_MAX		3
/* Backoff before a QC session stopped by a fault or thermal exit retries. */
#define CP_BQ_QC_RETRY_MS		5000
/* Backoff before a PD session stopped by JEITA, thermal, or limit exit retries. */
#define CP_BQ_PD_RETRY_MS		5000

/*
 * 4.19 QC pre-start tune: with the pump disabled, pulse VBUS until the
 * headroom over 2*VBAT is positive and at most 300 mV, then enable it.
 */
#define CP_BQ_QC_TUNE_TARGET_UV		300000
#define CP_BQ_QC_TUNE_MAX_RETRY		23
/* The active servo rejects a headroom above this. */
#define CP_BQ_QC_HEADROOM_MAX_UV	800000

/* 4.19 CP JEITA: 48 C warm cutoff, 10 C cool cutoff, 2 C hysteresis. */
#define CP_BQ_CP_TEMP_WARM_C		48
#define CP_BQ_CP_TEMP_COOL_C		10
#define CP_BQ_CP_TEMP_HYST_C		2

/*
 * 4.19 taper: BQ FCC -100 mA/s at CV - 10 mV; CP exits at CV - 50 mV,
 * IBAT < 1.5 A, held for 11 x 500 ms polls (5.5 s).
 */
#define CP_BQ_TAPER_MS			1000
#define CP_BQ_TAPER_STEP_UA		100000
#define CP_BQ_TAPER_MIN_UA		500000
#define CP_BQ_TAPER_HYS_MV		10

/* 4.19 sets the switch charger to 800 mA when the CP exits. */
#define CP_BQ_MAIN_EXIT_UA		800000

/* 4.19 DT xm_pps_single_charger_current_non_verified_pps = <4800000>. */
#define CP_BQ_UNVERIFIED_FCC_UA		4800000
static_assert(UNVERIFIED_FCC_UA == CP_BQ_UNVERIFIED_FCC_UA,
	      "unverified PPS cap must match the 4.19 DT");

enum cp_state {
	CP_IDLE,
	CP_RAMP,
	CP_WAIT_SWITCHING,
	CP_SWITCHING,
	CP_STOPPING,
};

/* 4.19 cp_qc30 DT rows; zero means "not present, keep the policy value". */
struct cp_qc_dt {
	u32 bat_volt_max_mv;
	u32 bat_curr_max_ma;
	u32 bus_volt_max_mv;
	u32 bus_curr_max_ma;
	u32 qc3_27w_bat_curr_max_ma;
	u32 qc3_27w_bus_curr_max_ma;
	u32 qc3p_bat_curr_max_ma;
	u32 qc3p_bus_curr_max_ma;
};

struct cp_direct {
	struct mtk_charger *info;
	const struct cp_ops *ops;
	struct device_node *pump_node;
	struct device_node *auth_node;
	struct i2c_client *pump;
	struct platform_device *auth;
	struct delayed_work taper_work;
	enum cp_state state;
	enum cp_qc_type qc_type;
	struct cp_qc_limits qc_limits;
	struct cp_qc_dt qc_dt;
	/* 4.19 DT limits; the constants above are the fallbacks. */
	int input_ua;
	int target_bat_ua;
	int unverified_fcc_ua;
	int pd_bat_volt_max_mv;
	int pd_bat_curr_max_ma;
	int pd_bus_curr_max_ma;
	u32 session;
	unsigned long sample_after;
	unsigned long last_request;
	unsigned long switch_deadline;
	unsigned long cp_taper_since;
	unsigned long qc_retry_after;
	unsigned long pd_retry_after;
	int mv;
	int ma;
	int allowed_ma;
	int cv_mv;
	/* Unverified PPS FCC cap, latched when direct charge starts. */
	int fcc_ua;
	/* BQ FCC voter after the CV taper. */
	int taper_fcc_ua;
	unsigned int exit_failures;
	unsigned int bus_faults;
	int qc_tune_retries;
	bool taper_active;
	bool cp_taper_active;
	bool jeita_triggered;
	bool main_off;
	bool prepared;
	bool requested_pps;
	bool shutdown;
	bool qc_done;
	bool qc_taper_exit;
	bool qc_refused;
	bool qc_tuning;
	bool qc_tuning_logged;
	bool pd_latch;
};

static const struct cp_ops cp_bq25968_ops = {
	.name = "BQ25968",
	.prepare = bq25968_direct_prepare,
	.sample = bq25968_direct_sample,
	.start = bq25968_direct_start,
	.stop = bq25968_direct_stop,
	.set_vfloat = bq25968_set_vfloat,
	.set_iin = bq25968_set_iin,
};

#if IS_REACHABLE(CONFIG_CHARGER_LN8000)
static const struct cp_ops cp_ln8000_ops = {
	.name = "LN8000",
	.prepare = ln8000_direct_prepare,
	.sample = ln8000_direct_sample,
	.start = ln8000_direct_start,
	.stop = ln8000_direct_stop,
	.set_vfloat = ln8000_set_vfloat,
	.set_iin = ln8000_set_iin,
};
#endif

static bool cp_active;

static void cp_set_state(struct cp_direct *dc, enum cp_state state)
{
	WRITE_ONCE(dc->state, state);
	WRITE_ONCE(cp_active, state == CP_RAMP ||
			      state == CP_WAIT_SWITCHING ||
			      state == CP_SWITCHING);
}

static int cp_limit_ma(int input_ua, int battery_ua)
{
	int ma = CP_BQ_MAX_PPS_MA;

	if (input_ua >= 0)
		ma = min(ma, input_ua / 1000);
	if (battery_ua >= 0)
		ma = min(ma, battery_ua / 2000);
	ma = rounddown(ma, 50);
	return ma >= CP_BQ_MIN_INPUT_MA ? ma : -ERANGE;
}

static bool cp_sample_safe(const struct cp_direct *dc,
			   const struct cp_reading *s, int ma,
			   int max_bus_uv)
{
	int input_ma = min(ma, dc->input_ua / 1000);

	if (!s->present || s->health != POWER_SUPPLY_HEALTH_GOOD || s->vbus_uv <= 0 ||
	    s->vbus_uv > max_bus_uv || s->die_temp >= CP_BQ_MAX_DIE_TEMP ||
	    s->vbat_uv < CP_BQ_MIN_BAT_UV || s->vbat_uv >= CP_BQ_MAX_BAT_UV)
		return false;

	return !s->enabled || (s->ibus_ua >= 0 &&
			       s->ibus_ua <= input_ma * 1000 + CP_BQ_IBUS_MARGIN_UA &&
			       s->ibat_ua >= 0 && s->ibat_ua < CP_BQ_MAX_BAT_UA);
}

/*
 * qc_limits is resolved by cp_prepare(); until then the plain PPS
 * bus limit applies. The 12 V QC ceiling is only a sanity cap: the servo
 * keeps VBUS near 2*VBAT.
 */
static int cp_max_bus_uv(const struct cp_direct *dc)
{
	if (dc->qc_type != CP_QC_NONE && dc->qc_limits.bus_volt_max_mv)
		return dc->qc_limits.bus_volt_max_mv * 1000;
	return CP_BQ_MAX_BUS_UV;
}

/*
 * 4.19 CP JEITA window: stop at 48 C or 10 C, resume only after two degrees
 * of recovery.
 */
static bool cp_jeita_ok(struct cp_direct *dc, int temp)
{
	/* No fresh battery temperature is not a JEITA trip. */
	if (temp == -ENODATA)
		return true;
	if (temp >= CP_BQ_CP_TEMP_WARM_C ||
	    temp <= CP_BQ_CP_TEMP_COOL_C)
		dc->jeita_triggered = true;
	else if (dc->jeita_triggered &&
		 temp <= CP_BQ_CP_TEMP_WARM_C - CP_BQ_CP_TEMP_HYST_C &&
		 temp >= CP_BQ_CP_TEMP_COOL_C + CP_BQ_CP_TEMP_HYST_C)
		dc->jeita_triggered = false;

	return !dc->jeita_triggered;
}

static bool cp_battery_ok(struct cp_direct *dc)
{
	return cp_jeita_ok(dc, mtk_battery_get_fresh_temp());
}

/*
 * Resolve the QC limits: the 4.19 policy row first, then any DT override.
 * The 27 W and QC3+ rows are only reachable when the adapter is classified.
 */
static struct cp_qc_limits
cp_qc_limits(const struct cp_direct *dc, enum cp_qc_type type)
{
	const struct cp_qc_dt *d = &dc->qc_dt;
	struct cp_qc_limits l = cp_qc3_limits(type);

	if (d->bat_volt_max_mv)
		l.bat_volt_max_mv = d->bat_volt_max_mv;
	if (d->bus_volt_max_mv)
		l.bus_volt_max_mv = d->bus_volt_max_mv;

	switch (type) {
	case CP_QC3_CLASSB:
		if (d->qc3_27w_bat_curr_max_ma)
			l.bat_curr_max_ma = d->qc3_27w_bat_curr_max_ma;
		if (d->qc3_27w_bus_curr_max_ma)
			l.bus_curr_max_ma = d->qc3_27w_bus_curr_max_ma;
		break;
	case CP_QC3P:
		if (d->qc3p_bat_curr_max_ma)
			l.bat_curr_max_ma = d->qc3p_bat_curr_max_ma;
		if (d->qc3p_bus_curr_max_ma)
			l.bus_curr_max_ma = d->qc3p_bus_curr_max_ma;
		break;
	default:
		if (d->bat_curr_max_ma)
			l.bat_curr_max_ma = d->bat_curr_max_ma;
		if (d->bus_curr_max_ma)
			l.bus_curr_max_ma = d->bus_curr_max_ma;
		break;
	}
	return l;
}

static void cp_qc_parse_dt(struct cp_direct *dc, struct device_node *np)
{
	struct cp_qc_dt *d = &dc->qc_dt;

	of_property_read_u32(np, "mi,qc3-bat-volt-max", &d->bat_volt_max_mv);
	of_property_read_u32(np, "mi,qc3-bat-curr-max", &d->bat_curr_max_ma);
	of_property_read_u32(np, "mi,qc3-bus-volt-max", &d->bus_volt_max_mv);
	of_property_read_u32(np, "mi,qc3-bus-curr-max", &d->bus_curr_max_ma);
	of_property_read_u32(np, "mi,qc3-27w-bat-curr-max",
			     &d->qc3_27w_bat_curr_max_ma);
	of_property_read_u32(np, "mi,qc3-27w-bus-curr-max",
			     &d->qc3_27w_bus_curr_max_ma);
	of_property_read_u32(np, "mi,qc3p-bat-curr-max",
			     &d->qc3p_bat_curr_max_ma);
	of_property_read_u32(np, "mi,qc3p-bus-curr-max",
			     &d->qc3p_bus_curr_max_ma);
}

/*
 * 4.19 PPS/PD limits. The hard-coded 4.19 values stay as fallbacks so an
 * older base DTB without these properties keeps the same behavior.
 */
static void cp_parse_dt(struct cp_direct *dc, struct device_node *np)
{
	u32 val;

	dc->input_ua = CP_BQ_MAX_INPUT_UA;
	if (of_property_read_u32(np, "xm_pps_single_charger_input_current",
				 &val) >= 0)
		dc->input_ua = val;
	dc->target_bat_ua = CP_BQ_TARGET_BAT_UA;
	if (of_property_read_u32(np, "xm_pps_single_charger_current", &val) >= 0)
		dc->target_bat_ua = val;
	dc->unverified_fcc_ua = CP_BQ_UNVERIFIED_FCC_UA;
	if (of_property_read_u32(np,
				 "xm_pps_single_charger_current_non_verified_pps",
				 &val) >= 0)
		dc->unverified_fcc_ua = val;
	dc->pd_bat_volt_max_mv = CP_BQ_PD_BAT_VOLT_MAX_MV;
	if (of_property_read_u32(np, "mi,pd-bat-volt-max", &val) >= 0)
		dc->pd_bat_volt_max_mv = val;
	dc->pd_bat_curr_max_ma = CP_BQ_PD_BAT_CURR_MAX_MA;
	if (of_property_read_u32(np, "mi,pd-bat-curr-max", &val) >= 0)
		dc->pd_bat_curr_max_ma = val;
	dc->pd_bus_curr_max_ma = CP_BQ_PD_BUS_CURR_MAX_MA;
	if (of_property_read_u32(np, "mi,pd-bus-curr-max", &val) >= 0)
		dc->pd_bus_curr_max_ma = val;
	cp_qc_parse_dt(dc, np);
}

/*
 * QC3 voltage pulses: D+ asks the adapter up, D- asks it down. The 6.6
 * charger only exposes set_dp/set_dm, so emulate the 0.6 V pulse with the
 * same 0.6 V -> 3.3 V sequence used for HVDCP detection.
 */
static int cp_qc_pulse(struct mtk_charger *info, bool up)
{
#if IS_ENABLED(CONFIG_OEM_HVDCP_ALGO)
	int ret;

	if (up) {
		ret = charger_dev_set_dp_voltage(info->chg1_dev, 600000);
		if (ret)
			return ret;
		udelay(100);
		return charger_dev_set_dp_voltage(info->chg1_dev, 3300000);
	}
	ret = charger_dev_set_dm_voltage(info->chg1_dev, 600000);
	if (ret)
		return ret;
	udelay(100);
	return charger_dev_set_dm_voltage(info->chg1_dev, 3300000);
#else
	(void)info;
	(void)up;
	return -EOPNOTSUPP;
#endif
}

/*
 * bq25968_set_iin() programs BUS_OCP, which is a protection ceiling, not a
 * regulated input current. Without D+/D- control there is no way to steer
 * the QC adapter, so refuse instead of pretending the OCP writes regulate.
 */
static int cp_qc_apply(struct cp_direct *dc, int step)
{
	int ret;

	if (!step)
		return 0;
	if (!dc->qc_tuning) {
		dc->qc_refused = true;
		return -EOPNOTSUPP;
	}
	ret = cp_qc_pulse(dc->info, step > 0);
	if (ret != -EOPNOTSUPP)
		return ret;
	dc->qc_refused = true;
	dc->qc_tuning = false;
	if (!dc->qc_tuning_logged) {
		dc->qc_tuning_logged = true;
		dev_info(&dc->info->pdev->dev,
			 "QC adapter: D+/D- tuning unavailable, staying on switch charging\n");
	}
	return ret;
}

/*
 * 4.19 FLASH2_ENTRY_1: with the pump disabled, pulse the adapter until
 * VBUS sits in 2*VBAT + (0, 300] mV, then enable the pump. Without D+/D-
 * control (MT6360) VBUS cannot move, so the pump only starts when the
 * servo's own headroom window accepts it; otherwise stay on the switch
 * charger.
 */
static int cp_qc_pretune(struct cp_direct *dc, const struct cp_reading *s)
{
	int headroom = s->vbus_uv - 2 * s->vbat_uv;
	int max_headroom = CP_BQ_QC_TUNE_TARGET_UV;
	int ret;

	if (!s->present || s->vbus_uv <= 0 || s->vbat_uv < CP_BQ_MIN_BAT_UV)
		return -ERANGE;
	if (!dc->qc_tuning)
		max_headroom = CP_BQ_QC_HEADROOM_MAX_UV;
	if (headroom > 0 && headroom <= max_headroom) {
		dc->mv = s->vbus_uv / 1000;
		return 1;
	}
	if (!dc->qc_tuning) {
		if (!dc->qc_tuning_logged) {
			dc->qc_tuning_logged = true;
			dev_info(&dc->info->pdev->dev,
				 "QC adapter: VBUS %d mV outside the CP window for VBAT %d mV, staying on switch charging\n",
				 s->vbus_uv / 1000, s->vbat_uv / 1000);
		}
		return -ECANCELED;
	}
	if (dc->qc_tune_retries++ >= CP_BQ_QC_TUNE_MAX_RETRY) {
		dev_info(&dc->info->pdev->dev,
			 "QC adapter: VBUS tune failed at %d mV, staying on switch charging\n",
			 s->vbus_uv / 1000);
		return -ECANCELED;
	}
	ret = cp_qc_apply(dc, headroom <= 0 ? 1 : -1);
	return ret ? ret : 0;
}

static int cp_allowed_ma(struct mtk_charger *info)
{
	struct cp_direct *dc = info->cp;
	struct charger_data *data = &info->chg_data[CHG1_SETTING];
	enum cp_qc_type qc = mtk_cp_qc_type(info);
	int limit, usb_limit, ma;
	bool path_enabled;

	if (info->bootmode || !info->enable_hv_charging || info->usb_unlimited ||
	    info->cmd_discharging || info->water_detected || info->atm_enabled ||
	    READ_ONCE(info->is_suspend) || info->safety_timeout || info->vbusov_stat ||
	    info->sc.disable_charger || info->sc.solution == SC_REDUCE ||
	    info->sc.solution == SC_KEEP ||
	    (qc == CP_QC_NONE &&
	     info->select_adapter != info->adapter_dev[PD]) ||
	    READ_ONCE(info->cp_exit) ||
	    charger_dev_is_powerpath_enabled(info->chg1_dev, &path_enabled) || !path_enabled ||
	    !cp_battery_ok(info->cp))
		return -EAGAIN;

	limit = READ_ONCE(data->thermal_input_current_limit);
	usb_limit = READ_ONCE(data->usb_input_current_limit);
	if (usb_limit >= 0 && (limit < 0 || usb_limit < limit))
		limit = usb_limit;
	ma = cp_limit_ma(limit, READ_ONCE(data->thermal_charging_current_limit));
	if (qc != CP_QC_NONE && ma > 0) {
		struct cp_qc_limits ql = cp_qc_limits(dc, qc);

		ma = min(ma, ql.bus_curr_max_ma);
		ma = min(ma, ql.bat_curr_max_ma / 2);
	}
	return ma;
}

/*
 * One helper owns the primary charger handoff. While the CP runs the
 * primary charger must not conduct in parallel; on exit it comes back at
 * the 4.19 800 mA and the normal algorithm re-regulates it.
 */
static int cp_main_charger(struct mtk_charger *info, bool enable)
{
	struct power_supply *chg_psy;
	int ret;

	if (!enable)
		return charger_dev_enable(info->chg1_dev, false);
	ret = charger_dev_set_charging_current(info->chg1_dev,
					       CP_BQ_MAIN_EXIT_UA);
	if (ret)
		return ret;
	ret = charger_dev_enable(info->chg1_dev, true);
	if (!ret) {
		chg_psy = power_supply_get_by_name("primary_chg");
		if (chg_psy) {
			power_supply_changed(chg_psy);
			power_supply_put(chg_psy);
		}
	}
	return ret;
}

/*
 * BQ FCC taper: once VBAT is within 10 mV of CV, drop the FCC voter by
 * 100 mA per second. The poll resets it when VBAT falls back.
 */
static void cp_taper_work(struct work_struct *work)
{
	struct cp_direct *dc =
		container_of(work, struct cp_direct, taper_work.work);
	struct mtk_charger *info = dc->info;
	int taper;

	if (READ_ONCE(info->is_suspend) || !READ_ONCE(dc->taper_active) ||
	    READ_ONCE(dc->state) != CP_SWITCHING)
		return;
	taper = READ_ONCE(dc->taper_fcc_ua);
	if (taper > CP_BQ_TAPER_MIN_UA)
		WRITE_ONCE(dc->taper_fcc_ua, taper - CP_BQ_TAPER_STEP_UA);
	schedule_delayed_work(&dc->taper_work, msecs_to_jiffies(CP_BQ_TAPER_MS));
}

/*
 * 4.19 servo: the policy helper picks the smallest of the VBAT, IBAT, and
 * IBUS steps in mV/mA; the driver only converts the pump sample and keeps
 * safe voltage clamping.
 */
static int cp_servo(struct cp_direct *dc, const struct cp_reading *s,
		    bool active, int *step_out)
{
	struct cp_limits limits;
	struct cp_sample ps;
	int vbat_mv = s->vbat_uv / 1000;
	int input_ma = min(dc->ma, dc->input_ua / 1000);
	int headroom = s->vbus_uv - 2 * s->vbat_uv;
	int limit_mv = min(rounddown(2 * vbat_mv + 750, 20),
			   cp_max_bus_uv(dc) / 1000);
	int mv, step, fcc_ua;

	*step_out = 0;
	if (!cp_sample_safe(dc, s, dc->ma, cp_max_bus_uv(dc)))
		return -ERANGE;

	if (!active) {
		if (s->enabled || s->switching)
			return -EIO;
		mv = dc->mv ?: roundup(vbat_mv * 213 / 100, 20);
		if (s->bus_high || headroom > 750000)
			mv -= 100;
		else if (s->bus_low || headroom < 160000)
			mv += 100;
		mv = max(mv, 2 * vbat_mv + 80);
		return min(mv, limit_mv);
	}

	if (!s->enabled || !s->switching)
		return -EIO;
	if (headroom <= 0 || headroom > 800000)
		return -EIO;

	if (dc->mv * 1000 > s->vbus_uv) {
		int drop_uv = dc->mv * 1000 - s->vbus_uv;

		limit_mv += rounddown(min(drop_uv, CP_BQ_MAX_PPS_DROP_UV) / 1000, 20);
	}

	limits.bat_volt_lp_mv = dc->cv_mv;
	limits.bat_curr_lp_ma =
		min(min(dc->ma * 2000, dc->taper_fcc_ua), dc->target_bat_ua) / 1000;
	limits.apdo_max_curr_ma = input_ma;
	limits.apdo_max_volt_mv = limit_mv;
	if (dc->qc_type != CP_QC_NONE) {
		limits.bat_volt_lp_mv = min(limits.bat_volt_lp_mv,
					    dc->qc_limits.bat_volt_max_mv);
		limits.bat_curr_lp_ma = min(limits.bat_curr_lp_ma,
					    dc->qc_limits.bat_curr_max_ma);
		limits.apdo_max_curr_ma = min(limits.apdo_max_curr_ma,
					      dc->qc_limits.bus_curr_max_ma);
	} else {
		limits.bat_curr_lp_ma = min(limits.bat_curr_lp_ma,
					    dc->pd_bat_curr_max_ma);
		limits.apdo_max_curr_ma = min(limits.apdo_max_curr_ma,
					      dc->pd_bus_curr_max_ma);
	}

	/*
	 * 4.19 pd_policy_manager.c clamps IBAT/IBUS dynamically from the
	 * effective FCC vote every servo tick (thermal, step, JEITA, verify)
	 * so level changes regulate smoothly without tearing down the PD
	 * contract. cp_sample_safe() keeps the session ceiling so stepping
	 * down from a higher current cannot falsely trip -ERANGE.
	 */
	fcc_ua = mtk_cp_direct_fcc_ua();
	if (fcc_ua > 0 && fcc_ua < INT_MAX) {
		limits.bat_curr_lp_ma = min(limits.bat_curr_lp_ma,
					    fcc_ua / 1000);
		limits.apdo_max_curr_ma = min(limits.apdo_max_curr_ma,
					      fcc_ua / 2000);
	}

	ps.vbat_mv = vbat_mv;
	ps.ibat_ma = s->ibat_ua / 1000;
	ps.ibus_ma = s->ibus_ua / 1000;
	ps.vbus_mv = s->vbus_uv / 1000;
	ps.vbat_reg = false;
	ps.ibat_reg = false;
	ps.bus_ocp_alarm = s->health == POWER_SUPPLY_HEALTH_OVERCURRENT;
	ps.bus_ovp_alarm = s->health == POWER_SUPPLY_HEALTH_OVERVOLTAGE;

	step = cp_servo_step(&limits, &ps);
	mv = cp_request_mv(dc->mv, step, &limits);
	*step_out = step;

	if (s->bus_low || s->bus_high) {
		if (++dc->bus_faults > CP_BQ_BUS_FAULT_MAX)
			return -EIO;
		mv += s->bus_low ? 100 : -100;
	} else {
		dc->bus_faults = 0;
	}

	return clamp(mv, 2 * vbat_mv + 80, limit_mv);
}

static int cp_taper(struct cp_direct *dc, const struct cp_reading *s)
{
	int vbat_mv = s->vbat_uv / 1000;
	int ibat_ma = s->ibat_ua / 1000;
	unsigned long elapsed;

	if (vbat_mv > dc->cv_mv - CP_BQ_TAPER_HYS_MV) {
		if (!READ_ONCE(dc->taper_active)) {
			WRITE_ONCE(dc->taper_active, true);
			schedule_delayed_work(&dc->taper_work,
					      msecs_to_jiffies(CP_BQ_TAPER_MS));
		}
	} else {
		WRITE_ONCE(dc->taper_active, false);
		cancel_delayed_work(&dc->taper_work);
		dc->taper_fcc_ua = min(dc->ma * 2000, dc->fcc_ua);
	}

	if (vbat_mv > dc->cv_mv - CP_TAPER_VBAT_HYS_MV &&
	    ibat_ma < CP_TAPER_IBAT_MA) {
		if (!dc->cp_taper_active) {
			dc->cp_taper_active = true;
			dc->cp_taper_since = jiffies;
		}
	} else {
		dc->cp_taper_active = false;
	}
	if (!dc->cp_taper_active)
		return 0;

	elapsed = jiffies_to_msecs(jiffies - dc->cp_taper_since);
	if (!cp_taper_done(vbat_mv, dc->cv_mv, ibat_ma, elapsed))
		return 0;

	dev_info(&dc->info->pdev->dev, "%s taper done: vbat=%d mV ibat=%d mA\n",
		 dc->ops->name, vbat_mv, ibat_ma);
	if (dc->qc_type != CP_QC_NONE)
		dc->qc_taper_exit = true;
	return -ECANCELED;
}

static int cp_stop(struct mtk_charger *info, bool restore_main)
{
	struct cp_direct *dc = info->cp;
	u32 vbus;
	int ret, restore_ret;

	cp_set_state(dc, CP_STOPPING);
	cancel_delayed_work_sync(&dc->taper_work);
	WRITE_ONCE(dc->taper_active, false);
	dc->cp_taper_active = false;
	if (dc->prepared) {
		ret = dc->ops->stop(dc->pump);
		if (ret)
			goto out_fail;
		dc->prepared = false;
	}
	if (dc->requested_pps) {
		ret = xiaomi_pd_direct_exit(dc->auth, dc->exit_failures == 2);
		if (ret == -ECONNRESET)
			dc->exit_failures = 3;
		else if ((ret == -EIO || ret == -EOPNOTSUPP) && dc->exit_failures < 2)
			dc->exit_failures++;

		if (ret == -ENODATA && !charger_dev_get_vbus(info->chg1_dev, &vbus) &&
		    vbus <= 5500000)
			ret = 0;
		if (ret)
			goto out_fail;
		dc->requested_pps = false;
	}
	if (dc->main_off) {
		/*
		 * A stop caused by a safety gate (can_charge false) must not
		 * force the main charger back on; the normal algorithm owns it
		 * until the gate clears. CP taper/JEITA exits and shutdown do
		 * restore it at the 4.19 800 mA.
		 */
		if (restore_main) {
			ret = cp_main_charger(info, true);
			if (ret)
				return ret;
		}
		dc->main_off = false;
	}
	dc->taper_fcc_ua = 0;
	if (dc->qc_type != CP_QC_NONE) {
		dc->qc_done = true;
		/*
		 * A taper is the normal end of the QC session and a refused
		 * D+/D- servo is permanent for this adapter, so both latch.
		 * A fault or a thermal exit re-arms after a backoff so the
		 * next valid sample can retry instead of latching until
		 * replug.
		 */
		if (!dc->qc_taper_exit && !dc->qc_refused)
			dc->qc_retry_after = jiffies +
				msecs_to_jiffies(CP_BQ_QC_RETRY_MS);
	} else if (!dc->pd_latch) {
		dc->pd_retry_after = jiffies +
			msecs_to_jiffies(CP_BQ_PD_RETRY_MS);
	}
	cp_set_state(dc, CP_IDLE);
	dev_info(&info->pdev->dev, "%s in standby; %s\n", dc->ops->name,
		 dc->qc_type != CP_QC_NONE ? "QC session finished" :
					     "released PD contract");
	return 0;

out_fail:
	/*
	 * The pump is stopped or its PD exit is unconfirmed, but the main
	 * charger is still off: never leave the port without a conducting
	 * charger. main_off is only set after a successful disable.
	 * A still-prepared pump is left alone so it never runs in parallel
	 * with the main charger.
	 */
	if (restore_main && dc->main_off && !dc->prepared) {
		restore_ret = cp_main_charger(info, true);
		if (!restore_ret)
			dc->main_off = false;
		else
			dev_warn(&info->pdev->dev,
				 "%s failed to restore the main charger: %d\n",
				 dc->ops->name, restore_ret);
	}
	return ret;
}

static int cp_prepare(struct mtk_charger *info, u32 session, int ma,
		      bool pd_verified)
{
	struct cp_direct *dc = info->cp;
	struct chg_alg_device *alg;
	u32 cv_uv = 0;
	bool enabled = true;
	int ret, i;

	dc->session = session;
	dc->pd_latch = true;
	dc->qc_type = mtk_cp_qc_type(info);
	dc->qc_limits = cp_qc_limits(dc, dc->qc_type);
	dc->qc_tuning = dc->qc_type != CP_QC_NONE;
	dc->qc_tuning_logged = false;
	dc->qc_tune_retries = 0;
	dc->qc_taper_exit = false;
	dc->qc_refused = false;
	/*
	 * 4.19 pd_verified_checked: latch the unverified PPS cap once per
	 * session from PD adapter verification (not battery verification).
	 */
	dc->fcc_ua = (dc->qc_type != CP_QC_NONE || pd_verified) ?
		     INT_MAX : dc->unverified_fcc_ua;
	ret = dc->ops->prepare(dc->pump);
	if (ret)
		return ret;
	dc->prepared = true;
	cp_set_state(dc, CP_RAMP);
	dc->sample_after = jiffies;
	dc->mv = 0;
	dc->bus_faults = 0;
	dc->taper_active = false;
	dc->cp_taper_active = false;
	dc->exit_failures = 0;
	if (ma > dc->fcc_ua / 2000)
		ma = dc->fcc_ua / 2000;
	if (dc->qc_type != CP_QC_NONE)
		ma = min(ma, dc->qc_limits.bus_curr_max_ma);
	else
		ma = min(ma, dc->pd_bus_curr_max_ma);
	WRITE_ONCE(dc->ma, ma);
	dc->taper_fcc_ua = min(dc->ma * 2000, dc->fcc_ua);

	if (charger_dev_get_constant_voltage(info->chg1_dev, &cv_uv))
		dc->cv_mv = 4450;
	else
		dc->cv_mv = clamp((int)(cv_uv / 1000), 4100, 4460);
	if (dc->qc_type != CP_QC_NONE)
		dc->cv_mv = min(dc->cv_mv, dc->qc_limits.bat_volt_max_mv);
	else
		dc->cv_mv = min(dc->cv_mv, dc->pd_bat_volt_max_mv);

	ret = dc->ops->set_vfloat(dc->pump, dc->cv_mv * 1000);
	if (!ret)
		ret = dc->ops->set_iin(dc->pump, dc->ma * 1000);
	if (ret)
		return ret;

	for (i = 0; i < MAX_ALG_NO; i++) {
		alg = info->alg[i];
		if (alg && chg_alg_is_algo_running(alg) && chg_alg_stop_algo(alg))
			return -EIO;
	}
	ret = cp_main_charger(info, false);
	if (!ret) {
		dc->main_off = true;
		ret = charger_dev_is_enabled(info->chg1_dev, &enabled);
	}
	return ret ?: (enabled ? -EIO : 0);
}

static int cp_update(struct mtk_charger *info)
{
	struct cp_direct *dc = info->cp;
	struct cp_reading sample;
	bool enabled = true;
	int mv, ret, step;

	ret = charger_dev_is_enabled(info->chg1_dev, &enabled);
	if (ret || enabled) {
		dev_warn(&info->pdev->dev, "%s primary charger check: ret=%d enabled=%d\n",
			 dc->ops->name, ret, enabled);
		return ret ?: -EIO;
	}
	ret = dc->ops->sample(dc->pump, &sample);
	if (ret)
		return ret;

	if (dc->qc_type != CP_QC_NONE && dc->state == CP_RAMP) {
		/* Pre-start headroom tune, pump still disabled. */
		ret = cp_qc_pretune(dc, &sample);
		if (ret < 0) {
			dev_warn(&info->pdev->dev,
				 "%s QC pre-start tune rejected: %d\n",
				 dc->ops->name, ret);
			return ret;
		}
		if (!ret)
			return 0;
	}

	if (dc->state == CP_WAIT_SWITCHING) {
		if (!sample.enabled ||
		    !cp_sample_safe(dc, &sample, dc->ma, cp_max_bus_uv(dc)) ||
		    sample.bus_low || sample.bus_high) {
			ret = -EIO;
			goto rejected_sample;
		}
		if (!sample.switching)
			return time_after_eq(jiffies, dc->switch_deadline) ? -ETIMEDOUT : 0;
		cp_set_state(dc, CP_SWITCHING);
		dev_info(&info->pdev->dev, "%s switching on %s at %d mV, limit %d mA\n",
			 dc->ops->name,
			 dc->qc_type != CP_QC_NONE ? "QC" : "PPS",
			 dc->mv, dc->ma);
	}

	mv = cp_servo(dc, &sample, dc->state == CP_SWITCHING, &step);
	if (mv < 0) {
		ret = mv;
		goto rejected_sample;
	}
	if (dc->state == CP_RAMP &&
	    (dc->qc_type != CP_QC_NONE || mv == dc->mv)) {
		if (dc->qc_type == CP_QC_NONE &&
		    xiaomi_pd_direct_session(dc->auth, NULL) != dc->session)
			return -ESTALE;
		ret = dc->ops->start(dc->pump);
		if (!ret) {
			dc->switch_deadline = jiffies + msecs_to_jiffies(1200);
			cp_set_state(dc, CP_WAIT_SWITCHING);
		}
		return ret;
	}
	if (dc->state == CP_SWITCHING) {
		ret = cp_taper(dc, &sample);
		if (ret)
			return ret;
	}

	if (dc->qc_type != CP_QC_NONE) {
		/* No PD contract to amend: steer the adapter through D+/D-. */
		if (dc->state != CP_SWITCHING ||
		    time_before(jiffies, dc->last_request + msecs_to_jiffies(1000)))
			return 0;
		ret = cp_qc_apply(dc, step);
		if (ret) {
			dev_warn(&info->pdev->dev,
				 "%s QC request %d mV %d mA failed: %d\n",
				 dc->ops->name, mv, dc->ma, ret);
			return ret;
		}
		dc->mv = mv;
		dc->last_request = jiffies;
		return 0;
	}

	if (mv != dc->mv || time_after_eq(jiffies, dc->last_request + msecs_to_jiffies(1000))) {
		/* A request can reach the source even if TCPM times out waiting for it. */
		dc->requested_pps = true;
		ret = xiaomi_pd_direct_request(dc->auth, dc->session, mv, dc->ma);
		if (ret) {
			dev_warn(&info->pdev->dev, "%s PPS request %d mV %d mA failed: %d\n",
				 dc->ops->name, mv, dc->ma, ret);
			return ret;
		}
		dc->mv = mv;
		dc->last_request = jiffies;
	}
	return 0;

rejected_sample:
	dev_warn(&info->pdev->dev,
		 "%s sample rejected: %d vbus=%d vbat=%d ibus=%d ibat=%d tdie=%d health=%d present=%d en=%d sw=%d low=%d high=%d\n",
		 dc->ops->name, ret, sample.vbus_uv, sample.vbat_uv, sample.ibus_ua,
		 sample.ibat_ua, sample.die_temp, sample.health, sample.present,
		 sample.enabled, sample.switching, sample.bus_low, sample.bus_high);
	return ret;
}

bool cp_owns_port(const struct mtk_charger *info)
{
	const struct cp_direct *dc = info->cp;

	return dc && READ_ONCE(dc->state) != CP_IDLE;
}

bool mtk_cp_is_active(void)
{
	return READ_ONCE(cp_active);
}
EXPORT_SYMBOL_GPL(mtk_cp_is_active);

bool cp_pd_is_verified(const struct mtk_charger *info)
{
	const struct cp_direct *dc = info->cp;

	return dc && dc->auth && xiaomi_pd_is_verified(dc->auth);
}

/*
 * Battery-side current the direct-charge path is allowed to pull, for the
 * normal-charging FCC voter. -1 means "no vote" (path idle or exiting).
 */
int cp_fcc_ua(struct mtk_charger *info)
{
	struct cp_direct *dc = info->cp;
	enum cp_state state;
	int fcc;

	if (!dc)
		return -1;
	state = READ_ONCE(dc->state);
	if (state == CP_IDLE || state == CP_STOPPING)
		return -1;

	/*
	 * dc->ma is the PD bus current; bq25968/ln8000 are 2:1 pumps, so the
	 * battery-side current is twice the bus current.
	 */
	fcc = READ_ONCE(dc->taper_fcc_ua);
	if (fcc <= 0)
		fcc = READ_ONCE(dc->ma) * 2000;
	return min(READ_ONCE(dc->ma) * 2000, fcc);
}

static void cp_qc_rearm(struct cp_direct *dc)
{
	if (dc->qc_type == CP_QC_NONE)
		return;
	dc->qc_done = true;
	dc->qc_retry_after = jiffies + msecs_to_jiffies(CP_BQ_QC_RETRY_MS);
}

unsigned int cp_run(struct mtk_charger *info, bool allowed)
{
	struct cp_direct *dc = info->cp;
	bool pd_verified = false;
	u32 session;
	int ma, ret;

	if (!dc)
		return 0;
	if (READ_ONCE(dc->state) == CP_IDLE) {
		dc->qc_type = mtk_cp_qc_type(info);
		if (dc->qc_type == CP_QC_NONE)
			dc->qc_done = false;
		else if (dc->qc_done && !dc->qc_taper_exit && !dc->qc_refused &&
			 time_after_eq(jiffies, dc->qc_retry_after))
			/* Fault or thermal exit: retry once the backoff expired. */
			dc->qc_done = false;
	}
	if (READ_ONCE(info->is_suspend)) {
		cancel_delayed_work_sync(&dc->taper_work);
		WRITE_ONCE(dc->taper_active, false);
		if (READ_ONCE(dc->state) == CP_IDLE)
			return 0;
	}
	if (dc->shutdown)
		return cp_owns_port(info) && cp_stop(info, true) ?
		       CP_BQ_RETRY_MS : 0;
	if (dc->state == CP_STOPPING)
		return cp_stop(info, allowed) ? CP_BQ_RETRY_MS : 0;
	if (!allowed && dc->state == CP_IDLE) {
		WRITE_ONCE(dc->taper_active, false);
		cancel_delayed_work(&dc->taper_work);
		return 0;
	}

	ma = allowed ? cp_allowed_ma(info) : -EAGAIN;
	dc->allowed_ma = ma > 0 ? ma : 0;
	if (dc->state == CP_IDLE) {
		if (ma < 0 || (dc->qc_type != CP_QC_NONE && dc->qc_done))
			return 0;
		if (!dc->pump)
			dc->pump = of_find_i2c_device_by_node(dc->pump_node);
		/*
		 * of_find_device_by_node(NULL) matches any platform device
		 * without a DT node, so only look up a real phandle.
		 */
		if (!dc->auth && dc->auth_node)
			dc->auth = of_find_device_by_node(dc->auth_node);
		if (!dc->pump || (!dc->auth && dc->qc_type == CP_QC_NONE))
			return 0;
		session = dc->auth ?
			  xiaomi_pd_direct_session(dc->auth, &pd_verified) : 0;
		if (dc->qc_type == CP_QC_NONE &&
		    (!session ||
		     (session == dc->session &&
		      (dc->pd_latch ||
		       time_before(jiffies, dc->pd_retry_after)))))
			return 0;
		ret = cp_prepare(info, session, ma, pd_verified);
		if (ret) {
			if (dc->state == CP_IDLE) {
				/* Keep a failing pump from retrying every poll. */
				cp_qc_rearm(dc);
				return 0;
			}
			goto stop;
		}
	}

	ret = -ECANCELED;
	if (ma < dc->ma ||
	    (dc->qc_type == CP_QC_NONE &&
	     xiaomi_pd_direct_session(dc->auth, NULL) != dc->session)) {
		if (dc->qc_type == CP_QC_NONE && !dc->shutdown)
			dc->pd_latch = false;
		goto stop;
	}
	if (time_before(jiffies, dc->sample_after))
		return CP_BQ_POLL_MS;
	ret = cp_update(info);
	if (ret)
		goto stop;
	dc->sample_after = jiffies + msecs_to_jiffies(CP_BQ_POLL_MS);
	return CP_BQ_POLL_MS;
stop:
	dev_info(&info->pdev->dev, "%s leaving direct charge: %d\n",
		 dc->ops->name, ret);
	return cp_stop(info, allowed) ? CP_BQ_RETRY_MS : 0;
}

static void cp_put(void *data)
{
	struct cp_direct *dc = data;

	cancel_delayed_work_sync(&dc->taper_work);
	WRITE_ONCE(cp_active, false);
	if (dc->pump)
		put_device(&dc->pump->dev);
	if (dc->auth)
		put_device(&dc->auth->dev);
	of_node_put(dc->pump_node);
	of_node_put(dc->auth_node);
}

void cp_init(struct mtk_charger *info)
{
	struct device *dev = &info->pdev->dev;
	struct device_node *bq_node, *ln_node = NULL, *pump_node;
	struct cp_direct *dc;
	enum cp_id id;

	bq_node = of_parse_phandle(dev->of_node, "mediatek,cp-bq25968", 0);
	if (IS_REACHABLE(CONFIG_CHARGER_LN8000)) {
		ln_node = of_parse_phandle(dev->of_node, "mediatek,cp-ln8000", 0);
		if (!ln_node)
			ln_node = of_find_compatible_node(NULL, NULL,
							  "lionsemi,ln8000");
	}
	/*
	 * One pump runs the shared PPS policy. Both DT nodes exist on every
	 * unit, so select on which driver actually probed its chip (4.19
	 * set_*_load_flag), not on DT availability. BQ wins when both did.
	 */
#if IS_REACHABLE(CONFIG_CHARGER_LN8000)
	id = cp_select(READ_ONCE(bq2597x_probed), READ_ONCE(ln8000_probed));
#else
	id = cp_select(READ_ONCE(bq2597x_probed), false);
#endif
	switch (id) {
	case CP_BQ:
		pump_node = bq_node;
		of_node_put(ln_node);
		break;
#if IS_REACHABLE(CONFIG_CHARGER_LN8000)
	case CP_LN8000:
		pump_node = ln_node;
		of_node_put(bq_node);
		break;
#endif
	default:
		of_node_put(bq_node);
		of_node_put(ln_node);
		return;
	}
	if (!pump_node)
		return;
	dc = devm_kzalloc(dev, sizeof(*dc), GFP_KERNEL);
	if (!dc) {
		of_node_put(pump_node);
		return;
	}
	INIT_DELAYED_WORK(&dc->taper_work, cp_taper_work);
	dc->info = info;
	cp_parse_dt(dc, dev->of_node);
#if IS_REACHABLE(CONFIG_CHARGER_LN8000)
	dc->ops = id == CP_LN8000 ? &cp_ln8000_ops : &cp_bq25968_ops;
#else
	dc->ops = &cp_bq25968_ops;
#endif
	dc->pump_node = pump_node;
	dc->auth_node = of_parse_phandle(dev->of_node, "mediatek,cp-pd-auth", 0);
	if (dc->auth_node)
		dc->auth = of_find_device_by_node(dc->auth_node);
	if (!devm_add_action_or_reset(dev, cp_put, dc))
		info->cp = dc;
}

void cp_shutdown(struct mtk_charger *info)
{
	struct cp_direct *dc = info->cp;
	int ret = 0;

	mutex_lock(&info->charger_lock);
	if (dc) {
		dc->shutdown = true;
		cancel_delayed_work_sync(&dc->taper_work);
		WRITE_ONCE(dc->taper_active, false);
		if (cp_owns_port(info))
			ret = cp_stop(info, true);
		if (ret == -EAGAIN && dc->prepared) {
			msleep(CP_BQ_QUIET_MS + 100);
			ret = cp_stop(info, true);
		}
		if (ret && dc->main_off && !dc->prepared)
			cp_main_charger(info, true);
		if (ret)
			dev_warn(&info->pdev->dev,
				 "%s standby or fixed PD unconfirmed\n",
				 dc->ops->name);
	}
	mutex_unlock(&info->charger_lock);
}
