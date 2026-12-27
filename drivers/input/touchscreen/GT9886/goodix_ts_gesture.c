// SPDX-License-Identifier: GPL-2.0
/*
 * Goodix Gesture Module for GT9885/GT9886
 * (ported from LineageOS 4.19 mt6785 goodix_gtx8/goodix_ts_gesture.c).
 */

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/rwlock.h>
#include <linux/slab.h>
#include "goodix_ts_core.h"

#define GSX_GESTURE_CMD		0x08
#define GSX_DOUBLE_TYPE		0x01
#define GSX_KEY_DATA_LEN	37
#define GSX_GESTURE_TYPE_LEN	32
#define GSX_GESTURE_DOUBLE_TAP	0xCC

#define QUERYBIT(longlong, bit)	(!!((longlong)[(bit) / 8] & (1 << ((bit) % 8))))

struct gesture_module {
	atomic_t registered;
	unsigned int kobj_initialized;
	rwlock_t rwlock;
	unsigned char gesture_type[GSX_GESTURE_TYPE_LEN];
	unsigned char gesture_data[GSX_KEY_DATA_LEN];
	struct goodix_ext_module module;
	struct goodix_ts_cmd cmd;
};

static struct gesture_module *gsx_gesture;

static ssize_t gsx_gesture_type_show(struct goodix_ext_module *module,
				     char *buf)
{
	int count = 0, i, ret = 0;
	unsigned char *type;

	if (!gsx_gesture || atomic_read(&gsx_gesture->registered) != 1)
		return -EPERM;

	type = kzalloc(256, GFP_KERNEL);
	if (!type)
		return -ENOMEM;

	read_lock(&gsx_gesture->rwlock);
	for (i = 0; i < 256; i++) {
		if (QUERYBIT(gsx_gesture->gesture_type, i)) {
			type[count] = i;
			count++;
		}
	}
	type[count] = '\0';
	if (count > 0)
		ret = scnprintf(buf, PAGE_SIZE, "%s", type);
	read_unlock(&gsx_gesture->rwlock);

	kfree(type);
	return ret;
}

static ssize_t gsx_gesture_type_store(struct goodix_ext_module *module,
				      const char *buf, size_t count)
{
	size_t i;

	if (!gsx_gesture || count == 0 || count > 256 || !buf)
		return -EINVAL;

	write_lock(&gsx_gesture->rwlock);
	memset(gsx_gesture->gesture_type, 0, GSX_GESTURE_TYPE_LEN);
	for (i = 0; i < count; i++)
		gsx_gesture->gesture_type[buf[i] / 8] |= (0x1 << (buf[i] % 8));
	write_unlock(&gsx_gesture->rwlock);

	return count;
}

static ssize_t gsx_gesture_enable_show(struct goodix_ext_module *module,
				       char *buf)
{
	struct goodix_ts_core *cd = module->priv_data;

	return scnprintf(buf, PAGE_SIZE, "%d\n",
			 cd ? READ_ONCE(cd->gesture_enable) : 0);
}

static ssize_t gsx_gesture_enable_store(struct goodix_ext_module *module,
					const char *buf, size_t count)
{
	struct goodix_ts_core *cd = module->priv_data;
	unsigned int tmp;

	if (!cd)
		return -ENODEV;

	if (kstrtouint(buf, 10, &tmp) || tmp > 1)
		return -EINVAL;

	WRITE_ONCE(cd->gesture_enable, !!tmp);
	return count;
}

static ssize_t gsx_gesture_data_show(struct goodix_ext_module *module,
				     char *buf)
{
	ssize_t count;

	if (!gsx_gesture || atomic_read(&gsx_gesture->registered) != 1)
		return -EPERM;

	if (!buf)
		return -EPERM;

	read_lock(&gsx_gesture->rwlock);
	count = scnprintf(buf, PAGE_SIZE, "gesture type code:0x%x\n",
			  gsx_gesture->gesture_data[2]);
	read_unlock(&gsx_gesture->rwlock);

	return count;
}

