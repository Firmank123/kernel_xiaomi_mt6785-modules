/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MTK_CP_DIRECT_CHARGE_H
#define _MTK_CP_DIRECT_CHARGE_H

#include <linux/types.h>

struct i2c_client;
struct mtk_charger;
struct platform_device;

/* 4.19 QC class from the 6.6 charger type; CP_QC_* in the policy header. */
int mtk_cp_qc_type(struct mtk_charger *info);

/*
 * Which charge pump answered on I2C. Each pump driver sets its flag at the
 * end of a successful probe (4.19 set_*_load_flag); both DT nodes exist on
 * every unit, so DT availability cannot tell which chip is fitted.
 */
extern bool bq2597x_probed;
extern bool ln8000_probed;

#define CP_BQ_MAX_PPS_MA	3000
#define CP_BQ_MAX_BAT_UA	6000000
#define CP_BQ_POLL_MS		200
#define CP_BQ_WATCHDOG_MS	5000
#define CP_BQ_QUIET_MS		(2 * CP_BQ_WATCHDOG_MS)

/*
 * Battery-side reading shared by the charge-pump operations. The policy
 * servo input is struct cp_sample (mtk_cp_policy.h).
 */
struct cp_reading {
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

/*
 * Charge-pump operations. The direct-charge policy registers bq25968 or
 * ln8000 and selects one at runtime.
 */
struct cp_ops {
	const char *name;
	int (*prepare)(struct i2c_client *client);
	int (*sample)(struct i2c_client *client, struct cp_reading *sample);
	int (*start)(struct i2c_client *client);
	int (*stop)(struct i2c_client *client);
	int (*set_vfloat)(struct i2c_client *client, int uv);
	int (*set_iin)(struct i2c_client *client, int ua);
};

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
int bq25968_direct_prepare(struct i2c_client *client);
int bq25968_direct_sample(struct i2c_client *client, struct cp_reading *sample);
int bq25968_direct_start(struct i2c_client *client);
int bq25968_direct_stop(struct i2c_client *client);
int bq25968_set_vfloat(struct i2c_client *client, int uv);
int bq25968_set_iin(struct i2c_client *client, int ua);

#if IS_ENABLED(CONFIG_CHARGER_LN8000)
int ln8000_direct_prepare(struct i2c_client *client);
int ln8000_direct_sample(struct i2c_client *client, struct cp_reading *sample);
int ln8000_direct_start(struct i2c_client *client);
int ln8000_direct_stop(struct i2c_client *client);
int ln8000_set_vfloat(struct i2c_client *client, int uv);
int ln8000_set_iin(struct i2c_client *client, int ua);
#else
static inline int ln8000_direct_prepare(struct i2c_client *client) { return -ENODEV; }
static inline int ln8000_direct_sample(struct i2c_client *client,
				       struct cp_reading *sample) { return -ENODEV; }
static inline int ln8000_direct_start(struct i2c_client *client) { return -ENODEV; }
static inline int ln8000_direct_stop(struct i2c_client *client) { return -ENODEV; }
static inline int ln8000_set_vfloat(struct i2c_client *client, int uv) { return -ENODEV; }
static inline int ln8000_set_iin(struct i2c_client *client, int ua) { return -ENODEV; }
#endif

u32 xiaomi_pd_direct_session(struct platform_device *pdev, bool *verified);
bool xiaomi_pd_is_verified(struct platform_device *pdev);
int xiaomi_pd_direct_request(struct platform_device *pdev, u32 session, int mv, int ma);
int xiaomi_pd_direct_exit(struct platform_device *pdev, bool recover);
int mtk_battery_get_fresh_temp(void);

void cp_init(struct mtk_charger *info);
unsigned int cp_run(struct mtk_charger *info, bool allowed);
bool cp_owns_port(const struct mtk_charger *info);
bool mtk_cp_is_active(void);
int cp_fcc_ua(struct mtk_charger *info);
int mtk_cp_direct_fcc_ua(void);
bool cp_pd_is_verified(const struct mtk_charger *info);
void cp_shutdown(struct mtk_charger *info);
#else
static inline void cp_init(struct mtk_charger *info) { }
static inline unsigned int cp_run(struct mtk_charger *info, bool allowed) { return 0; }
static inline bool cp_owns_port(const struct mtk_charger *info) { return false; }
static inline bool mtk_cp_is_active(void) { return false; }
static inline int cp_fcc_ua(struct mtk_charger *info) { return -1; }
static inline bool cp_pd_is_verified(const struct mtk_charger *info) { return false; }
static inline void cp_shutdown(struct mtk_charger *info) { }
#endif

#endif
