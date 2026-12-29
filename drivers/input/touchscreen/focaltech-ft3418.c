// SPDX-License-Identifier: GPL-2.0-only
/*
 * FocalTech FT3418 incell AMOLED touchscreen controller.
 *
 * Found on the Xiaomi POCO M5s / Redmi Note 10S (rosemary) behind the
 * "dsi_panel_k7_38_0c_0a_fhdp_video" panel, on I2C0 at address 0x38.
 *
 * The register map and the report format come from the vendor driver
 * drivers/input/touchscreen/mediatek/ft3418_i2c/ in
 * Youffx/kernel_xiaomi_rosemary @ 634d6ac5d96e, branch 23.2-lineage
 * (focaltech_core.c, focaltech_core.h, focaltech_common.h,
 * focaltech_config.h), extracted into
 * poco-m5s/research/native/1-display-touch/touch-protocol-ft3418.txt.
 *
 * The FT3418 is not an FT5x06-family part: it reports through the incell FTS
 * frame ("write 0x01 to 0x00, read 63 bytes from 0x01") and identifies as
 * 0x54/0x52, so edt-ft5x06.c cannot drive it. Only the identify, poll and
 * report plumbing is shared with that driver.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/input/lct_tp_grip_area.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/input/tp_common.h>
#include <linux/input/xiaomi_touch.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regulator/consumer.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
#include "mtk_disp_notify.h"
#endif

/* Registers, all from the vendor's FTS_REG_* list */
#define FT3418_FRAME_START		0x01	/* frame data starts here */
#define FT3418_REG_CHIP_ID2		0x9f
#define FT3418_REG_CHIP_ID		0xa3
#define FT3418_REG_POWER_MODE		0xa5
#define FT3418_REG_UP_THRESHOLD		0x81
#define FT3418_REG_TOLERANCE		0x85
#define FT3418_REG_CHARGER_MODE_EN	0x8b
#define FT3418_REG_ANGLE		0x8c
#define FT3418_REG_EDGE_FILTER		0x8d
#define FT3418_REG_PALM_ENABLE		0x9a
#define FT3418_REG_PALM_STATUS		0x9b
#define FT3418_REG_GESTURE_EN		0xd0
#define FT3418_REG_GESTURE_OUTPUT	0xd3

#define FT3418_GESTURE_DOUBLECLICK	0x24
#define FT3418_GESTURE_POINTS_MAX	6
#define FT3418_GESTURE_DATA_LEN		(FT3418_GESTURE_POINTS_MAX * 4 + 4)

#define FT3418_PRC_WAIT_MS		200
#define FT3418_ESD_CHECK_MS		1000

#define FT3418_CHIP_ID_HI		0x54
#define FT3418_CHIP_ID_LO		0x52

#define FT3418_MAX_POINTS		10
#define FT3418_POINT_LEN		6
#define FT3418_FRAME_LEN		(FT3418_MAX_POINTS * FT3418_POINT_LEN + 3)
#define FT3418_POINT_NUM(buf)		((buf)[2] & 0x0f)

#define FT3418_ID_RETRIES		5
#define FT3418_ID_INTERVAL_MS		200

#define FT3418_POWER_SLEEP		0x03

#define FT3418_EVENT_DOWN		0
#define FT3418_EVENT_UP			1
#define FT3418_EVENT_CONTACT		2
#define FT3418_EVENT_RESERVED		3

struct ft3418_data {
	struct i2c_client *client;
	struct input_dev *input;
	struct gpio_desc *reset_gpio;
	struct regulator *vdd;
	struct regulator *iovdd;
	struct touchscreen_properties prop;
	/* ids reported down in the last frame, the vendor's data->touchs */
	unsigned long tracked_ids;
	struct mutex report_mutex;
	struct mutex state_mutex;
	bool suspended;
	bool gesture_enabled;
	bool gesture_suspended;
	bool gesture_wake_enabled;
	bool charger_mode;
	bool palm_enabled;
	int screen_angle;
	atomic_t in_irq;
	struct device *tp_dev;
	struct work_struct resume_work;
	struct work_struct charger_work;
	struct delayed_work prc_work;
	struct delayed_work esd_work;
	struct notifier_block psy_nb;
#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
	struct notifier_block disp_nb;
#endif
#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
	struct xiaomi_touch_interface xiaomi_if;
#endif
};

static struct ft3418_data *g_ft3418;

static int ft3418_reg_read(struct i2c_client *client, u8 reg, void *buf,
			   size_t len)
{
	struct i2c_msg msgs[] = {
		{
			.addr = client->addr,
			.flags = 0,
			.len = 1,
			.buf = &reg,
		},
		{
			.addr = client->addr,
			.flags = I2C_M_RD,
			.len = len,
			.buf = buf,
		},
	};
	int ret;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		return ret;

	return ret == ARRAY_SIZE(msgs) ? 0 : -EIO;
}

static int ft3418_reg_write(struct i2c_client *client, u8 reg, u8 value)
{
	u8 buf[2] = { reg, value };
	int ret;

	ret = i2c_master_send(client, buf, sizeof(buf));
	if (ret < 0)
		return ret;

	return ret == sizeof(buf) ? 0 : -EIO;
}

/*
 * Read one frame so that buf[n] holds register n, the layout the vendor
 * parses: fts_read_touchdata() sets buf[0] = 0x01 and reads registers 0x01..
 * into buf + 1 with one write of the address and one read (fts_read(buf, 1,
 * buf + 1, pnt_buf_size - 1)); nothing is written to the IC's registers.
 * buf[2] is then the point count and point i starts at buf[3 + 6 * i].
 */
