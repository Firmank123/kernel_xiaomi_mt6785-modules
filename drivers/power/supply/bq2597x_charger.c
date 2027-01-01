// SPDX-License-Identifier: GPL-2.0-only
/*
 * Texas Instruments BQ2597x switched-capacitor charger
 * Copyright (C) 2017 Texas Instruments
 * Copyright (C) 2021 XiaoMi, Inc.
 */

#include <linux/bits.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/math.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regmap.h>

#include "mtk_cp_direct_charge.h"

#define BQ2597X_BAT_OVP			0x00
#define BQ2597X_BAT_OCP			0x02
#define BQ2597X_AC_PROT			0x05
#define BQ2597X_AC_OVP_STAT		BIT(7)
#define BQ2597X_AC_OVP_MASK		BIT(5)
#define BQ2597X_BUS_OVP			0x06
#define BQ2597X_BUS_OCP			0x08
#define BQ2597X_UCP_RISE_MASK		BIT(5)
#define BQ2597X_PROT_DISABLE		BIT(7)
#define BQ2597X_CONV_STAT		0x0a
#define BQ2597X_TSHUT			BIT(6)
#define BQ25968_VBUS_LOW		BIT(5)
#define BQ25968_VBUS_HIGH		BIT(4)
#define BQ2597X_SWITCHING		BIT(2)
#define BQ25968_CONV_FAULT_FLAGS	(BIT(7) | BIT(3) | BIT(1) | BIT(0))
#define BQ2597X_CTRL1			0x0b
#define BQ2597X_FSW			GENMASK(6, 4)
#define BQ25968_WDT_TIMEOUT_FLAG	BIT(3)
#define BQ2597X_WDT_DISABLE		BIT(2)
#define BQ25968_WDT_PERIOD		GENMASK(1, 0)
#define BQ25968_WDT_5S			BIT(1)
#define BQ2597X_CTRL2			0x0c
#define BQ2597X_CHG_EN			BIT(7)
#define BQ2597X_MODE			GENMASK(6, 5)
#define BQ2597X_TSBUS_DISABLE		BIT(2)
#define BQ2597X_TSBAT_DISABLE		BIT(1)
#define BQ2597X_TDIE_DISABLE		BIT(0)
#define BQ2597X_INT_STAT			0x0d
#define BQ2597X_ADAPTER_PRESENT		BIT(2)
#define BQ2597X_INT_MASK			0x0f
#define BQ2597X_FAULT_STAT		0x10
#define BQ2597X_OVP_FAULTS		(BIT(7) | BIT(5))
#define BQ2597X_OCP_FAULTS		(BIT(6) | BIT(4))
#define BQ2597X_THERM_FAULTS		GENMASK(2, 0)
#define BQ2597X_FAULT_FLAG		0x11
#define BQ2597X_FAULT_MASK		0x12
#define BQ2597X_PART_INFO		0x13
#define BQ25970_ID			0x10
#define BQ25968_ID			0x16
#define SC8551_ID			0x00
#define BQ2597X_ADC_CTRL			0x14
#define BQ2597X_ADC_EN			BIT(7)
#define BQ2597X_ADC_ONESHOT		BIT(6)
#define BQ2597X_ADC_AVG			BIT(5)
#define BQ2597X_IBUS_ADC_DISABLE		BIT(0)
#define BQ2597X_ADC_DISABLE		0x15
#define BQ2597X_VBUS_ADC_DISABLE		BIT(7)
#define BQ25968_VBAT_ADC_DISABLE	BIT(4)
#define BQ25968_IBAT_ADC_DISABLE	BIT(3)
#define BQ2597X_TDIE_ADC_DISABLE		BIT(0)
#define BQ2597X_IBUS_ADC			0x16
#define BQ2597X_VBUS_ADC			0x18
#define BQ25968_VBAT_ADC			0x1e
#define BQ25968_IBAT_ADC			0x20
#define BQ2597X_TDIE_ADC			0x26
#define BQ2597X_PROT_CTRL		0x2b
#define BQ2597X_SS_TIMEOUT		GENMASK(7, 5)
#define BQ2597X_SS_TIMEOUT_1500MS	(6 << 5)
#define BQ2597X_VOUT_OVP_DISABLE		BIT(3)
#define BQ2597X_UCP_RISE_500MA		BIT(2)
#define BQ2597X_RSENSE_5MOHM		BIT(1)
#define SC8551_MODE_CTRL		0x31
#define SC8551_BYPASS			BIT(0)
#define SC8551_ADC_CTRL			0x34
#define SC8551_ADC_OPTIMIZE		BIT(0)

