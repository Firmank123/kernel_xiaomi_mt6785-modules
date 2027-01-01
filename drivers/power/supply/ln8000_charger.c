// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Lion Semiconductor LN8000 switched-capacitor charger
 * Copyright (C) 2021 Lion Semiconductor Inc.
 * Copyright (C) 2021 XiaoMi, Inc.
 */

#include <linux/bitfield.h>
#include <linux/i2c.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regmap.h>

#include "mtk_cp_direct_charge.h"

#define LN8000_DEVICE_ID		0x00
#define LN8000_ID			0x42
#define LN8000_INT_MASK			0x02
#define LN8000_SYS_STS			0x03
#define LN8000_SWITCHING		BIT(2)
#define LN8000_BYPASS			BIT(3)
#define LN8000_STANDBY			BIT(1)
#define LN8000_SHUTDOWN			BIT(0)
#define LN8000_FAULT1_STS		0x05
#define LN8000_TEMP_MAX			BIT(6)
#define LN8000_NTC_SHUTDOWN		BIT(3)
#define LN8000_WDT_EXPIRED		BIT(7)
#define LN8000_VBAT_OV			BIT(6)
#define LN8000_VAC_UNPLUG		BIT(4)
#define LN8000_VAC_OV			BIT(3)
#define LN8000_VIN_OV			BIT(1)
#define LN8000_IIN_OC			BIT(7)
#define LN8000_ADC_IIN			0x09
#define LN8000_ADC_VIN			0x0b
#define LN8000_ADC_VBAT			0x0e
#define LN8000_ADC_TDIE			0x0f
#define LN8000_IIN_CTRL			0x1b
#define LN8000_IIN_LIMIT		GENMASK(6, 0)
#define LN8000_REGULATION_CTRL		0x1c
#define LN8000_VFLOAT_LOOP_DISABLE	BIT(5)
#define LN8000_IIN_LOOP_DISABLE		BIT(4)
#define LN8000_TEMP_MAX_EN		BIT(2)
#define LN8000_TEMP_REG_EN		BIT(1)
#define LN8000_SYS_CTRL			0x1e
#define LN8000_FSW			GENMASK(7, 4)
#define LN8000_STANDBY_EN		BIT(3)
#define LN8000_REV_IIN_DET		BIT(2)
#define LN8000_EN_1TO1			BIT(0)
#define LN8000_GLITCH_CTRL		0x20
#define LN8000_VAC_OVP			GENMASK(3, 2)
#define LN8000_FAULT_CTRL		0x21
#define LN8000_PROT_DISABLE		GENMASK(6, 2)
#define LN8000_ADC_CTRL			0x23
#define LN8000_ADC_MODE			GENMASK(7, 5)
#define LN8000_ADC_HIB_DELAY		GENMASK(4, 3)
#define LN8000_ADC_SHUTDOWN		2
#define LN8000_ADC_HIB_4S		3
#define LN8000_ADC_CFG			0x24
#define LN8000_ADC_CP_CHANNELS		GENMASK(5, 1)
#define LN8000_RECOVERY_CTRL		0x25
#define LN8000_AUTO_RECOVERY		GENMASK(7, 4)
#define LN8000_NTC_MONITORS		GENMASK(1, 0)
#define LN8000_TIMER_CTRL		0x26
#define LN8000_WDT_EN			BIT(7)
#define LN8000_WDT_CFG			GENMASK(6, 5)
#define LN8000_WDT_5S			0
#define LN8000_CLEAR_LATCH		BIT(2)
#define LN8000_ADC_PAUSE		BIT(1)
#define LN8000_WDT_RESET		BIT(0)
#define LN8000_VFLOAT_CTRL		0x28

#define LN8000_VFLOAT_MIN_UV		3725000
#define LN8000_VFLOAT_MAX_UV		5000000
#define LN8000_VFLOAT_STEP_UV		5000
#define LN8000_IIN_MIN_UA		500000
#define LN8000_IIN_MAX_UA		5000000
#define LN8000_IIN_STEP_UA		50000

