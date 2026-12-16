// SPDX-License-Identifier: GPL-2.0-only
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/slab.h>

#include "mtk_charger.h"
#include "mtk_rosemary_direct_charge.h"

#define ROSEMARY_BQ_MIN_INPUT_MA		800
#define ROSEMARY_BQ_MAX_INPUT_MA		2750
#define ROSEMARY_BQ_TARGET_BAT_UA	5000000
#define ROSEMARY_BQ_MIN_BAT_UV		3500000
#define ROSEMARY_BQ_TAPER_BAT_UV		4280000
#define ROSEMARY_BQ_TAPER_HYST_UV	5000
#define ROSEMARY_BQ_MAX_BAT_UV		4300000
#define ROSEMARY_BQ_MAX_BUS_UV		11000000
#define ROSEMARY_BQ_MAX_PPS_DROP_UV	600000
#define ROSEMARY_BQ_MAX_DIE_TEMP		850
#define ROSEMARY_BQ_RETRY_MS		1000
#define ROSEMARY_BQ_SESSION_MS		120000

enum rosemary_bq_state {
	ROSEMARY_BQ_IDLE,
	ROSEMARY_BQ_RAMP,
	ROSEMARY_BQ_WAIT_SWITCHING,
	ROSEMARY_BQ_SWITCHING,
	ROSEMARY_BQ_STOPPING,
};

struct rosemary_pump_ops {
	const char *name;
	int (*prepare)(struct i2c_client *client);
	int (*sample)(struct i2c_client *client, struct bq25968_sample *sample);
	int (*start)(struct i2c_client *client);
	int (*stop)(struct i2c_client *client);
};

static const struct rosemary_pump_ops bq25968_pump_ops = {
	.name = "BQ25968",
	.prepare = bq25968_direct_prepare,
	.sample = bq25968_direct_sample,
	.start = bq25968_direct_start,
	.stop = bq25968_direct_stop,
};

static const struct rosemary_pump_ops ln8000_pump_ops = {
	.name = "LN8000",
	.prepare = ln8000_direct_prepare,
	.sample = ln8000_direct_sample,
	.start = ln8000_direct_start,
	.stop = ln8000_direct_stop,
};

struct rosemary_bq_direct {
	struct device_node *pump_node;
	struct device_node *ln_node;
	struct device_node *auth_node;
	struct i2c_client *pump;
	const struct rosemary_pump_ops *ops;
	struct platform_device *auth;
	enum rosemary_bq_state state;
	u32 session;
	unsigned long deadline;
	unsigned long sample_after;
	unsigned long last_request;
	unsigned long switch_deadline;
	int mv;
	int ma;
	unsigned int exit_failures;
	bool prepared;
	bool requested_pps;
	bool shutdown;
};

static int rosemary_bq_limit_ma(int input_ua, int battery_ua)
{
	int ma = ROSEMARY_BQ_MAX_PPS_MA;

	if (input_ua >= 0)
		ma = min(ma, input_ua / 1000);
	if (battery_ua >= 0)
		ma = min(ma, battery_ua / 2000);
	ma = rounddown(ma, 50);
	return ma >= ROSEMARY_BQ_MIN_INPUT_MA ? ma : -ERANGE;
}

static bool rosemary_bq_sample_safe(const struct bq25968_sample *s, int ma)
{
	int input_ma = min(ma, ROSEMARY_BQ_MAX_INPUT_MA);

	if (!s->present || s->health != POWER_SUPPLY_HEALTH_GOOD || s->vbus_uv <= 0 ||
	    s->vbus_uv > ROSEMARY_BQ_MAX_BUS_UV || s->die_temp >= ROSEMARY_BQ_MAX_DIE_TEMP ||
	    s->vbat_uv < ROSEMARY_BQ_MIN_BAT_UV || s->vbat_uv >= ROSEMARY_BQ_MAX_BAT_UV)
		return false;

	return !s->enabled || (s->ibus_ua >= 0 && s->ibus_ua <= input_ma * 1000 + 50000 &&
			       s->ibat_ua >= 0 && s->ibat_ua < ROSEMARY_BQ_MAX_BAT_UA);
}