/*
 * 4.19 set_bq2597x_load_flag(): true once this driver has probed a supported
 * direct-charge pump successfully, so the charge-pump policy can tell which
 * pump is fitted instead of trusting devicetree nodes that exist on every unit.
 */
bool bq2597x_probed;
EXPORT_SYMBOL_GPL(bq2597x_probed);

struct bq2597x {
	struct regmap *regmap;
	const char *model;
	u8 id;
#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
	struct mutex direct_lock;
	struct cp_reading sample;
	unsigned long quiet_until;
	bool owned;
	bool sample_valid;
	bool watchdog_attempted;
	bool watchdog_timeout;
	bool quiet;
#endif
};

struct bq2597x_limit {
	const char *property;
	u8 reg;
	u8 mask;
	u16 base;
	u16 step;
};

static const struct bq2597x_limit bq2597x_limits[] = {
	{ "ti,bq2597x,bat-ovp-threshold", BQ2597X_BAT_OVP, 0x3f, 3475, 25 },
	{ "ti,bq2597x,bat-ocp-threshold", BQ2597X_BAT_OCP, 0x7f, 2000, 100 },
	{ "ti,bq2597x,bus-ovp-threshold", BQ2597X_BUS_OVP, 0x7f, 5950, 50 },
	{ "ti,bq2597x,bus-ocp-threshold", BQ2597X_BUS_OCP, 0x0f, 1000, 250 },
};

static int bq2597x_init_limits(struct device *dev, struct bq2597x *bq)
{
	const struct bq2597x_limit *limit;
	const char *ac_property;
	unsigned int base, mask;
	u32 threshold;
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(bq2597x_limits); i++) {
		limit = &bq2597x_limits[i];
		ret = device_property_read_u32(dev, limit->property, &threshold);
		if (ret)
			return dev_err_probe(dev, ret, "missing %s\n", limit->property);

		base = limit->base;
		if (bq->id == SC8551_ID) {
			if (limit->reg == BQ2597X_BAT_OVP)
				base = 3500;
			else if (limit->reg == BQ2597X_BUS_OVP)
				base = 6000;
		}
		if (threshold < base || threshold > base + limit->mask * limit->step)
			return dev_err_probe(dev, -EINVAL, "invalid %s: %u\n",
					     limit->property, threshold);

		mask = limit->mask;
		if (limit->reg != BQ2597X_BUS_OVP)
			mask |= BQ2597X_PROT_DISABLE;
		ret = regmap_update_bits(bq->regmap, limit->reg, mask,
					 (threshold - base) / limit->step);
		if (ret)
			return ret;
	}

	ac_property = bq->id == SC8551_ID ? "sc8551,ac-ovp-threshold" :
					   "ti,bq2597x,ac-ovp-threshold";
	ret = device_property_read_u32(dev, ac_property, &threshold);
	if (ret)
		return dev_err_probe(dev, ret, "missing %s\n", ac_property);
	if (threshold < 11 || threshold > 17)
		return dev_err_probe(dev, -EINVAL, "invalid %s: %u\n",
			     ac_property, threshold);

	return regmap_update_bits(bq->regmap, BQ2597X_AC_PROT,
				  BQ2597X_AC_OVP_MASK | GENMASK(2, 0),
				  BQ2597X_AC_OVP_MASK | (threshold - 11));
}