/*
 * 4.19 set_ln8000_load_flag(): true once this driver has probed the chip
 * successfully, so the charge-pump policy can tell which pump is fitted
 * instead of trusting devicetree nodes that exist on every unit.
 */
bool ln8000_probed;
EXPORT_SYMBOL_GPL(ln8000_probed);

struct ln8000 {
	struct regmap *regmap;
	struct mutex lock;
	bool owned;
	bool stopping;
};

enum ln8000_status_reg {
	LN8000_SYS,
	LN8000_SAFETY,
	LN8000_FAULT1,
	LN8000_FAULT2,
	LN8000_STATUS_COUNT,
};

static const unsigned int ln8000_vac_ovp_uv[] = { 6500000, 11000000, 12000000, 13000000 };

static int ln8000_standby(struct ln8000 *ln)
{
	const unsigned int standby = LN8000_STANDBY_EN | LN8000_REV_IIN_DET;
	const unsigned int mask = standby | LN8000_EN_1TO1;
	unsigned int ctrl;
	int attempt, ret;

	for (attempt = 0; attempt < 3; attempt++) {
		ret = regmap_update_bits(ln->regmap, LN8000_SYS_CTRL, mask, standby);
		if (ret)
			continue;
		ret = regmap_read(ln->regmap, LN8000_SYS_CTRL, &ctrl);
		if (!ret && (ctrl & mask) == standby)
			return 0;
	}
	return ret ?: -EIO;
}

static int ln8000_init_limits(struct device *dev, struct ln8000 *ln)
{
	u32 vfloat, iin, vac;
	int level, ret;

	ret = device_property_read_u32(dev, "lionsemi,float-voltage-microvolt", &vfloat);
	if (ret || vfloat < LN8000_VFLOAT_MIN_UV || vfloat > LN8000_VFLOAT_MAX_UV)
		return dev_err_probe(dev, ret ?: -EINVAL, "invalid float voltage\n");
	ret = device_property_read_u32(dev, "lionsemi,input-current-limit-microamp", &iin);
	if (ret || iin < LN8000_IIN_MIN_UA || iin > LN8000_IIN_MAX_UA)
		return dev_err_probe(dev, ret ?: -EINVAL, "invalid input current limit\n");
	ret = device_property_read_u32(dev, "lionsemi,input-overvoltage-microvolt", &vac);
	if (ret)
		return dev_err_probe(dev, ret, "missing input overvoltage limit\n");
	for (level = 0; level < ARRAY_SIZE(ln8000_vac_ovp_uv); level++) {
		if (vac == ln8000_vac_ovp_uv[level])
			break;
	}
	if (level == ARRAY_SIZE(ln8000_vac_ovp_uv))
		return dev_err_probe(dev, -EINVAL, "invalid input overvoltage limit: %u\n", vac);

	ret = regmap_write(ln->regmap, LN8000_VFLOAT_CTRL,
			   (vfloat - LN8000_VFLOAT_MIN_UV) / LN8000_VFLOAT_STEP_UV);
	if (ret)
		return ret;
	ret = regmap_update_bits(ln->regmap, LN8000_IIN_CTRL, LN8000_IIN_LIMIT,
				 iin / LN8000_IIN_STEP_UA);
	if (ret)
		return ret;
	return regmap_update_bits(ln->regmap, LN8000_GLITCH_CTRL, LN8000_VAC_OVP,
				  FIELD_PREP(LN8000_VAC_OVP, level));
}