static int rosemary_bq_voltage(const struct bq25968_sample *s, int mv, int ma, bool active)
{
	int vbat_mv = s->vbat_uv / 1000;
	int headroom = s->vbus_uv - 2 * s->vbat_uv;
	int limit_mv = rounddown(2 * vbat_mv + 750, 20);
	int input_ma = min(ma, ROSEMARY_BQ_MAX_INPUT_MA);
	int target_ibat = min(ROSEMARY_BQ_TARGET_BAT_UA, input_ma * 2000);

	if (!rosemary_bq_sample_safe(s, ma))
		return -ERANGE;

	if (active) {
		int drop_uv = mv * 1000 - s->vbus_uv;

		if (!s->enabled || !s->switching || s->bus_high || s->bus_low ||
		    headroom <= 0 || headroom > 800000)
			return -EIO;
		if (drop_uv > 0)
			limit_mv += rounddown(min(drop_uv, ROSEMARY_BQ_MAX_PPS_DROP_UV) / 1000, 20);

		if (s->vbat_uv >= ROSEMARY_BQ_TAPER_BAT_UV ||
		    s->ibat_ua > target_ibat || s->ibus_ua > input_ma * 1000)
			mv -= 20;
		else if (s->vbat_uv < ROSEMARY_BQ_TAPER_BAT_UV - ROSEMARY_BQ_TAPER_HYST_UV &&
			 s->ibus_ua < input_ma * 1000 - 100000 && s->ibat_ua < target_ibat - 50000)
			mv += 20;
		mv = min(mv, limit_mv);
	} else {
		if (s->enabled || s->switching)
			return -EIO;
		if (!mv)
			mv = roundup(vbat_mv * 213 / 100, 20);
		else if (s->bus_high || headroom > 750000)
			mv -= 100;
		else if (s->bus_low || headroom < 160000)
			mv += 100;
	}

	if (mv < 2 * vbat_mv + 80 || mv > limit_mv)
		return -ERANGE;
	return mv;
}

static bool rosemary_bq_battery_ok(void)
{
	struct power_supply *battery;
	union power_supply_propval val;
	int temp = mtk_battery_get_fresh_temp();
	bool ok;

	if (temp < 15 || temp >= 42)
		return false;
	battery = power_supply_get_by_name("battery");
	if (!battery)
		return false;
	ok = !power_supply_get_property(battery, POWER_SUPPLY_PROP_CAPACITY, &val) &&
	     val.intval >= 0 && val.intval < 80;
	power_supply_put(battery);
	return ok;
}

static int rosemary_bq_allowed_ma(struct mtk_charger *info)
{
	struct charger_data *data = &info->chg_data[CHG1_SETTING];
	int limit, usb_limit;
	bool path_enabled;

	if (info->bootmode || !info->enable_hv_charging || info->usb_unlimited ||
	    info->cmd_discharging || info->water_detected || info->atm_enabled ||
	    READ_ONCE(info->is_suspend) || info->safety_timeout || info->vbusov_stat ||
	    info->sc.disable_charger || info->sc.solution == SC_REDUCE ||
	    info->sc.solution == SC_KEEP || info->select_adapter != info->adapter_dev[PD] ||
	    charger_dev_is_powerpath_enabled(info->chg1_dev, &path_enabled) || !path_enabled ||
	    !rosemary_bq_battery_ok())
		return -EAGAIN;

	limit = READ_ONCE(data->thermal_input_current_limit);
	usb_limit = READ_ONCE(data->usb_input_current_limit);
	if (usb_limit >= 0 && (limit < 0 || usb_limit < limit))
		limit = usb_limit;
	return rosemary_bq_limit_ma(limit, READ_ONCE(data->thermal_charging_current_limit));
}

static int rosemary_bq_stop(struct mtk_charger *info)
{
	struct rosemary_bq_direct *dc = info->rosemary_bq;
	u32 vbus;
	int ret;

	WRITE_ONCE(dc->state, ROSEMARY_BQ_STOPPING);
	if (dc->prepared) {
		ret = dc->ops->stop(dc->pump);
		if (ret)
			return ret;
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
			return ret;
		dc->requested_pps = false;
	}
	WRITE_ONCE(dc->state, ROSEMARY_BQ_IDLE);
	dev_info(&info->pdev->dev, "%s in standby; released PD contract\n", dc->ops->name);
	return 0;
}

static int rosemary_bq_prepare(struct mtk_charger *info, u32 session, int ma)
{
	struct rosemary_bq_direct *dc = info->rosemary_bq;
	struct chg_alg_device *alg;
	bool enabled = true;
	int ret, i;

	dc->session = session;
	ret = dc->ops->prepare(dc->pump);
	if (ret)
		return ret;
	dc->prepared = true;
	WRITE_ONCE(dc->state, ROSEMARY_BQ_RAMP);
	dc->deadline = jiffies + msecs_to_jiffies(ROSEMARY_BQ_SESSION_MS);
	dc->sample_after = jiffies;
	dc->mv = 0;
	dc->ma = ma;
	dc->exit_failures = 0;

	for (i = 0; i < MAX_ALG_NO; i++) {
		alg = info->alg[i];
		if (alg && chg_alg_is_algo_running(alg) && chg_alg_stop_algo(alg))
			return -EIO;
	}
	ret = charger_dev_enable(info->chg1_dev, false);
	if (!ret)
		ret = charger_dev_is_enabled(info->chg1_dev, &enabled);
	return ret ?: (enabled ? -EIO : 0);
}