static int bq2597x_init(struct device *dev, struct bq2597x *bq)
{
	struct regmap *regmap = bq->regmap;
	unsigned int therm = 0;
	u32 rsense;
	int ret;

	ret = device_property_read_u32(dev, "ti,bq2597x,sense-resistor-mohm", &rsense);
	if (ret)
		return dev_err_probe(dev, ret, "missing sense resistor value\n");
	if (rsense != 2 && rsense != 5)
		return dev_err_probe(dev, -EINVAL, "invalid sense resistor: %u mOhm\n", rsense);

	if (bq->id == SC8551_ID) {
		ret = regmap_update_bits(regmap, SC8551_MODE_CTRL, SC8551_BYPASS, 0);
		if (ret)
			return ret;
		ret = regmap_update_bits(regmap, SC8551_ADC_CTRL,
					 SC8551_ADC_OPTIMIZE, SC8551_ADC_OPTIMIZE);
		if (ret)
			return ret;
	}

	ret = bq2597x_init_limits(dev, bq);
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, BQ2597X_CTRL1, BQ2597X_FSW | BQ2597X_WDT_DISABLE,
				 ((bq->id == SC8551_ID ? 7 : 5) << 4) | BQ2597X_WDT_DISABLE);
	if (ret)
		return ret;

	if (device_property_read_bool(dev, "ti,bq2597x,bus-therm-disable"))
		therm |= BQ2597X_TSBUS_DISABLE;
	if (device_property_read_bool(dev, "ti,bq2597x,bat-therm-disable"))
		therm |= BQ2597X_TSBAT_DISABLE;
	ret = regmap_update_bits(regmap, BQ2597X_CTRL2, BQ2597X_TSBUS_DISABLE |
				 BQ2597X_TSBAT_DISABLE | BQ2597X_TDIE_DISABLE, therm);
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, BQ2597X_PROT_CTRL, BQ2597X_RSENSE_5MOHM |
				 BQ2597X_SS_TIMEOUT | BQ2597X_VOUT_OVP_DISABLE |
				 BQ2597X_UCP_RISE_500MA, BQ2597X_SS_TIMEOUT_1500MS |
				 (rsense == 5 ? BQ2597X_RSENSE_5MOHM : 0));
	if (ret)
		return ret;

	ret = regmap_write(regmap, BQ2597X_INT_MASK, 0xff);
	if (ret)
		return ret;
	ret = regmap_write(regmap, BQ2597X_FAULT_MASK, 0xff);
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, BQ2597X_BUS_OCP,
				 BQ2597X_UCP_RISE_MASK, BQ2597X_UCP_RISE_MASK);
	if (ret)
		return ret;

	ret = regmap_write(regmap, BQ2597X_ADC_DISABLE,
			   0xff & ~(BQ2597X_VBUS_ADC_DISABLE | BQ2597X_TDIE_ADC_DISABLE));
	if (ret)
		return ret;
	return regmap_update_bits(regmap, BQ2597X_ADC_CTRL, BQ2597X_ADC_EN |
				  BQ2597X_ADC_ONESHOT | BQ2597X_ADC_AVG |
				  BQ2597X_IBUS_ADC_DISABLE, BQ2597X_ADC_EN | BQ2597X_ADC_AVG);
}

static int bq2597x_fault_health(unsigned int ac, unsigned int conv, unsigned int faults)
{
	if ((conv & BQ2597X_TSHUT) || (faults & BQ2597X_THERM_FAULTS))
		return POWER_SUPPLY_HEALTH_OVERHEAT;
	if ((ac & BQ2597X_AC_OVP_STAT) || (faults & BQ2597X_OVP_FAULTS))
		return POWER_SUPPLY_HEALTH_OVERVOLTAGE;
	if (faults & BQ2597X_OCP_FAULTS)
		return POWER_SUPPLY_HEALTH_OVERCURRENT;
	return POWER_SUPPLY_HEALTH_GOOD;
}