static const struct goodix_ext_attribute gesture_attrs[] = {
	__EXTMOD_ATTR(type, 0664, gsx_gesture_type_show,
		      gsx_gesture_type_store),
	__EXTMOD_ATTR(enable, 0664, gsx_gesture_enable_show,
		      gsx_gesture_enable_store),
	__EXTMOD_ATTR(data, 0444, gsx_gesture_data_show, NULL)
};

static int gsx_enter_gesture_mode(struct goodix_ts_device *ts_dev)
{
	if (!ts_dev || !ts_dev->reg.command || !ts_dev->hw_ops->send_cmd) {
		ts_err("command reg or send_cmd unavailable");
		return -EINVAL;
	}

	gsx_gesture->cmd.cmd_reg = ts_dev->reg.command;
	gsx_gesture->cmd.length = 3;
	gsx_gesture->cmd.cmds[0] = GSX_GESTURE_CMD;
	gsx_gesture->cmd.cmds[1] = GSX_DOUBLE_TYPE;
	gsx_gesture->cmd.cmds[2] =
		(u8)(0 - gsx_gesture->cmd.cmds[0] - gsx_gesture->cmd.cmds[1]);
	gsx_gesture->cmd.initialized = 1;

	return ts_dev->hw_ops->send_cmd(ts_dev, &gsx_gesture->cmd);
}

static int gsx_gesture_init(struct goodix_ts_core *core_data,
			    struct goodix_ext_module *module)
{
	struct goodix_ts_device *ts_dev;
	int i, ret;

	if (!core_data || !core_data->ts_dev)
		return -EINVAL;

	ts_dev = core_data->ts_dev;
	if (!ts_dev->hw_ops->read_trans || !ts_dev->hw_ops->write_trans) {
		ts_err("Register gesture module failed, ts_core unsupported");
		return -EINVAL;
	}

	memset(gsx_gesture->gesture_type, 0xff, GSX_GESTURE_TYPE_LEN);
	memset(gsx_gesture->gesture_data, 0xff,
	       sizeof(gsx_gesture->gesture_data));
	module->priv_data = core_data;

	if (gsx_gesture->kobj_initialized)
		return 0;

	ret = kobject_init_and_add(&module->kobj, goodix_get_default_ktype(),
				   &core_data->pdev->dev.kobj, "gesture");
	if (ret) {
		ts_err("Create gesture sysfs node error: %d", ret);
		kobject_put(&module->kobj);
		return ret;
	}

	for (i = 0; i < ARRAY_SIZE(gesture_attrs); i++) {
		ret = sysfs_create_file(&module->kobj, &gesture_attrs[i].attr);
		if (ret) {
			ts_err("failed create gesture sysfs file: %d", ret);
			while (--i >= 0)
				sysfs_remove_file(&module->kobj,
						  &gesture_attrs[i].attr);
			kobject_put(&module->kobj);
			return ret;
		}
	}

	gsx_gesture->kobj_initialized = 1;
	atomic_set(&gsx_gesture->registered, 1);
	return 0;
}

static int gsx_gesture_exit(struct goodix_ts_core *core_data,
			    struct goodix_ext_module *module)
{
	if (gsx_gesture)
		atomic_set(&gsx_gesture->registered, 0);
	return 0;
}

static int gsx_gesture_ist(struct goodix_ts_core *core_data,
			   struct goodix_ext_module *module)
{
	struct goodix_ts_device *ts_dev = core_data->ts_dev;
	u8 temp_data[GSX_KEY_DATA_LEN];
	u8 clear_reg = 0, checksum, gsx_type;
	int ret;

	if (atomic_read(&core_data->suspended) == 0)
		return EVT_CONTINUE;

	if (!READ_ONCE(core_data->gesture_enable))
		return EVT_CONTINUE;

	if (!ts_dev->reg.gesture) {
		ts_err("gesture reg can't be null");
		return EVT_CONTINUE;
	}

	ret = ts_dev->hw_ops->read_trans(ts_dev, ts_dev->reg.gesture,
					 temp_data, GSX_KEY_DATA_LEN);
	if (ret < 0 || !(temp_data[0] & GOODIX_GESTURE_EVENT)) {
		ts_debug("invalid gesture event, ret=%d, temp_data[0]=0x%x",
			 ret, temp_data[0]);
		goto re_send_ges_cmd;
	}