static int ft3418_read_frame(struct i2c_client *client, u8 *buf)
{
	buf[0] = FT3418_FRAME_START;
	return ft3418_reg_read(client, FT3418_FRAME_START, buf + 1,
			       FT3418_FRAME_LEN - 1);
}

static void ft3418_reset(struct ft3418_data *ts)
{
	/* reset is active low in DT, so 1 pulls the line down */
	gpiod_set_value_cansleep(ts->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ts->reset_gpio, 0);
	/* the vendor waits for the IC to come back before talking to it */
	msleep(300);
}

static int ft3418_read_id(struct ft3418_data *ts, u8 *id_hi, u8 *id_lo)
{
	struct i2c_client *client = ts->client;
	struct device *dev = &client->dev;
	int i, ret;

	for (i = 0; i < FT3418_ID_RETRIES; i++) {
		ret = ft3418_reg_read(client, FT3418_REG_CHIP_ID, id_hi, 1);
		if (ret)
			return ret;

		ret = ft3418_reg_read(client, FT3418_REG_CHIP_ID2, id_lo, 1);
		if (ret)
			return ret;

		if (*id_hi == FT3418_CHIP_ID_HI && *id_lo == FT3418_CHIP_ID_LO)
			return 0;

		dev_dbg(dev, "id 0x%02x%02x not ready, retrying\n", *id_hi,
			*id_lo);
		msleep(FT3418_ID_INTERVAL_MS);
	}

	dev_err(dev, "no answer, id 0x%02x%02x, expected 0x%02x%02x\n",
		*id_hi, *id_lo, FT3418_CHIP_ID_HI, FT3418_CHIP_ID_LO);

	return -ENODEV;
}

static void ft3418_release_all_points(struct ft3418_data *ts)
{
	struct input_dev *input = ts->input;
	unsigned int i;

	mutex_lock(&ts->report_mutex);
	if (!ts->tracked_ids) {
		mutex_unlock(&ts->report_mutex);
		return;
	}

	for (i = 0; i < FT3418_MAX_POINTS; i++) {
		if (BIT(i) & ts->tracked_ids) {
			input_mt_slot(input, i);
			input_mt_report_slot_inactive(input);
		}
	}
	ts->tracked_ids = 0;

	input_report_key(input, BTN_TOUCH, 0);
	input_mt_sync_frame(input);
	input_sync(input);
	mutex_unlock(&ts->report_mutex);
}

static void ft3418_prc_work(struct work_struct *work)
{
	struct ft3418_data *ts = container_of(to_delayed_work(work),
					      struct ft3418_data, prc_work);

	if (ts->tracked_ids) {
		dev_dbg(&ts->client->dev,
			"point report timeout, releasing stuck touches\n");
		ft3418_release_all_points(ts);
	}
}

static void ft3418_report(struct ft3418_data *ts, const u8 *buf)
{
	struct input_dev *input = ts->input;
	unsigned int point_num = FT3418_POINT_NUM(buf);
	unsigned long touchs = 0;
	unsigned int i;

	mutex_lock(&ts->report_mutex);

	/*
	 * The incell parts answer point_num 0x0f with an 0xff payload when the IC
	 * is in a bad state. The vendor rejects any count above the panel's
	 * maximum (fts_read_touchdata(): if (data->point_num > max_touch_num)
	 * FTS_INFO("invalid point_num")), which covers that frame, and then
	 * releases every finger because no point follows.
	 */
	if (point_num > FT3418_MAX_POINTS) {
		dev_dbg_ratelimited(&ts->client->dev,
				    "invalid point_num %u\n", point_num);
		point_num = 0;
	}

	/*
	 * Walk the slot table the way the vendor does, not point_num times: it
	 * iterates max_touch_number slots and stops at the first entry whose id
	 * byte is out of range (fts_read_touchdata():
	 *   pointid = (buf[FTS_TOUCH_ID_POS + base]) >> 4;
	 *   if (pointid >= FTS_MAX_ID) break;),
	 * so a frame that carries fewer points than the count byte claims still
	 * reports the points it has, and one whose id byte is stale ends there.
	 */
	for (i = 0; i < FT3418_MAX_POINTS; i++) {
		const u8 *p = &buf[3 + FT3418_POINT_LEN * i];
		unsigned int event = p[0] >> 6;
		unsigned int id = p[2] >> 4;
		unsigned int x = ((p[0] & 0x0f) << 8) | p[1];
		unsigned int y = ((p[2] & 0x0f) << 8) | p[3];
		unsigned int weight = p[4];
		unsigned int area = p[5] >> 4;

		if (id >= FT3418_MAX_POINTS || event == FT3418_EVENT_RESERVED)
			break;

		/*
		 * The last finger's lift comes with a count of 0 and an up
		 * event; a down or contact with a count of 0 is the firmware's
		 * "abnormal touch data" (fts_read_parse_touchdata()), not a finger.
		 */
		if (!point_num && event != FT3418_EVENT_UP)
			continue;

		/*
		 * A point outside the panel is a misparse, not a finger: the id or
		 * event byte was taken from the wrong place, or a stale byte of a
		 * shorter frame was read as a coordinate. Print the raw six bytes
		 * once in a while so the frame that produces it can be decoded,
		 * and keep it away from userspace.
		 */
		if (x > ts->prop.max_x || y > ts->prop.max_y) {
			dev_warn_ratelimited(&ts->client->dev,
					     "point out of range: id %u event %u x %u y %u, raw %6ph\n",
					     id, event, x, y, p);
			continue;
		}

		input_mt_slot(input, id);

		if (event == FT3418_EVENT_UP) {
			/*
			 * fts_input_report_b(): input_mt_report_slot_state(...,
			 * MT_TOOL_FINGER, false) for a point whose event is up,
			 * which is input_mt_report_slot_inactive() in mainline
			 * terms - it clears the slot and its tracking id.
			 */
			input_mt_report_slot_inactive(input);
			continue;
		}

		input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
		touchscreen_report_pos(input, &ts->prop, x, y, true);
		input_report_abs(input, ABS_MT_PRESSURE, weight);
		input_report_abs(input, ABS_MT_TOUCH_MAJOR, area);
		touchs |= BIT(id);
	}

	/*
	 * Points that were down last frame and are not in this one have to be
	 * released even though this frame does not mention them - the vendor's
	 *   if (unlikely(data->touchs ^ touchs))
	 *       for (i = 0; i < max_touch_num; i++)
	 *           if (BIT(i) & (data->touchs ^ touchs))
	 *               input_mt_report_slot_state(..., false);
	 */
	for (i = 0; i < FT3418_MAX_POINTS; i++) {
		if (BIT(i) & ts->tracked_ids & ~touchs) {
			input_mt_slot(input, i);
			input_mt_report_slot_inactive(input);
		}
	}
	ts->tracked_ids = touchs;

	/*
	 * And the button, as the vendor reports it after the release pass:
	 *   input_report_key(input_dev, BTN_TOUCH, 0/1);
	 *   input_sync(input_dev);
	 */
	input_report_key(input, BTN_TOUCH, touchs ? 1 : 0);

	input_mt_sync_frame(input);
	input_sync(input);
	mutex_unlock(&ts->report_mutex);

	if (touchs)
		mod_delayed_work(system_wq, &ts->prc_work,
				 msecs_to_jiffies(FT3418_PRC_WAIT_MS));
	else
		cancel_delayed_work(&ts->prc_work);
}