static int bq2597x_health(struct regmap *regmap, int *health)
{
	unsigned int ac, conv, faults;
	int ret;

	ret = regmap_read(regmap, BQ2597X_AC_PROT, &ac);
	if (ret)
		return ret;
	ret = regmap_read(regmap, BQ2597X_CONV_STAT, &conv);
	if (ret)
		return ret;
	ret = regmap_read(regmap, BQ2597X_FAULT_STAT, &faults);
	if (ret)
		return ret;

	*health = bq2597x_fault_health(ac, conv, faults);
	return 0;
}

static int bq2597x_read_adc(struct bq2597x *bq, unsigned int reg, int *val)
{
	u8 data[2];
	int raw, ret;

	ret = regmap_bulk_read(bq->regmap, reg, data, sizeof(data));
	if (ret)
		return ret;

	if (bq->id == SC8551_ID) {
		if (reg == BQ2597X_TDIE_ADC) {
			raw = ((data[0] & BIT(0)) << 8) | data[1];
			*val = raw * 5;
		} else {
			raw = ((data[0] & GENMASK(3, 0)) << 8) | data[1];
			*val = reg == BQ2597X_IBUS_ADC ? raw * 15625 / 10 : raw * 3750;
		}
		return 0;
	}

	raw = (s16)((data[0] << 8) | data[1]);
	*val = raw * 1000;
	if (reg == BQ2597X_TDIE_ADC)
		*val = raw * 5 + (bq->id == BQ25968_ID ? 50 : 0);
	return 0;
}

static int bq2597x_read_property(struct power_supply *psy, enum power_supply_property prop,
				union power_supply_propval *val)
{
	struct bq2597x *bq = power_supply_get_drvdata(psy);
	unsigned int status;
	int ret;

	switch (prop) {
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = bq->model;
		return 0;
	case POWER_SUPPLY_PROP_SCOPE:
		val->intval = POWER_SUPPLY_SCOPE_DEVICE;
		return 0;
	case POWER_SUPPLY_PROP_STATUS:
		ret = regmap_read(bq->regmap, BQ2597X_CONV_STAT, &status);
		if (!ret)
			val->intval = status & BQ2597X_SWITCHING ? POWER_SUPPLY_STATUS_CHARGING :
								 POWER_SUPPLY_STATUS_NOT_CHARGING;
		return ret;
	case POWER_SUPPLY_PROP_ONLINE:
		ret = regmap_read(bq->regmap, BQ2597X_INT_STAT, &status);
		if (!ret)
			val->intval = !!(status & BQ2597X_ADAPTER_PRESENT);
		return ret;
	case POWER_SUPPLY_PROP_HEALTH:
		return bq2597x_health(bq->regmap, &val->intval);
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		return bq2597x_read_adc(bq, BQ2597X_VBUS_ADC, &val->intval);
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		return bq2597x_read_adc(bq, BQ2597X_IBUS_ADC, &val->intval);
	case POWER_SUPPLY_PROP_TEMP:
		return bq2597x_read_adc(bq, BQ2597X_TDIE_ADC, &val->intval);
	default:
		return -EINVAL;
	}
}

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
static int bq25968_cached_property(struct bq2597x *bq, enum power_supply_property prop,
				   union power_supply_propval *val)
{
	const struct cp_reading *s = &bq->sample;

	if (!bq->sample_valid)
		return -EAGAIN;
	switch (prop) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = s->switching ? POWER_SUPPLY_STATUS_CHARGING :
					    POWER_SUPPLY_STATUS_NOT_CHARGING;
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = s->present;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = s->health;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = s->vbus_uv;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = s->ibus_ua;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = s->die_temp;
		break;
	default:
		return -EINVAL;
	}
	return 0;
}
#endif

static int bq2597x_get_property(struct power_supply *psy, enum power_supply_property prop,
				union power_supply_propval *val)
{
#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
	struct bq2597x *bq = power_supply_get_drvdata(psy);
	int ret;