	checksum = checksum_u8(temp_data, GSX_KEY_DATA_LEN);
	if (checksum) {
		ts_err("Gesture data checksum error:0x%x", checksum);
		goto re_send_ges_cmd;
	}

	write_lock(&gsx_gesture->rwlock);
	memcpy(gsx_gesture->gesture_data, temp_data, GSX_KEY_DATA_LEN);
	write_unlock(&gsx_gesture->rwlock);

	gsx_type = temp_data[2];
	if (gsx_type == GSX_GESTURE_DOUBLE_TAP) {
		ts_info("double tap gesture detected");
		pm_wakeup_event(&core_data->pdev->dev, 500);
		input_report_key(core_data->input_dev, KEY_POWER, 1);
		input_sync(core_data->input_dev);
		input_report_key(core_data->input_dev, KEY_POWER, 0);
		input_sync(core_data->input_dev);
		goto gesture_ist_exit;
	}

	ts_info("Unsupported gesture:0x%x", gsx_type);

re_send_ges_cmd:
	if (gsx_enter_gesture_mode(ts_dev))
		ts_info("warning: failed re_send gesture cmd");
gesture_ist_exit:
	ts_dev->hw_ops->write_trans(ts_dev, ts_dev->reg.gesture,
				    &clear_reg, 1);
	return EVT_CANCEL_IRQEVT;
}

static int gsx_gesture_before_suspend(struct goodix_ts_core *core_data,
				      struct goodix_ext_module *module)
{
	int ret;

	if (!READ_ONCE(core_data->gesture_enable))
		return EVT_CONTINUE;

	atomic_set(&core_data->suspended, 1);
	ret = gsx_enter_gesture_mode(core_data->ts_dev);
	if (ret != 0) {
		ts_err("failed enter gesture mode: %d", ret);
		atomic_set(&core_data->suspended, 0);
		return EVT_CONTINUE;
	}

	ts_info("Set IC in gesture mode");
	if (enable_irq_wake(core_data->irq))
		ts_err("enable_irq_wake(%u) failed", core_data->irq);
	else
		core_data->gesture_wake_enabled = true;

	return EVT_CANCEL_SUSPEND;
}

static struct goodix_ext_module_funcs gsx_gesture_funcs = {
	.irq_event = gsx_gesture_ist,
	.init = gsx_gesture_init,
	.exit = gsx_gesture_exit,
	.before_suspend = gsx_gesture_before_suspend,
};

int goodix_gsx_gesture_init(void)
{
	if (gsx_gesture)
		return 0;

	gsx_gesture = kzalloc(sizeof(*gsx_gesture), GFP_KERNEL);
	if (!gsx_gesture)
		return -ENOMEM;

	gsx_gesture->module.funcs = &gsx_gesture_funcs;
	gsx_gesture->module.priority = EXTMOD_PRIO_GESTURE;
	gsx_gesture->module.name = "Goodix_gsx_gesture";
	gsx_gesture->kobj_initialized = 0;
	atomic_set(&gsx_gesture->registered, 0);
	rwlock_init(&gsx_gesture->rwlock);

	return goodix_register_ext_module(&gsx_gesture->module);
}

void goodix_gsx_gesture_exit(void)
{
	int i;

	if (!gsx_gesture)
		return;

	cancel_work_sync(&gsx_gesture->module.work);
	if (atomic_read(&gsx_gesture->registered))
		goodix_unregister_ext_module(&gsx_gesture->module);

	if (gsx_gesture->kobj_initialized) {
		for (i = 0; i < ARRAY_SIZE(gesture_attrs); i++)
			sysfs_remove_file(&gsx_gesture->module.kobj,
					  &gesture_attrs[i].attr);
		kobject_put(&gsx_gesture->module.kobj);
		gsx_gesture->kobj_initialized = 0;
	}

	kfree(gsx_gesture);
	gsx_gesture = NULL;
}