static int ft3418_gesture_suspend(struct ft3418_data *ts)
{
	struct i2c_client *client = ts->client;
	u8 state = 0xff;
	int i;

	for (i = 0; i < 5; i++) {
		ft3418_reg_write(client, 0xd1, 0xff);
		ft3418_reg_write(client, 0xd2, 0xff);
		ft3418_reg_write(client, 0xd5, 0xff);
		ft3418_reg_write(client, 0xd6, 0xff);
		ft3418_reg_write(client, 0xd7, 0xff);
		ft3418_reg_write(client, 0xd8, 0xff);
		ft3418_reg_write(client, FT3418_REG_GESTURE_EN, 0x01);
		msleep(1);
		if (!ft3418_reg_read(client, FT3418_REG_GESTURE_EN, &state, 1) &&
		    state == 0x01)
			break;
	}

	if (i >= 5) {
		dev_err(&client->dev,
			"failed to enter gesture suspend, state=0x%02x\n",
			state);
		return -EIO;
	}

	if (enable_irq_wake(client->irq))
		dev_warn(&client->dev, "enable_irq_wake(%d) failed\n",
			 client->irq);
	else
		ts->gesture_wake_enabled = true;

	ts->gesture_suspended = true;
	dev_info(&client->dev, "entered gesture suspend\n");
	return 0;
}

static void ft3418_gesture_resume(struct ft3418_data *ts)
{
	struct i2c_client *client = ts->client;
	u8 state = 0xff;
	int i;

	if (ts->gesture_wake_enabled) {
		if (disable_irq_wake(client->irq))
			dev_warn(&client->dev, "disable_irq_wake(%d) failed\n",
				 client->irq);
		ts->gesture_wake_enabled = false;
	}

	for (i = 0; i < 5; i++) {
		ft3418_reg_write(client, FT3418_REG_GESTURE_EN, 0x00);
		msleep(1);
		if (!ft3418_reg_read(client, FT3418_REG_GESTURE_EN, &state, 1) &&
		    state == 0x00)
			break;
	}

	if (i >= 5)
		dev_err(&client->dev,
			"failed to exit gesture suspend, state=0x%02x\n",
			state);
}

static void ft3418_gesture_readdata(struct ft3418_data *ts)
{
	struct i2c_client *client = ts->client;
	u8 buf[FT3418_GESTURE_DATA_LEN] = { 0 };
	int ret;

	if (!mutex_trylock(&ts->state_mutex))
		return;

	if (!ts->gesture_suspended || !READ_ONCE(ts->gesture_enabled)) {
		mutex_unlock(&ts->state_mutex);
		return;
	}

	ret = ft3418_reg_read(client, FT3418_REG_GESTURE_EN, &buf[0], 1);
	if (ret || buf[0] != 0x01) {
		dev_dbg_ratelimited(&client->dev,
				    "gesture not enabled in fw (ret=%d, val=0x%02x)\n",
				    ret, buf[0]);
		mutex_unlock(&ts->state_mutex);
		return;
	}

	ret = ft3418_reg_read(client, FT3418_REG_GESTURE_OUTPUT, &buf[2],
			      FT3418_GESTURE_DATA_LEN - 2);
	mutex_unlock(&ts->state_mutex);
	if (ret) {
		dev_err_ratelimited(&client->dev,
				    "gesture data read failed: %d\n", ret);
		return;
	}

	if (buf[2] == FT3418_GESTURE_DOUBLECLICK) {
		dev_info(&client->dev, "double tap gesture detected\n");
		pm_wakeup_event(&client->dev, 500);
		input_report_key(ts->input, KEY_WAKEUP, 1);
		input_sync(ts->input);
		input_report_key(ts->input, KEY_WAKEUP, 0);
		input_sync(ts->input);
	}
}