	mutex_lock(&bq->direct_lock);
	/* Every completed I2C transaction reloads the BQ25968 watchdog. */
	if (bq->owned && prop != POWER_SUPPLY_PROP_MODEL_NAME && prop != POWER_SUPPLY_PROP_SCOPE)
		ret = bq25968_cached_property(bq, prop, val);
	else
		ret = bq2597x_read_property(psy, prop, val);
	mutex_unlock(&bq->direct_lock);
	return ret;
#else
	return bq2597x_read_property(psy, prop, val);
#endif
}

static enum power_supply_property bq2597x_properties[] = {
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_SCOPE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
};

static const struct power_supply_desc bq2597x_psy_desc = {
	.name = "bq2597x-standalone",
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.properties = bq2597x_properties,
	.num_properties = ARRAY_SIZE(bq2597x_properties),
	.get_property = bq2597x_get_property,
};

static const struct regmap_config bq2597x_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = SC8551_ADC_CTRL,
#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
	/* direct_lock serializes I2C; regmap debugfs must not reload the watchdog. */
	.disable_locking = true,
	.can_sleep = true,
#endif
};

static int bq2597x_standby(struct bq2597x *bq)
{
	unsigned int ctrl;
	int attempt, ret;

	for (attempt = 0; attempt < 3; attempt++) {
		ret = regmap_clear_bits(bq->regmap, BQ2597X_CTRL2, BQ2597X_CHG_EN);
		if (ret)
			continue;
		ret = regmap_read(bq->regmap, BQ2597X_CTRL2, &ctrl);
		if (!ret && !(ctrl & BQ2597X_CHG_EN))
			return 0;
	}
	return ret ?: -EIO;
}

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
static struct i2c_driver bq2597x_driver;

static struct bq2597x *bq25968_direct_lock(struct i2c_client *client)
{
	struct bq2597x *bq;

	device_lock(&client->dev);
	bq = i2c_get_clientdata(client);
	if (client->dev.driver != &bq2597x_driver.driver || !bq || bq->id != BQ25968_ID) {
		device_unlock(&client->dev);
		return NULL;
	}
	mutex_lock(&bq->direct_lock);
	return bq;
}

static void bq25968_direct_unlock(struct i2c_client *client, struct bq2597x *bq)
{
	mutex_unlock(&bq->direct_lock);
	device_unlock(&client->dev);
}

/*
 * The BQ25968 has no VFLOAT/IIN regulation loop: its output follows the
 * 2:1 ratio and the adapter PPS contract. Map the policy setters onto the
 * protection thresholds, keeping the 4.19 margins:
 *   BAT_OVP = VFLOAT + 65 mV (4.525 V at the 4.46 V FFC CV)
 *   BUS_OCP = IIN + 750 mA (3.75 A at the 2.98 A input target)
 */
#define BQ25968_VFLOAT_MARGIN_MV	65
#define BQ25968_IIN_MARGIN_MA		750

int bq25968_set_vfloat(struct i2c_client *client, int uv)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	unsigned int mv, ovp_code, ovp_read;
	int ret;

	if (!bq)
		return -ENODEV;
	if (!bq->owned || bq->quiet) {
		ret = -EBUSY;
		goto out;
	}
	mv = clamp((uv / 1000) + BQ25968_VFLOAT_MARGIN_MV, 3475, 5050);
	/* Round up so the threshold is never below the requested margin. */
	ovp_code = DIV_ROUND_UP(mv - 3475, 25);
	/* Threshold is bits 5:0; bit 7 keeps BAT_OVP enabled. */
	ret = regmap_update_bits(bq->regmap, BQ2597X_BAT_OVP, 0x3f, ovp_code);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_BAT_OVP, &ovp_read);
	if (!ret && (ovp_read & 0x3f) != ovp_code)
		ret = -EIO;
out:
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_set_vfloat);