static int ln8000_init(struct device *dev, struct ln8000 *ln)
{
	struct regmap *regmap = ln->regmap;
	int ret;

	ret = ln8000_standby(ln);
	if (ret)
		return ret;
	ret = ln8000_init_limits(dev, ln);
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, LN8000_SYS_CTRL, LN8000_FSW,
				 FIELD_PREP(LN8000_FSW, 9));
	if (ret)
		return ret;
	ret = regmap_clear_bits(regmap, LN8000_FAULT_CTRL, LN8000_PROT_DISABLE);
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, LN8000_REGULATION_CTRL,
				 LN8000_VFLOAT_LOOP_DISABLE | LN8000_IIN_LOOP_DISABLE |
				 LN8000_TEMP_MAX_EN | LN8000_TEMP_REG_EN,
				 LN8000_TEMP_MAX_EN | LN8000_TEMP_REG_EN);
	if (ret)
		return ret;

	/* MT6785 uses the system battery thermistor instead of the pump's NTC monitors. */
	ret = regmap_clear_bits(regmap, LN8000_RECOVERY_CTRL,
				LN8000_NTC_MONITORS | LN8000_AUTO_RECOVERY);
	if (ret)
		return ret;
	ret = regmap_write(regmap, LN8000_INT_MASK, 0xff);
	if (ret)
		return ret;
	ret = regmap_clear_bits(regmap, LN8000_TIMER_CTRL, LN8000_WDT_EN | LN8000_ADC_PAUSE);
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, LN8000_ADC_CTRL, LN8000_ADC_MODE | LN8000_ADC_HIB_DELAY,
				 FIELD_PREP(LN8000_ADC_MODE, LN8000_ADC_SHUTDOWN) |
				 FIELD_PREP(LN8000_ADC_HIB_DELAY, LN8000_ADC_HIB_4S));
	if (ret)
		return ret;
	ret = regmap_write(regmap, LN8000_ADC_CFG, LN8000_ADC_CP_CHANNELS);
	if (ret)
		return ret;
	return regmap_clear_bits(regmap, LN8000_ADC_CTRL, LN8000_ADC_MODE);
}

/* The caller holds the lock across the pause, read and resume sequence. */
static int ln8000_read_adc(struct ln8000 *ln, unsigned int reg, int *val)
{
	unsigned int timer;
	u8 data[2];
	int code, ret, resume_ret;

	ret = regmap_read(ln->regmap, LN8000_TIMER_CTRL, &timer);
	if (ret)
		return ret;
	if (timer & LN8000_ADC_PAUSE) {
		ret = regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_ADC_PAUSE);
		return ret ?: -ENODATA;
	}

	ret = regmap_set_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_ADC_PAUSE);
	if (!ret)
		ret = regmap_bulk_read(ln->regmap, reg, data, sizeof(data));
	resume_ret = regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_ADC_PAUSE);
	if (ret || resume_ret)
		return ret ?: resume_ret;

	switch (reg) {
	case LN8000_ADC_VIN:
		code = ((data[1] & 0x3f) << 4) | (data[0] >> 4);
		*val = code * 16000;
		break;
	case LN8000_ADC_VBAT:
		code = ((data[1] & 0x03) << 8) | data[0];
		*val = code * 5000;
		break;
	case LN8000_ADC_TDIE:
		code = ((data[1] & 0x0f) << 6) | (data[0] >> 2);
		*val = clamp((935 - code) * 10000 / 2300, -250, 1600);
		break;
	case LN8000_ADC_IIN:
		code = ((data[1] & 0x03) << 8) | data[0];
		*val = code * 4890;
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static int ln8000_health(const u8 *status)
{
	if (status[LN8000_SAFETY] & (LN8000_TEMP_MAX | LN8000_NTC_SHUTDOWN))
		return POWER_SUPPLY_HEALTH_OVERHEAT;
	if (status[LN8000_FAULT1] & (LN8000_VBAT_OV | LN8000_VAC_OV | LN8000_VIN_OV))
		return POWER_SUPPLY_HEALTH_OVERVOLTAGE;
	if (status[LN8000_FAULT2] & LN8000_IIN_OC)
		return POWER_SUPPLY_HEALTH_OVERCURRENT;
	if (status[LN8000_FAULT1] & LN8000_WDT_EXPIRED)
		return POWER_SUPPLY_HEALTH_WATCHDOG_TIMER_EXPIRE;
	return POWER_SUPPLY_HEALTH_GOOD;
}

static int ln8000_get_property(struct power_supply *psy, enum power_supply_property prop,
			       union power_supply_propval *val)
{
	struct ln8000 *ln = power_supply_get_drvdata(psy);
	u8 status[LN8000_STATUS_COUNT];
	unsigned int reg;
	int ret;

	switch (prop) {
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "LN8000";
		return 0;
	case POWER_SUPPLY_PROP_SCOPE:
		val->intval = POWER_SUPPLY_SCOPE_DEVICE;
		return 0;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		reg = LN8000_ADC_VIN;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		reg = LN8000_ADC_IIN;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		reg = LN8000_ADC_TDIE;
		break;
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_ONLINE:
	case POWER_SUPPLY_PROP_HEALTH:
		ret = regmap_bulk_read(ln->regmap, LN8000_SYS_STS, status, sizeof(status));
		if (ret)
			return ret;
		if (prop == POWER_SUPPLY_PROP_STATUS)
			val->intval = status[LN8000_SYS] & (LN8000_SWITCHING | LN8000_BYPASS) ?
				      POWER_SUPPLY_STATUS_CHARGING : POWER_SUPPLY_STATUS_NOT_CHARGING;
		else if (prop == POWER_SUPPLY_PROP_ONLINE)
			val->intval = !(status[LN8000_FAULT1] & LN8000_VAC_UNPLUG);
		else
			val->intval = ln8000_health(status);
		return 0;
	default:
		return -EINVAL;
	}

	mutex_lock(&ln->lock);
	ret = ln->stopping ? -ESHUTDOWN : ln8000_read_adc(ln, reg, &val->intval);
	mutex_unlock(&ln->lock);
	return ret;
}

static enum power_supply_property ln8000_properties[] = {
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_SCOPE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
};

static const struct power_supply_desc ln8000_psy_desc = {
	.name = "ln8000",
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.properties = ln8000_properties,
	.num_properties = ARRAY_SIZE(ln8000_properties),
	.get_property = ln8000_get_property,
};

static const struct regmap_config ln8000_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = LN8000_VFLOAT_CTRL,
};