#if IS_ENABLED(CONFIG_TOUCHSCREEN_COMMON)
static ssize_t ft3418_double_tap_show(struct kobject *kobj,
				      struct kobj_attribute *attr, char *buf)
{
	struct ft3418_data *ts = g_ft3418;

	return sysfs_emit(buf, "%d\n", ts ? READ_ONCE(ts->gesture_enabled) : 0);
}

static ssize_t ft3418_double_tap_store(struct kobject *kobj,
				       struct kobj_attribute *attr,
				       const char *buf, size_t count)
{
	struct ft3418_data *ts = g_ft3418;
	int val, ret;

	if (!ts)
		return -ENODEV;

	ret = kstrtoint(buf, 10, &val);
	if (ret)
		return ret;

	WRITE_ONCE(ts->gesture_enabled, !!val);
	return count;
}

static struct tp_common_ops ft3418_double_tap_ops = {
	.show = ft3418_double_tap_show,
	.store = ft3418_double_tap_store,
};
#endif

static irqreturn_t ft3418_irq(int irq, void *data)
{
	struct ft3418_data *ts = data;
	u8 buf[FT3418_FRAME_LEN];
	int ret;

	if (READ_ONCE(ts->suspended)) {
		if (READ_ONCE(ts->gesture_suspended))
			ft3418_gesture_readdata(ts);
		return IRQ_HANDLED;
	}

	atomic_inc(&ts->in_irq);

	ret = ft3418_read_frame(ts->client, buf);
	if (ret) {
		dev_dbg_ratelimited(&ts->client->dev, "frame read failed: %d\n",
				    ret);
		atomic_dec(&ts->in_irq);
		return IRQ_HANDLED;
	}

	ft3418_report(ts, buf);

#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
	if (ts->palm_enabled) {
		u8 palm = 0;

		if (!ft3418_reg_read(ts->client, FT3418_REG_PALM_STATUS, &palm, 1))
			update_palm_sensor_value(palm == 0x01 ? 1 : 0);
	}
#endif

	atomic_dec(&ts->in_irq);
	return IRQ_HANDLED;
}

static int ft3418_set_screen_angle(int angle)
{
	struct ft3418_data *ts = g_ft3418;
	u8 val;
	int ret;

	if (!ts || ts->suspended)
		return -EBUSY;

	if (angle == 90)
		val = 1;
	else if (angle == 270)
		val = 2;
	else
		val = 0;

	ret = ft3418_reg_write(ts->client, FT3418_REG_ANGLE, val);
	if (!ret)
		ts->screen_angle = angle;
	return ret;
}

static int ft3418_get_screen_angle(void)
{
	if (!g_ft3418)
		return -ENODEV;
	return g_ft3418->screen_angle;
}

#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
static int ft3418_palm_sensor_write(int on)
{
	struct ft3418_data *ts = g_ft3418;
	u8 val = on ? 0x05 : 0x00;
	int ret = 0;

	if (!ts)
		return -ENODEV;

	ts->palm_enabled = !!on;
	if (!ts->suspended)
		ret = ft3418_reg_write(ts->client, FT3418_REG_PALM_ENABLE, val);
	if (!on)
		update_palm_sensor_value(0);
	return ret;
}

static int ft3418_palm_sensor_read(void)
{
	struct ft3418_data *ts = g_ft3418;
	u8 val = 0;

	if (!ts || ts->suspended)
		return 0;

	if (ft3418_reg_read(ts->client, FT3418_REG_PALM_STATUS, &val, 1))
		return 0;
	return val == 0x01 ? 1 : 0;
}

static void ft3418_init_touchmode_data(struct xiaomi_touch_interface *iface)
{
	iface->touch_mode[Touch_Game_Mode][GET_MAX_VALUE] = 1;
	iface->touch_mode[Touch_Game_Mode][GET_MIN_VALUE] = 0;
	iface->touch_mode[Touch_Game_Mode][GET_DEF_VALUE] = 0;

	iface->touch_mode[Touch_Active_MODE][GET_MAX_VALUE] = 1;
	iface->touch_mode[Touch_Active_MODE][GET_MIN_VALUE] = 0;
	iface->touch_mode[Touch_Active_MODE][GET_DEF_VALUE] = 0;

	iface->touch_mode[Touch_UP_THRESHOLD][GET_MAX_VALUE] = 50;
	iface->touch_mode[Touch_UP_THRESHOLD][GET_MIN_VALUE] = 35;

	iface->touch_mode[Touch_Tolerance][GET_MAX_VALUE] = 255;
	iface->touch_mode[Touch_Tolerance][GET_MIN_VALUE] = 64;

	iface->touch_mode[Touch_Panel_Orientation][GET_MAX_VALUE] = 3;
	iface->touch_mode[Touch_Panel_Orientation][GET_MIN_VALUE] = 0;

	iface->touch_mode[Touch_Edge_Filter][GET_MAX_VALUE] = 4;
	iface->touch_mode[Touch_Edge_Filter][GET_MIN_VALUE] = 0;
	iface->touch_mode[Touch_Edge_Filter][GET_DEF_VALUE] = 4;
}