static int rosemary_bq_update(struct mtk_charger *info)
{
	struct rosemary_bq_direct *dc = info->rosemary_bq;
	struct bq25968_sample sample;
	bool enabled = true;
	int mv, ret;

	ret = charger_dev_is_enabled(info->chg1_dev, &enabled);
	if (ret || enabled) {
		dev_warn(&info->pdev->dev, "BQ25968 primary charger check: ret=%d enabled=%d\n",
			 ret, enabled);
		return ret ?: -EIO;
	}
	ret = dc->ops->sample(dc->pump, &sample);
	if (ret) {
		dev_dbg(&info->pdev->dev, "%s sample unavailable: %d\n", dc->ops->name, ret);
		return ret;
	}

	if (dc->state == ROSEMARY_BQ_WAIT_SWITCHING) {
		if (!sample.enabled || !rosemary_bq_sample_safe(&sample, dc->ma) ||
		    sample.bus_low || sample.bus_high) {
			ret = -EIO;
			goto rejected_sample;
		}
		if (!sample.switching)
			return time_after_eq(jiffies, dc->switch_deadline) ? -ETIMEDOUT : 0;
		dc->state = ROSEMARY_BQ_SWITCHING;
		dev_info(&info->pdev->dev, "%s switching on PPS at %d mV, limit %d mA\n",
			 dc->ops->name, dc->mv, dc->ma);
	}

	mv = rosemary_bq_voltage(&sample, dc->mv, dc->ma, dc->state == ROSEMARY_BQ_SWITCHING);
	if (mv < 0) {
		ret = mv;
		goto rejected_sample;
	}
	if (dc->state == ROSEMARY_BQ_RAMP && mv == dc->mv) {
		if (xiaomi_pd_direct_session(dc->auth) != dc->session)
			return -ESTALE;
		ret = dc->ops->start(dc->pump);
		if (!ret) {
			dc->switch_deadline = jiffies + msecs_to_jiffies(1200);
			dc->state = ROSEMARY_BQ_WAIT_SWITCHING;
		}
		return ret;
	}
	if (mv != dc->mv || time_after_eq(jiffies, dc->last_request + msecs_to_jiffies(1000))) {
		if (dc->state == ROSEMARY_BQ_SWITCHING && mv == dc->mv)
			dev_dbg(&info->pdev->dev,
				"BQ25968 hold: req_mv=%d vbus_uv=%d vbat_uv=%d ibus_ua=%d ibat_ua=%d\n",
				mv, sample.vbus_uv, sample.vbat_uv, sample.ibus_ua,
				sample.ibat_ua);
		else if (dc->state == ROSEMARY_BQ_SWITCHING &&
			 sample.vbat_uv >= ROSEMARY_BQ_TAPER_BAT_UV && mv < dc->mv)
			dev_dbg(&info->pdev->dev,
				"BQ25968 taper: vbat_uv=%d req_mv=%d next_mv=%d\n",
				sample.vbat_uv, dc->mv, mv);

		/* A request can reach the source even if TCPM times out waiting for it. */
		dc->requested_pps = true;
		ret = xiaomi_pd_direct_request(dc->auth, dc->session, mv, dc->ma);
		if (ret) {
			dev_warn(&info->pdev->dev, "BQ25968 PPS request %d mV %d mA failed: %d\n",
				 mv, dc->ma, ret);
			return ret;
		}
		dc->mv = mv;
		dc->last_request = jiffies;
	}
	return 0;

rejected_sample:
	dev_warn(&info->pdev->dev,
		 "BQ25968 sample rejected: %d vbus=%d vbat=%d ibus=%d ibat=%d tdie=%d health=%d present=%d en=%d sw=%d low=%d high=%d\n",
		 ret, sample.vbus_uv, sample.vbat_uv, sample.ibus_ua, sample.ibat_ua,
		 sample.die_temp, sample.health, sample.present, sample.enabled,
		 sample.switching, sample.bus_low, sample.bus_high);
	return ret;
}

bool rosemary_bq_owns_port(const struct mtk_charger *info)
{
	const struct rosemary_bq_direct *dc = info->rosemary_bq;

	return dc && READ_ONCE(dc->state) != ROSEMARY_BQ_IDLE;
}