static int ln8000_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct power_supply_config cfg = {};
	struct power_supply *psy;
	struct ln8000 *ln;
	unsigned int id;
	int ret;

	ln = devm_kzalloc(dev, sizeof(*ln), GFP_KERNEL);
	if (!ln)
		return -ENOMEM;

	ln->regmap = devm_regmap_init_i2c(client, &ln8000_regmap_config);
	if (IS_ERR(ln->regmap))
		return PTR_ERR(ln->regmap);
	ret = regmap_read(ln->regmap, LN8000_DEVICE_ID, &id);
	if (ret)
		return ret == -ENXIO ? -ENODEV : ret;
	if (id != LN8000_ID)
		return -ENODEV;

	ret = ln8000_init(dev, ln);
	if (ret)
		return dev_err_probe(dev, ret, "failed to configure charge pump\n");

	mutex_init(&ln->lock);
	i2c_set_clientdata(client, ln);
	cfg.drv_data = ln;
	cfg.fwnode = of_fwnode_handle(dev->of_node);
	psy = devm_power_supply_register(dev, &ln8000_psy_desc, &cfg);
	if (IS_ERR(psy))
		return PTR_ERR(psy);

	WRITE_ONCE(ln8000_probed, true);
	return 0;
}

static void ln8000_stop(struct i2c_client *client)
{
	struct ln8000 *ln = i2c_get_clientdata(client);
	int ret;

	mutex_lock(&ln->lock);
	ln->stopping = true;
	ln->owned = false;
	regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_WDT_EN);
	ret = ln8000_standby(ln);
	mutex_unlock(&ln->lock);
	if (ret)
		dev_err(&client->dev, "failed to enter standby: %d\n", ret);
}

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
static struct i2c_driver ln8000_driver;