static int ft3418_set_cur_value(int mode, int value)
{
	struct ft3418_data *ts = g_ft3418;
	u8 reg = 0, reg_val = 0;

	if (!ts || mode < 0 || mode >= Touch_Mode_NUM)
		return -EINVAL;

	if (value > ts->xiaomi_if.touch_mode[mode][GET_MAX_VALUE])
		value = ts->xiaomi_if.touch_mode[mode][GET_MAX_VALUE];
	if (value < ts->xiaomi_if.touch_mode[mode][GET_MIN_VALUE])
		value = ts->xiaomi_if.touch_mode[mode][GET_MIN_VALUE];

	ts->xiaomi_if.touch_mode[mode][SET_CUR_VALUE] = value;
	ts->xiaomi_if.touch_mode[mode][GET_CUR_VALUE] = value;

	switch (mode) {
	case Touch_UP_THRESHOLD:
		reg = FT3418_REG_UP_THRESHOLD;
		if (value <= 40)
			reg_val = 0x28;
		else if (value <= 45)
			reg_val = 0x25;
		else
			reg_val = 0x23;
		break;
	case Touch_Tolerance:
		reg = FT3418_REG_TOLERANCE;
		if (value > 192)
			reg_val = 0x40;
		else if (value > 128)
			reg_val = 0x60;
		else if (value > 64)
			reg_val = 0x70;
		else
			reg_val = 0x80;
		break;
	case Touch_Edge_Filter:
		reg = FT3418_REG_EDGE_FILTER;
		reg_val = (value == 4) ? 0x00 : (u8)(value + 1);
		break;
	case Touch_Panel_Orientation:
		reg = FT3418_REG_ANGLE;
		if (value == 1)
			reg_val = 0x01;
		else if (value == 3)
			reg_val = 0x02;
		else
			reg_val = 0x00;
		break;
	default:
		return 0;
	}

	if (ts->xiaomi_if.touch_mode[Touch_Game_Mode][SET_CUR_VALUE] && !ts->suspended)
		return ft3418_reg_write(ts->client, reg, reg_val);

	return 0;
}

static int ft3418_get_mode_value(int mode, int value_type)
{
	struct ft3418_data *ts = g_ft3418;

	if (!ts || mode < 0 || mode >= Touch_Mode_NUM ||
	    value_type < 0 || value_type >= VALUE_TYPE_SIZE)
		return -EINVAL;

	return ts->xiaomi_if.touch_mode[mode][value_type];
}

static int ft3418_get_mode_all(int mode, int *value)
{
	struct ft3418_data *ts = g_ft3418;

	if (!ts || mode < 0 || mode >= Touch_Mode_NUM)
		return -EINVAL;

	value[0] = ts->xiaomi_if.touch_mode[mode][GET_CUR_VALUE];
	value[1] = ts->xiaomi_if.touch_mode[mode][GET_DEF_VALUE];
	value[2] = ts->xiaomi_if.touch_mode[mode][GET_MIN_VALUE];
	value[3] = ts->xiaomi_if.touch_mode[mode][GET_MAX_VALUE];
	return 0;
}

static int ft3418_reset_mode(int mode)
{
	struct ft3418_data *ts = g_ft3418;
	int i;

	if (!ts)
		return -ENODEV;

	if (mode > 0 && mode < Touch_Mode_NUM) {
		return ft3418_set_cur_value(mode,
				ts->xiaomi_if.touch_mode[mode][GET_DEF_VALUE]);
	} else if (mode == 0) {
		for (i = Touch_Mode_NUM - 1; i >= 0; i--)
			ft3418_set_cur_value(i,
				ts->xiaomi_if.touch_mode[i][GET_DEF_VALUE]);
		return 0;
	}

	return -EINVAL;
}
#endif

static void ft3418_resume_work(struct work_struct *work);
static void ft3418_charger_work(struct work_struct *work);
static void ft3418_esd_work(struct work_struct *work);
static int ft3418_psy_notifier(struct notifier_block *nb,
			       unsigned long event, void *ptr);
#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
static int ft3418_disp_notifier(struct notifier_block *nb,
				unsigned long event, void *data);
#endif

static bool ft3418_psy_is_online(const char *name)
{
	struct power_supply *psy;
	union power_supply_propval val = { 0 };
	int ret;

	psy = power_supply_get_by_name(name);
	if (!psy)
		return false;

	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_ONLINE, &val);
	power_supply_put(psy);

	return !ret && val.intval > 0;
}

static bool ft3418_is_charger_online(void)
{
	return ft3418_psy_is_online("primary_chg") ||
	       ft3418_psy_is_online("mtk-master-charger") ||
	       ft3418_psy_is_online("usb");
}