int bq25968_set_iin(struct i2c_client *client, int ua)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	unsigned int ma, ocp_code, ocp_read;
	int ret;

	if (!bq)
		return -ENODEV;
	if (!bq->owned || bq->quiet) {
		ret = -EBUSY;
		goto out;
	}
	ma = clamp((ua / 1000) + BQ25968_IIN_MARGIN_MA, 1000, 4750);
	ocp_code = DIV_ROUND_UP(ma - 1000, 250);
	ret = regmap_update_bits(bq->regmap, BQ2597X_BUS_OCP, 0x0f, ocp_code);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_BUS_OCP, &ocp_read);
	if (!ret && (ocp_read & 0x0f) != ocp_code)
		ret = -EIO;
out:
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_set_iin);

int bq25968_direct_prepare(struct i2c_client *client)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	/* BAT_OCP starts at 2 A in 100 mA steps. */
	const unsigned int ocp_code = (CP_BQ_MAX_BAT_UA - 2000000) / 100000;
	unsigned int ocp, faults;
	int ret = -EBUSY;

	if (!bq)
		return -ENODEV;
	if (bq->owned)
		goto out;

	ret = bq2597x_standby(bq);
	if (ret)
		goto out;
	ret = bq2597x_init(&client->dev, bq);
	if (ret)
		goto out;
	ret = regmap_update_bits(bq->regmap, BQ2597X_BAT_OCP, 0xff, ocp_code);
	if (ret)
		goto out;
	ret = regmap_read(bq->regmap, BQ2597X_BAT_OCP, &ocp);
	if (ret || ocp != ocp_code) {
		ret = ret ?: -EIO;
		goto out;
	}
	ret = regmap_clear_bits(bq->regmap, BQ2597X_ADC_DISABLE,
				BQ25968_VBAT_ADC_DISABLE | BQ25968_IBAT_ADC_DISABLE);
	if (ret)
		goto out;

	/* The fault latch can survive detach, so drain it before this attempt. */
	ret = regmap_read(bq->regmap, BQ2597X_FAULT_FLAG, &faults);
	if (ret) {
		dev_warn(&client->dev, "BQ25968 could not clear fault flags before PPS: %d\n", ret);
		goto out;
	}
	bq->sample_valid = false;
	bq->owned = true;
out:
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_direct_prepare);

int bq25968_direct_sample(struct i2c_client *client, struct cp_reading *sample)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	unsigned int ctrl, conv, status, ac, faults;
	int ret = -EAGAIN;

	if (!bq)
		return -ENODEV;
	if (!bq->owned || bq->quiet)
		goto out;

	bq->sample_valid = false;
	ret = regmap_read(bq->regmap, BQ2597X_CTRL2, &ctrl);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_CONV_STAT, &conv);
	if (ret)
		goto out;
	if (conv & BQ25968_CONV_FAULT_FLAGS) {
		dev_warn(&client->dev, "BQ25968 converter fault status: 0x%02x\n", conv);
		ret = -EIO;
		goto out;
	}
	ret = regmap_read(bq->regmap, BQ2597X_INT_STAT, &status);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_AC_PROT, &ac);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_FAULT_STAT, &faults);
	if (!ret)
		ret = bq2597x_read_adc(bq, BQ2597X_VBUS_ADC, &sample->vbus_uv);
	if (!ret)
		ret = bq2597x_read_adc(bq, BQ25968_VBAT_ADC, &sample->vbat_uv);
	if (!ret)
		ret = bq2597x_read_adc(bq, BQ2597X_IBUS_ADC, &sample->ibus_ua);
	if (!ret)
		ret = bq2597x_read_adc(bq, BQ25968_IBAT_ADC, &sample->ibat_ua);
	if (!ret)
		ret = bq2597x_read_adc(bq, BQ2597X_TDIE_ADC, &sample->die_temp);
	if (ret)
		goto out;

	sample->present = status & BQ2597X_ADAPTER_PRESENT;
	sample->health = bq2597x_fault_health(ac, conv, faults);
	sample->enabled = ctrl & BQ2597X_CHG_EN;
	sample->switching = conv & BQ2597X_SWITCHING;
	sample->bus_low = conv & BQ25968_VBUS_LOW;
	sample->bus_high = conv & BQ25968_VBUS_HIGH;
	bq->sample = *sample;
	bq->sample_valid = true;
