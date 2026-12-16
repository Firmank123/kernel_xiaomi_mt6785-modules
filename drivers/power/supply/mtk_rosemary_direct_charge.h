/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MTK_ROSEMARY_DIRECT_CHARGE_H
#define _MTK_ROSEMARY_DIRECT_CHARGE_H

#include <linux/types.h>

struct i2c_client;
struct mtk_charger;
struct platform_device;

#define ROSEMARY_BQ_MAX_PPS_MA	3000
#define ROSEMARY_BQ_MAX_BAT_UA	5200000
#define ROSEMARY_BQ_POLL_MS	200
#define ROSEMARY_BQ_WATCHDOG_MS	5000
#define ROSEMARY_BQ_QUIET_MS	(2 * ROSEMARY_BQ_WATCHDOG_MS)

struct bq25968_sample {
	int vbus_uv;
	int vbat_uv;
	int ibus_ua;
	int ibat_ua;
	int die_temp;
	int health;
	bool present;
	bool enabled;
	bool switching;
	bool bus_low;
	bool bus_high;
};

#if IS_ENABLED(CONFIG_MTK_ROSEMARY_BQ_DIRECT_CHARGE)
int bq25968_direct_prepare(struct i2c_client *client);
int bq25968_direct_sample(struct i2c_client *client, struct bq25968_sample *sample);
int bq25968_direct_start(struct i2c_client *client);
int bq25968_direct_stop(struct i2c_client *client);

#if IS_ENABLED(CONFIG_CHARGER_LN8000)
int ln8000_direct_prepare(struct i2c_client *client);
int ln8000_direct_sample(struct i2c_client *client, struct bq25968_sample *sample);
int ln8000_direct_start(struct i2c_client *client);
int ln8000_direct_stop(struct i2c_client *client);
#else
static inline int ln8000_direct_prepare(struct i2c_client *client) { return -ENODEV; }
static inline int ln8000_direct_sample(struct i2c_client *client,
				       struct bq25968_sample *sample) { return -ENODEV; }
static inline int ln8000_direct_start(struct i2c_client *client) { return -ENODEV; }
static inline int ln8000_direct_stop(struct i2c_client *client) { return -ENODEV; }
#endif

u32 xiaomi_pd_direct_session(struct platform_device *pdev);
int xiaomi_pd_direct_request(struct platform_device *pdev, u32 session, int mv, int ma);
int xiaomi_pd_direct_exit(struct platform_device *pdev, bool recover);
int mtk_battery_get_fresh_temp(void);

void rosemary_bq_init(struct mtk_charger *info);
unsigned int rosemary_bq_run(struct mtk_charger *info, bool allowed);
bool rosemary_bq_owns_port(const struct mtk_charger *info);
void rosemary_bq_shutdown(struct mtk_charger *info);
#else
static inline void rosemary_bq_init(struct mtk_charger *info) { }
static inline unsigned int rosemary_bq_run(struct mtk_charger *info, bool allowed) { return 0; }
static inline bool rosemary_bq_owns_port(const struct mtk_charger *info) { return false; }
static inline void rosemary_bq_shutdown(struct mtk_charger *info) { }
#endif

#endif