static void ft3418_restore_state(struct ft3418_data *ts)
{
	struct i2c_client *client = ts->client;
	int ret;

	ret = ft3418_reg_write(client, FT3418_REG_CHARGER_MODE_EN,
			       ts->charger_mode ? 0x01 : 0x00);
	if (ret)
		dev_warn(&client->dev, "failed to restore charger mode %d: %d\n",
			 ts->charger_mode, ret);

	if (ts->palm_enabled)
		ft3418_reg_write(client, FT3418_REG_PALM_ENABLE, 0x05);

	if (ts->screen_angle) {
		u8 val = ts->screen_angle == 90 ? 1 :
			 (ts->screen_angle == 270 ? 2 : 0);
		ft3418_reg_write(client, FT3418_REG_ANGLE, val);
	}

#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
	if (ts->xiaomi_if.touch_mode[Touch_Game_Mode][SET_CUR_VALUE]) {
		ft3418_set_cur_value(Touch_UP_THRESHOLD,
				     ts->xiaomi_if.touch_mode[Touch_UP_THRESHOLD][SET_CUR_VALUE]);
		ft3418_set_cur_value(Touch_Tolerance,
				     ts->xiaomi_if.touch_mode[Touch_Tolerance][SET_CUR_VALUE]);
		ft3418_set_cur_value(Touch_Edge_Filter,
				     ts->xiaomi_if.touch_mode[Touch_Edge_Filter][SET_CUR_VALUE]);
		ft3418_set_cur_value(Touch_Panel_Orientation,
				     ts->xiaomi_if.touch_mode[Touch_Panel_Orientation][SET_CUR_VALUE]);
	}
#endif
}

static void ft3418_charger_work(struct work_struct *work)
{
	struct ft3418_data *ts = container_of(work, struct ft3418_data,
					      charger_work);
	bool online = ft3418_is_charger_online();
	int ret;

	mutex_lock(&ts->state_mutex);
	if (online != ts->charger_mode) {
		ts->charger_mode = online;
		if (!ts->suspended) {
			ret = ft3418_reg_write(ts->client,
					       FT3418_REG_CHARGER_MODE_EN,
					       online ? 0x01 : 0x00);
			if (ret)
				dev_warn(&ts->client->dev,
					 "failed to set charger mode %d: %d\n",
					 online, ret);
			else
				dev_info(&ts->client->dev,
					 "charger mode %s\n",
					 online ? "enabled" : "disabled");
		}
	}
	mutex_unlock(&ts->state_mutex);
}

static int ft3418_psy_notifier(struct notifier_block *nb,
			       unsigned long event, void *ptr)
{
	struct ft3418_data *ts = container_of(nb, struct ft3418_data, psy_nb);
	struct power_supply *psy = ptr;

	if (event != PSY_EVENT_PROP_CHANGED || !psy || !psy->desc || !psy->desc->name)
		return NOTIFY_DONE;

	if (!strcmp(psy->desc->name, "primary_chg") ||
	    !strcmp(psy->desc->name, "mtk-master-charger") ||
	    !strcmp(psy->desc->name, "usb"))
		schedule_work(&ts->charger_work);

	return NOTIFY_OK;
}

static void ft3418_esd_work(struct work_struct *work)
{
	struct ft3418_data *ts = container_of(to_delayed_work(work),
					      struct ft3418_data, esd_work);
	struct i2c_client *client = ts->client;
	u8 chip_id = 0;
	int ret;

	mutex_lock(&ts->state_mutex);
	if (ts->suspended) {
		mutex_unlock(&ts->state_mutex);
		return;
	}

	/*
	 * Only check chip ID (0xA3) for ESD recovery. The FT3418 firmware on
	 * this panel keeps reg 0x91 (FLOW_WORK_CNT) at 0x00, so polling it
	 * triggers a false-positive hard reset (and baseline recalibration)
	 * every 5 seconds.
	 */
	if (!atomic_read(&ts->in_irq) && !ts->tracked_ids) {
		ret = ft3418_reg_read(client, FT3418_REG_CHIP_ID, &chip_id, 1);
		if (ret || chip_id != FT3418_CHIP_ID_HI) {
			dev_warn(&client->dev,
				 "ESD: bad chip id 0x%02x (ret=%d), resetting\n",
				 chip_id, ret);
			disable_irq(client->irq);
			ft3418_reset(ts);
			ft3418_restore_state(ts);
			ft3418_release_all_points(ts);
			enable_irq(client->irq);
		}
	}

	if (!ts->suspended)
		schedule_delayed_work(&ts->esd_work,
				      msecs_to_jiffies(FT3418_ESD_CHECK_MS));
	mutex_unlock(&ts->state_mutex);
}