out:
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_direct_sample);

int bq25968_direct_start(struct i2c_client *client)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	unsigned int ctrl, mask = BQ2597X_WDT_DISABLE | BQ25968_WDT_PERIOD;
	int ret = -EBUSY;

	if (!bq)
		return -ENODEV;
	if (!bq->owned || bq->watchdog_attempted || bq->quiet)
		goto out;

	/* A failed I2C operation can still have armed the watchdog. */
	bq->watchdog_attempted = true;
	ret = regmap_update_bits(bq->regmap, BQ2597X_CTRL1, mask, BQ25968_WDT_5S);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_CTRL1, &ctrl);
	if (ret)
		goto out;
	if (ctrl & BQ25968_WDT_TIMEOUT_FLAG) {
		bq->watchdog_timeout = true;
		ret = -ETIMEDOUT;
		goto out;
	}
	if ((ctrl & mask) != BQ25968_WDT_5S) {
		ret = -EIO;
		goto out;
	}
	ret = regmap_set_bits(bq->regmap, BQ2597X_CTRL2, BQ2597X_CHG_EN);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_CTRL2, &ctrl);
	if (!ret && !(ctrl & BQ2597X_CHG_EN))
		ret = -EIO;
out:
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_direct_start);

static int bq25968_standby_locked(struct bq2597x *bq, struct device *dev)
{
	unsigned int conv, ctrl, faults;
	int ret;

	if (bq->quiet && time_before(jiffies, bq->quiet_until))
		return -EAGAIN;

	ret = bq2597x_standby(bq);
	if (!ret)
		ret = regmap_read(bq->regmap, BQ2597X_CONV_STAT, &conv);
	if (!ret && (conv & BQ25968_CONV_FAULT_FLAGS))
		dev_warn(dev, "BQ25968 converter fault status during stop: 0x%02x\n", conv);
	if (ret || (conv & BQ2597X_SWITCHING)) {
		bq->sample_valid = false;
		bq->quiet = true;
		bq->quiet_until = jiffies + msecs_to_jiffies(CP_BQ_QUIET_MS);
		return -EAGAIN;
	}

	ret = regmap_read(bq->regmap, BQ2597X_CTRL1, &ctrl);
	if (!ret && bq->watchdog_attempted && (ctrl & BQ25968_WDT_TIMEOUT_FLAG))
		bq->watchdog_timeout = true;
	if (bq->watchdog_timeout)
		dev_warn(dev, "BQ25968 watchdog timeout reported%s\n",
			 bq->quiet ? " after standby retry" : "");
	if (!ret && !(ctrl & BQ2597X_WDT_DISABLE))
		ret = regmap_write(bq->regmap, BQ2597X_CTRL1,
				   (ctrl & ~BQ25968_WDT_TIMEOUT_FLAG) |
				   BQ2597X_WDT_DISABLE);
	if (!ret && bq->watchdog_timeout)
		ret = regmap_set_bits(bq->regmap, BQ2597X_ADC_CTRL, BQ2597X_ADC_EN);

	/* Telemetry recovery must not block handoff after confirmed standby. */
	if (ret)
		dev_warn(dev, "BQ25968 standby telemetry recovery failed: %d\n", ret);
	ret = regmap_read(bq->regmap, BQ2597X_FAULT_FLAG, &faults);
	if (ret)
		dev_warn(dev, "BQ25968 session fault read failed: %d\n", ret);
	else if (faults)
		dev_warn(dev, "BQ25968 session fault flags: 0x%02x\n", faults);
	bq->watchdog_attempted = false;
	bq->watchdog_timeout = false;
	bq->quiet = false;
	bq->owned = false;
	return 0;
}