static void rosemary_bq_resolve_pump(struct rosemary_bq_direct *dc)
{
	struct i2c_client *client;

	if (dc->pump)
		return;
	if (dc->pump_node) {
		client = of_find_i2c_device_by_node(dc->pump_node);
		if (client) {
			if (i2c_get_clientdata(client)) {
				dc->pump = client;
				dc->ops = &bq25968_pump_ops;
				return;
			}
			put_device(&client->dev);
		}
	}
	if (dc->ln_node) {
		client = of_find_i2c_device_by_node(dc->ln_node);
		if (client) {
			if (i2c_get_clientdata(client)) {
				dc->pump = client;
				dc->ops = &ln8000_pump_ops;
				return;
			}
			put_device(&client->dev);
		}
	}
}

unsigned int rosemary_bq_run(struct mtk_charger *info, bool allowed)
{
	struct rosemary_bq_direct *dc = info->rosemary_bq;
	u32 session;
	int ma, ret;

	if (!dc)
		return 0;
	if (dc->shutdown)
		return rosemary_bq_owns_port(info) ? ROSEMARY_BQ_RETRY_MS : 0;
	if (dc->state == ROSEMARY_BQ_STOPPING)
		return rosemary_bq_stop(info) ? ROSEMARY_BQ_RETRY_MS : 0;
	if (!allowed && dc->state == ROSEMARY_BQ_IDLE)
		return 0;

	ma = allowed ? rosemary_bq_allowed_ma(info) : -EAGAIN;
	if (dc->state == ROSEMARY_BQ_IDLE) {
		if (ma < 0)
			return 0;
		rosemary_bq_resolve_pump(dc);
		if (!dc->auth)
			dc->auth = of_find_device_by_node(dc->auth_node);
		if (!dc->pump || !dc->ops || !dc->auth)
			return 0;
		session = xiaomi_pd_direct_session(dc->auth);
		if (!session || session == dc->session)
			return 0;
		ret = rosemary_bq_prepare(info, session, ma);
		if (ret) {
			if (dc->state == ROSEMARY_BQ_IDLE)
				return 0;
			goto stop;
		}
	}

	ret = -ECANCELED;
	if (ma < dc->ma || time_after_eq(jiffies, dc->deadline) ||
	    xiaomi_pd_direct_session(dc->auth) != dc->session)
		goto stop;
	if (time_before(jiffies, dc->sample_after))
		return ROSEMARY_BQ_POLL_MS;
	ret = rosemary_bq_update(info);
	if (ret)
		goto stop;
	dc->sample_after = jiffies + msecs_to_jiffies(ROSEMARY_BQ_POLL_MS);
	return ROSEMARY_BQ_POLL_MS;
stop:
	dev_info(&info->pdev->dev, "BQ25968 leaving direct charge: %d\n", ret);
	return rosemary_bq_stop(info) ? ROSEMARY_BQ_RETRY_MS : 0;
}

static void rosemary_bq_put(void *data)
{
	struct rosemary_bq_direct *dc = data;

	if (dc->pump)
		put_device(&dc->pump->dev);
	if (dc->auth)
		put_device(&dc->auth->dev);
	of_node_put(dc->pump_node);
	of_node_put(dc->ln_node);
	of_node_put(dc->auth_node);
}

void rosemary_bq_init(struct mtk_charger *info)
{
	struct device *dev = &info->pdev->dev;
	struct device_node *pump_node, *ln_node;
	struct rosemary_bq_direct *dc;

	pump_node = of_parse_phandle(dev->of_node, "mediatek,rosemary-bq25968", 0);
	ln_node = of_parse_phandle(dev->of_node, "mediatek,rosemary-ln8000", 0);
	if (!pump_node && !ln_node)
		return;
	dc = devm_kzalloc(dev, sizeof(*dc), GFP_KERNEL);
	if (!dc) {
		of_node_put(pump_node);
		of_node_put(ln_node);
		return;
	}
	dc->pump_node = pump_node;
	dc->ln_node = ln_node;
	dc->auth_node = of_parse_phandle(dev->of_node, "mediatek,rosemary-pd-auth", 0);
	if (!dc->auth_node) {
		rosemary_bq_put(dc);
		return;
	}
	if (!devm_add_action_or_reset(dev, rosemary_bq_put, dc))
		info->rosemary_bq = dc;
}

void rosemary_bq_shutdown(struct mtk_charger *info)
{
	int ret = 0;

	mutex_lock(&info->charger_lock);
	if (info->rosemary_bq) {
		info->rosemary_bq->shutdown = true;
		if (rosemary_bq_owns_port(info))
			ret = rosemary_bq_stop(info);
		if (ret == -EAGAIN && info->rosemary_bq->prepared) {
			msleep(ROSEMARY_BQ_QUIET_MS + 100);
			ret = rosemary_bq_stop(info);
		}
		if (ret)
			dev_warn(&info->pdev->dev, "BQ25968 standby or fixed PD unconfirmed\n");
	}
	mutex_unlock(&info->charger_lock);
}