static int ft3418_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ft3418_data *ts;
	struct input_dev *input;
	unsigned long irq_flags;
	u8 id_hi = 0, id_lo = 0;
	int error;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;

	ts->client = client;
	i2c_set_clientdata(client, ts);

	/*
	 * The 3.0 V rail is the PMIC's LDO2 (the live DT's "vtouch-supply") and
	 * the 1.8 V I/O rail is not described on this board, so both are taken
	 * optionally: when the board names neither, the rails stay as the
	 * loader left them.
	 */
	ts->vdd = devm_regulator_get_optional(dev, "vdd");
	if (IS_ERR(ts->vdd)) {
		if (PTR_ERR(ts->vdd) != -ENODEV)
			return dev_err_probe(dev, PTR_ERR(ts->vdd), "vdd supply\n");
		ts->vdd = NULL;
	}

	ts->iovdd = devm_regulator_get_optional(dev, "iovdd");
	if (IS_ERR(ts->iovdd)) {
		if (PTR_ERR(ts->iovdd) != -ENODEV)
			return dev_err_probe(dev, PTR_ERR(ts->iovdd), "iovdd supply\n");
		ts->iovdd = NULL;
	}

	ts->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ts->reset_gpio), "reset gpio\n");

	if (ts->iovdd) {
		error = regulator_enable(ts->iovdd);
		if (error)
			return dev_err_probe(dev, error, "cannot enable iovdd\n");
	}

	if (ts->vdd) {
		error = regulator_enable(ts->vdd);
		if (error)
			goto err_iovdd;
	}

	ft3418_reset(ts);

	error = ft3418_read_id(ts, &id_hi, &id_lo);
	if (error)
		goto err_regulators;

	dev_info(dev, "FT3418 ready, id 0x%02x%02x\n", id_hi, id_lo);

	input = devm_input_allocate_device(dev);
	if (!input) {
		error = -ENOMEM;
		goto err_regulators;
	}

	ts->input = input;
	input->name = "ft3418_ts";
	input->id.bustype = BUS_I2C;
	input->dev.parent = dev;

	input_set_abs_params(input, ABS_MT_POSITION_X, 0, 1079, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, 2399, 0, 0);
	input_set_abs_params(input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	input_set_abs_params(input, ABS_MT_TOUCH_MAJOR, 0, 15, 0, 0);
	input_set_capability(input, EV_KEY, KEY_WAKEUP);
	touchscreen_parse_properties(input, true, &ts->prop);

	error = input_mt_init_slots(input, FT3418_MAX_POINTS, INPUT_MT_DIRECT);
	if (error) {
		dev_err(dev, "cannot init MT slots: %d\n", error);
		goto err_regulators;
	}

	mutex_init(&ts->report_mutex);
	mutex_init(&ts->state_mutex);
	atomic_set(&ts->in_irq, 0);
	INIT_WORK(&ts->resume_work, ft3418_resume_work);
	INIT_WORK(&ts->charger_work, ft3418_charger_work);
	INIT_DELAYED_WORK(&ts->prc_work, ft3418_prc_work);
	INIT_DELAYED_WORK(&ts->esd_work, ft3418_esd_work);

	irq_flags = irq_get_trigger_type(client->irq);
	if (irq_flags == IRQF_TRIGGER_NONE)
		irq_flags = IRQF_TRIGGER_FALLING;

	error = devm_request_threaded_irq(dev, client->irq, NULL, ft3418_irq,
					  irq_flags | IRQF_ONESHOT, client->name,
					  ts);
	if (error) {
		dev_err(dev, "cannot request irq %d: %d\n", client->irq, error);
		goto err_regulators;
	}

	error = input_register_device(input);
	if (error)
		goto err_regulators;

	g_ft3418 = ts;
	device_init_wakeup(dev, true);

#if IS_ENABLED(CONFIG_TOUCHSCREEN_COMMON)
	error = tp_common_set_double_tap_ops(&ft3418_double_tap_ops);
	if (error)
		dev_warn(dev, "failed to register double_tap node: %d\n", error);
#endif

	if (init_lct_tp_grip_area(ft3418_set_screen_angle, ft3418_get_screen_angle))
		dev_warn(dev, "failed to init /proc/tp_grip_area\n");

#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
	{
		struct class *touch_class = get_xiaomi_touch_class();

		if (touch_class) {
			ts->tp_dev = device_create(touch_class, NULL, 0x38, ts, "tp_dev");
			if (IS_ERR(ts->tp_dev)) {
				dev_warn(dev, "failed to create tp_dev\n");
				ts->tp_dev = NULL;
			}
		}

		memset(&ts->xiaomi_if, 0, sizeof(ts->xiaomi_if));
		ts->xiaomi_if.getModeValue = ft3418_get_mode_value;
		ts->xiaomi_if.setModeValue = ft3418_set_cur_value;
		ts->xiaomi_if.resetMode = ft3418_reset_mode;
		ts->xiaomi_if.getModeAll = ft3418_get_mode_all;
		ts->xiaomi_if.palm_sensor_read = ft3418_palm_sensor_read;
		ts->xiaomi_if.palm_sensor_write = ft3418_palm_sensor_write;
		ft3418_init_touchmode_data(&ts->xiaomi_if);
		xiaomitouch_register_modedata(&ts->xiaomi_if);
	}
#endif

	ts->psy_nb.notifier_call = ft3418_psy_notifier;
	error = power_supply_reg_notifier(&ts->psy_nb);
	if (error) {
		dev_warn(dev, "failed to register power_supply notifier: %d\n", error);
		ts->psy_nb.notifier_call = NULL;
	} else {
		schedule_work(&ts->charger_work);
	}

#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
	ts->disp_nb.notifier_call = ft3418_disp_notifier;
	error = mtk_disp_notifier_register("ft3418_ts", &ts->disp_nb);
	if (error) {
		dev_warn(dev, "failed to register mtk_disp notifier: %d\n", error);
		ts->disp_nb.notifier_call = NULL;
	}
#endif

	schedule_delayed_work(&ts->esd_work,
			      msecs_to_jiffies(FT3418_ESD_CHECK_MS));

	return 0;

err_regulators:
	if (ts->vdd)
		regulator_disable(ts->vdd);
err_iovdd:
	if (ts->iovdd)
		regulator_disable(ts->iovdd);
	return error;
}

