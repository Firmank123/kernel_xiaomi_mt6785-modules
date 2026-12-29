// SPDX-License-Identifier: GPL-2.0
/*
 * Common /sys/touchpanel interface for exposing touchscreen features
 * (ported from LineageOS 4.19 mt6785 tp_common.c).
 */

#include <linux/input/tp_common.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sysfs.h>

static struct kobject *touchpanel_kobj;
static struct tp_common_ops *double_tap_ops;
static struct kobj_attribute double_tap_attr =
	__ATTR(double_tap, 0644, NULL, NULL);
static DEFINE_MUTEX(tp_common_lock);

int tp_common_set_double_tap_ops(struct tp_common_ops *ops)
{
	int ret;

	if (!ops || !ops->show || !ops->store)
		return -EINVAL;

	mutex_lock(&tp_common_lock);
	if (!touchpanel_kobj) {
		ret = -ENODEV;
		goto out_unlock;
	}

	if (double_tap_ops) {
		ret = -EBUSY;
		goto out_unlock;
	}

	double_tap_attr.show = ops->show;
	double_tap_attr.store = ops->store;
	ret = sysfs_create_file(touchpanel_kobj, &double_tap_attr.attr);
	if (ret) {
		double_tap_attr.show = NULL;
		double_tap_attr.store = NULL;
		goto out_unlock;
	}

	double_tap_ops = ops;

out_unlock:
	mutex_unlock(&tp_common_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(tp_common_set_double_tap_ops);

void tp_common_unregister_double_tap_ops(struct tp_common_ops *ops)
{
	if (!ops)
		return;

	mutex_lock(&tp_common_lock);
	if (double_tap_ops == ops && touchpanel_kobj) {
		sysfs_remove_file(touchpanel_kobj, &double_tap_attr.attr);
		double_tap_attr.show = NULL;
		double_tap_attr.store = NULL;
		double_tap_ops = NULL;
	}
	mutex_unlock(&tp_common_lock);
}
EXPORT_SYMBOL_GPL(tp_common_unregister_double_tap_ops);

static int __init tp_common_init(void)
{
	touchpanel_kobj = kobject_create_and_add("touchpanel", NULL);
	if (!touchpanel_kobj)
		return -ENOMEM;

	return 0;
}

static void __exit tp_common_exit(void)
{
	mutex_lock(&tp_common_lock);
	if (double_tap_ops && touchpanel_kobj) {
		sysfs_remove_file(touchpanel_kobj, &double_tap_attr.attr);
		double_tap_ops = NULL;
	}
	if (touchpanel_kobj) {
		kobject_put(touchpanel_kobj);
		touchpanel_kobj = NULL;
	}
	mutex_unlock(&tp_common_lock);
}

core_initcall(tp_common_init);
module_exit(tp_common_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Common /sys/touchpanel feature interface");