static struct ln8000 *ln8000_direct_lock(struct i2c_client *client)
{
	struct ln8000 *ln;

	if (!client)
		return NULL;
	device_lock(&client->dev);
	ln = i2c_get_clientdata(client);
	if (client->dev.driver != &ln8000_driver.driver || !ln || ln->stopping) {
		device_unlock(&client->dev);
		return NULL;
	}
	mutex_lock(&ln->lock);
	return ln;
}

static void ln8000_direct_unlock(struct i2c_client *client, struct ln8000 *ln)
{
	mutex_unlock(&ln->lock);
	device_unlock(&client->dev);
}

int ln8000_set_vfloat(struct i2c_client *client, int uv)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	unsigned int code, read;
	int ret = -EBUSY;

	if (!ln)
		return -ENODEV;
	if (!ln->owned)
		goto out;
	uv = clamp(uv, LN8000_VFLOAT_MIN_UV, LN8000_VFLOAT_MAX_UV);
	code = (uv - LN8000_VFLOAT_MIN_UV) / LN8000_VFLOAT_STEP_UV;
	ret = regmap_write(ln->regmap, LN8000_VFLOAT_CTRL, code);
	if (!ret)
		ret = regmap_read(ln->regmap, LN8000_VFLOAT_CTRL, &read);
	if (!ret && read != code)
		ret = -EIO;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_set_vfloat);

int ln8000_set_iin(struct i2c_client *client, int ua)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	unsigned int code, read;
	int ret = -EBUSY;

	if (!ln)
		return -ENODEV;
	if (!ln->owned)
		goto out;
	ua = clamp(ua, LN8000_IIN_MIN_UA, LN8000_IIN_MAX_UA);
	code = ua / LN8000_IIN_STEP_UA;
	ret = regmap_update_bits(ln->regmap, LN8000_IIN_CTRL, LN8000_IIN_LIMIT, code);
	if (!ret)
		ret = regmap_read(ln->regmap, LN8000_IIN_CTRL, &read);
	if (!ret && (read & LN8000_IIN_LIMIT) != code)
		ret = -EIO;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_set_iin);

static int ln8000_clear_latch(struct ln8000 *ln)
{
	int ret;

	ret = regmap_set_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_CLEAR_LATCH);
	if (ret)
		return ret;
	return regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_CLEAR_LATCH);
}

static int ln8000_kick_wdt(struct ln8000 *ln)
{
	int ret;

	ret = regmap_set_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_WDT_RESET);
	if (ret)
		return ret;
	return regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_WDT_RESET);
}

int ln8000_direct_prepare(struct i2c_client *client)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	int ret = -EBUSY;

	if (!ln)
		return -ENODEV;
	if (ln->owned)
		goto out;

	ret = ln8000_init(&client->dev, ln);
	if (!ret)
		ret = ln8000_clear_latch(ln);
	if (!ret)
		ln->owned = true;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_direct_prepare);

int ln8000_direct_sample(struct i2c_client *client, struct cp_reading *sample)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	u8 status[LN8000_STATUS_COUNT];
	unsigned int ctrl;
	int ret = -EAGAIN;

	if (!ln)
		return -ENODEV;
	if (!ln->owned)
		goto out;

	ret = regmap_read(ln->regmap, LN8000_SYS_CTRL, &ctrl);
	if (!ret && !(ctrl & LN8000_STANDBY_EN))
		ret = ln8000_kick_wdt(ln);
	if (!ret)
		ret = regmap_bulk_read(ln->regmap, LN8000_SYS_STS, status, sizeof(status));
	if (!ret)
		ret = ln8000_read_adc(ln, LN8000_ADC_VIN, &sample->vbus_uv);
	if (!ret)
		ret = ln8000_read_adc(ln, LN8000_ADC_VBAT, &sample->vbat_uv);
	if (!ret)
		ret = ln8000_read_adc(ln, LN8000_ADC_IIN, &sample->ibus_ua);
	if (!ret)
		ret = ln8000_read_adc(ln, LN8000_ADC_TDIE, &sample->die_temp);
	if (ret)
		goto out;

	/* ln8000 has no battery-current ADC; a 2:1 pump doubles IIN at VBAT. */
	sample->ibat_ua = sample->ibus_ua * 2;
	sample->present = !(status[LN8000_FAULT1] & LN8000_VAC_UNPLUG);
	sample->health = ln8000_health(status);
	sample->enabled = !(ctrl & LN8000_STANDBY_EN) &&
			  !(status[LN8000_SYS] & (LN8000_STANDBY | LN8000_SHUTDOWN));
	sample->switching = !!(status[LN8000_SYS] & LN8000_SWITCHING);
	sample->bus_low = false;
	sample->bus_high = false;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_direct_sample);