static void ft3418_remove(struct i2c_client *client)
{
	struct ft3418_data *ts = i2c_get_clientdata(client);

#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
	if (ts->disp_nb.notifier_call)
		mtk_disp_notifier_unregister(&ts->disp_nb);
#endif
	if (ts->psy_nb.notifier_call)
		power_supply_unreg_notifier(&ts->psy_nb);

	cancel_delayed_work_sync(&ts->esd_work);
	cancel_delayed_work_sync(&ts->prc_work);
	cancel_work_sync(&ts->charger_work);

	uninit_lct_tp_grip_area();
#if IS_ENABLED(CONFIG_TOUCHSCREEN_COMMON)
	tp_common_unregister_double_tap_ops(&ft3418_double_tap_ops);
#endif
#if IS_ENABLED(CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE)
	if (ts->tp_dev && get_xiaomi_touch_class()) {
		device_destroy(get_xiaomi_touch_class(), 0x38);
		ts->tp_dev = NULL;
	}
#endif
	if (g_ft3418 == ts)
		g_ft3418 = NULL;

	cancel_work_sync(&ts->resume_work);
	if (ts->gesture_wake_enabled) {
		disable_irq_wake(client->irq);
		ts->gesture_wake_enabled = false;
	}
	if (!ts->suspended || ts->gesture_suspended)
		disable_irq(client->irq);
	device_init_wakeup(&client->dev, false);
	if (ts->vdd)
		regulator_disable(ts->vdd);
	if (ts->iovdd)
		regulator_disable(ts->iovdd);
}

static void ft3418_resume_work(struct work_struct *work)
{
	struct ft3418_data *ts = container_of(work, struct ft3418_data,
					      resume_work);
	struct i2c_client *client = ts->client;
	bool was_gesture;
	u8 id_hi, id_lo;

	mutex_lock(&ts->state_mutex);
	if (!ts->suspended) {
		mutex_unlock(&ts->state_mutex);
		return;
	}

	was_gesture = ts->gesture_suspended;
	ts->gesture_suspended = false;
	if (was_gesture)
		ft3418_gesture_resume(ts);

	ft3418_reset(ts);
	if (ft3418_read_id(ts, &id_hi, &id_lo))
		dev_err(&client->dev, "not answering after resume\n");
	ts->suspended = false;
	ts->charger_mode = ft3418_is_charger_online();
	ft3418_restore_state(ts);
	if (!was_gesture)
		enable_irq(client->irq);
	schedule_delayed_work(&ts->esd_work,
			      msecs_to_jiffies(FT3418_ESD_CHECK_MS));
	mutex_unlock(&ts->state_mutex);
}

static int ft3418_do_suspend(struct ft3418_data *ts)
{
	struct i2c_client *client = ts->client;

	cancel_work_sync(&ts->resume_work);
	cancel_delayed_work_sync(&ts->esd_work);
	cancel_delayed_work_sync(&ts->prc_work);

	mutex_lock(&ts->state_mutex);
	if (ts->suspended) {
		mutex_unlock(&ts->state_mutex);
		return 0;
	}

	ts->suspended = true;
	ts->gesture_suspended = false;
	if (READ_ONCE(ts->gesture_enabled)) {
		if (!ft3418_gesture_suspend(ts)) {
			mutex_unlock(&ts->state_mutex);
			ft3418_release_all_points(ts);
			return 0;
		}
		dev_warn(&client->dev,
			 "gesture suspend failed, falling back to sleep\n");
	}
	mutex_unlock(&ts->state_mutex);

	disable_irq(client->irq);
	ft3418_reg_write(client, FT3418_REG_POWER_MODE, FT3418_POWER_SLEEP);
	ft3418_release_all_points(ts);
	return 0;
}

static int ft3418_do_resume(struct ft3418_data *ts)
{
	if (ts->suspended)
		schedule_work(&ts->resume_work);

	return 0;
}

#if IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
static int ft3418_disp_notifier(struct notifier_block *nb,
				unsigned long event, void *data)
{
	struct ft3418_data *ts = container_of(nb, struct ft3418_data, disp_nb);
	int *blank = data;

	if (!blank)
		return NOTIFY_DONE;

	if (event == MTK_DISP_EARLY_EVENT_BLANK &&
	    *blank == MTK_DISP_BLANK_POWERDOWN)
		ft3418_do_suspend(ts);
	else if (event == MTK_DISP_EVENT_BLANK &&
		 *blank == MTK_DISP_BLANK_UNBLANK)
		ft3418_do_resume(ts);

	return NOTIFY_OK;
}
#else
static int ft3418_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ft3418_data *ts = i2c_get_clientdata(client);

	return ft3418_do_suspend(ts);
}

static int ft3418_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ft3418_data *ts = i2c_get_clientdata(client);

	return ft3418_do_resume(ts);
}

static DEFINE_SIMPLE_DEV_PM_OPS(ft3418_pm_ops, ft3418_suspend, ft3418_resume);
#endif

static const struct i2c_device_id ft3418_id[] = {
	{ "ft3418" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ft3418_id);

static const struct of_device_id ft3418_of_match[] = {
	{ .compatible = "focaltech,ft3418" },
	{ }
};
MODULE_DEVICE_TABLE(of, ft3418_of_match);

static struct i2c_driver ft3418_driver = {
	.driver = {
		.name = "focaltech-ft3418",
		.of_match_table = ft3418_of_match,
#if !IS_ENABLED(CONFIG_DEVICE_MODULES_DRM_MEDIATEK)
		.pm = pm_sleep_ptr(&ft3418_pm_ops),
#endif
	},
	.probe = ft3418_probe,
	.remove = ft3418_remove,
	.id_table = ft3418_id,
};
module_i2c_driver(ft3418_driver);

MODULE_DESCRIPTION("FocalTech FT3418 touchscreen");
MODULE_LICENSE("GPL");