int bq25968_direct_stop(struct i2c_client *client)
{
	struct bq2597x *bq = bq25968_direct_lock(client);
	int ret = 0;

	if (!bq)
		return -ENODEV;
	if (bq->owned)
		ret = bq25968_standby_locked(bq, &client->dev);
	bq25968_direct_unlock(client, bq);
	return ret;
}
EXPORT_SYMBOL_GPL(bq25968_direct_stop);
#endif

static int bq2597x_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct power_supply_config cfg = {};
	struct power_supply *psy;
	unsigned int id, ctrl;
	struct bq2597x *bq;
	int ret;

	bq = devm_kzalloc(dev, sizeof(*bq), GFP_KERNEL);
	if (!bq)
		return -ENOMEM;

	bq->regmap = devm_regmap_init_i2c(client, &bq2597x_regmap_config);
	if (IS_ERR(bq->regmap))
		return PTR_ERR(bq->regmap);
	ret = regmap_read(bq->regmap, BQ2597X_PART_INFO, &id);
	if (ret)
		return ret == -ENXIO ? -ENODEV : ret;
	switch (id) {
	case BQ25970_ID:
		bq->model = "BQ25970";
		break;
	case BQ25968_ID:
		bq->model = "BQ25968";
		break;
	case SC8551_ID:
		bq->model = "SC8551";
		break;
	default:
		return -ENODEV;
	}
	bq->id = id;
#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
	mutex_init(&bq->direct_lock);
#endif

	ret = regmap_read(bq->regmap, BQ2597X_CTRL2, &ctrl);
	if (ret)
		return ret;
	if (ctrl & BQ2597X_MODE)
		return dev_err_probe(dev, -EINVAL, "charge pump is not strapped standalone\n");

	ret = bq2597x_standby(bq);
	if (ret)
		return dev_err_probe(dev, ret, "failed to stop charge pump\n");
	ret = bq2597x_init(dev, bq);
	if (ret)
		return dev_err_probe(dev, ret, "failed to configure charge pump\n");

	i2c_set_clientdata(client, bq);
	cfg.drv_data = bq;
	cfg.fwnode = of_fwnode_handle(dev->of_node);
	psy = devm_power_supply_register(dev, &bq2597x_psy_desc, &cfg);
	if (IS_ERR(psy))
		return PTR_ERR(psy);

	if (bq->id == BQ25968_ID)
		WRITE_ONCE(bq2597x_probed, true);
	return 0;
}

static void bq2597x_stop(struct i2c_client *client)
{
	struct bq2597x *bq = i2c_get_clientdata(client);
	int ret;

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
	mutex_lock(&bq->direct_lock);
	ret = bq->owned ? bq25968_standby_locked(bq, &client->dev) : bq2597x_standby(bq);
	mutex_unlock(&bq->direct_lock);
#else
	ret = bq2597x_standby(bq);
#endif
	if (ret)
		dev_err(&client->dev, "failed to stop charge pump: %d\n", ret);
}

static const struct of_device_id bq2597x_of_match[] = {
	{ .compatible = "ti,bq2597x-standalone" },
	{ }
};
MODULE_DEVICE_TABLE(of, bq2597x_of_match);

static const struct i2c_device_id bq2597x_i2c_id[] = {
	{ "bq2597x-standalone" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, bq2597x_i2c_id);

static struct i2c_driver bq2597x_driver = {
	.driver = {
		.name = "bq2597x-charger",
		.of_match_table = bq2597x_of_match,
	},
	.probe = bq2597x_probe,
	.remove = bq2597x_stop,
	.shutdown = bq2597x_stop,
	.id_table = bq2597x_i2c_id,
};
module_i2c_driver(bq2597x_driver);

MODULE_DESCRIPTION("TI BQ25970, BQ25968 and Southchip SC8551 charge pumps");
MODULE_LICENSE("GPL");