int ln8000_direct_start(struct i2c_client *client)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	const unsigned int active = LN8000_REV_IIN_DET;
	const unsigned int mask = LN8000_STANDBY_EN | LN8000_REV_IIN_DET | LN8000_EN_1TO1;
	unsigned int ctrl, fault1;
	int ret = -EBUSY;

	if (!ln)
		return -ENODEV;
	if (!ln->owned)
		goto out;

	ret = ln8000_clear_latch(ln);
	if (!ret)
		ret = regmap_update_bits(ln->regmap, LN8000_TIMER_CTRL,
					 LN8000_WDT_EN | LN8000_WDT_CFG,
					 LN8000_WDT_EN | FIELD_PREP(LN8000_WDT_CFG, LN8000_WDT_5S));
	if (!ret)
		ret = ln8000_kick_wdt(ln);
	if (!ret)
		ret = regmap_update_bits(ln->regmap, LN8000_SYS_CTRL, mask, active);
	if (!ret)
		ret = regmap_read(ln->regmap, LN8000_SYS_CTRL, &ctrl);
	if (!ret && (ctrl & (LN8000_STANDBY_EN | LN8000_EN_1TO1)))
		ret = -EIO;
	if (!ret)
		ret = regmap_read(ln->regmap, LN8000_FAULT1_STS, &fault1);
	if (!ret && (fault1 & LN8000_WDT_EXPIRED))
		ret = -ETIMEDOUT;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_direct_start);

int ln8000_direct_stop(struct i2c_client *client)
{
	struct ln8000 *ln = ln8000_direct_lock(client);
	unsigned int sts;
	int ret = 0;

	if (!ln)
		return -ENODEV;
	if (!ln->owned)
		goto out;

	ret = ln8000_standby(ln);
	if (!ret)
		ret = regmap_clear_bits(ln->regmap, LN8000_TIMER_CTRL, LN8000_WDT_EN);
	if (!ret) {
		ret = regmap_read(ln->regmap, LN8000_SYS_STS, &sts);
		if (!ret && !(sts & (LN8000_STANDBY | LN8000_SHUTDOWN)))
			ret = -EAGAIN;
	}
	if (!ret)
		ln->owned = false;
out:
	ln8000_direct_unlock(client, ln);
	return ret;
}
EXPORT_SYMBOL_GPL(ln8000_direct_stop);
#endif

static const struct of_device_id ln8000_of_match[] = {
	{ .compatible = "lionsemi,ln8000" },
	{ }
};
MODULE_DEVICE_TABLE(of, ln8000_of_match);

static const struct i2c_device_id ln8000_i2c_id[] = {
	{ "ln8000" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ln8000_i2c_id);

static struct i2c_driver ln8000_driver = {
	.driver = {
		.name = "ln8000-charger",
		.of_match_table = ln8000_of_match,
	},
	.probe = ln8000_probe,
	.remove = ln8000_stop,
	.shutdown = ln8000_stop,
	.id_table = ln8000_i2c_id,
};
module_i2c_driver(ln8000_driver);

MODULE_DESCRIPTION("Lion Semiconductor LN8000 charge pump");
MODULE_LICENSE("GPL");
