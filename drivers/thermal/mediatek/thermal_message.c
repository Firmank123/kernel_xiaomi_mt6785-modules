// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi thermal_message sysfs bridge for Linux 6.6
 */

#include <linux/atomic.h>
#include <linux/cpufreq.h>
#include <linux/device.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/pm_qos.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/thermal.h>

#include "mtk_disp_notify.h"

#define CPU_LIMITS_PARAM_NUM	2
#define CLUSTER_COUNT		2

static atomic_t switch_mode = ATOMIC_INIT(-1);
static atomic_t temp_state = ATOMIC_INIT(0);
static atomic_t lighter_event = ATOMIC_INIT(0);
static char boost_buf[128];
static char board_sensor_temp[128];
static const char *board_sensor;

struct screen_monitor {
	struct notifier_block thermal_notifier;
	int screen_state;
};

static struct screen_monitor sm;

struct cluster_freq_limit {
	struct freq_qos_request req;
	bool registered;
	unsigned int first_cpu;
};

static DEFINE_MUTEX(cpu_limits_lock);
static struct cluster_freq_limit cluster_limits[CLUSTER_COUNT] = {
	{ .first_cpu = 0 },
	{ .first_cpu = 6 },
};

static struct device thermal_message_dev;
static bool thermal_message_registered;

static void thermal_message_release(struct device *dev)
{
}

static ssize_t sconfig_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&switch_mode));
}

static ssize_t sconfig_store(struct device *dev,
			     struct device_attribute *attr,
			     const char *buf, size_t len)
{
	int val;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	atomic_set(&switch_mode, val);
	return len;
}
static DEVICE_ATTR_RW(sconfig);

static ssize_t boost_show(struct device *dev,
			  struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%s", boost_buf);
}

static ssize_t boost_store(struct device *dev,
			   struct device_attribute *attr,
			   const char *buf, size_t len)
{
	snprintf(boost_buf, sizeof(boost_buf), "%.*s",
		 (int)min_t(size_t, len, sizeof(boost_buf) - 1), buf);
	return len;
}
static DEVICE_ATTR_RW(boost);

static ssize_t temp_state_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&temp_state));
}

static ssize_t temp_state_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t len)
{
	int val;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	atomic_set(&temp_state, val);
	return len;
}
static DEVICE_ATTR_RW(temp_state);

static ssize_t lighter_event_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&lighter_event));
}

static ssize_t lighter_event_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t len)
{
	int val;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	atomic_set(&lighter_event, val);
	return len;
}
static DEVICE_ATTR_RW(lighter_event);

static ssize_t cpu_limits_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	return 0;
}

static ssize_t cpu_limits_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t len)
{
	unsigned int cpu;
	unsigned int max;
	unsigned int cluster;
	s32 qos_val;
	int ret;

	if (sscanf(buf, "cpu%u %u", &cpu, &max) != CPU_LIMITS_PARAM_NUM) {
		pr_err("thermal_message: invalid cpu_limits param\n");
		return -EINVAL;
	}

	cluster = (cpu <= 5) ? 0 : 1;
	qos_val = (max == 0 || max == (unsigned int)-1) ?
		  FREQ_QOS_MAX_DEFAULT_VALUE : (s32)max;

	mutex_lock(&cpu_limits_lock);
	if (!cluster_limits[cluster].registered) {
		struct cpufreq_policy *policy;

		policy = cpufreq_cpu_get(cluster_limits[cluster].first_cpu);
		if (policy) {
			ret = freq_qos_add_request(&policy->constraints,
						   &cluster_limits[cluster].req,
						   FREQ_QOS_MAX,
						   FREQ_QOS_MAX_DEFAULT_VALUE);
			cpufreq_cpu_put(policy);
			if (ret >= 0)
				cluster_limits[cluster].registered = true;
		}
	}

	if (cluster_limits[cluster].registered)
		freq_qos_update_request(&cluster_limits[cluster].req, qos_val);
	mutex_unlock(&cpu_limits_lock);

	return len;
}
static DEVICE_ATTR_RW(cpu_limits);

static ssize_t screen_state_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", sm.screen_state);
}
static DEVICE_ATTR_RO(screen_state);

static ssize_t board_sensor_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	if (!board_sensor)
		board_sensor = "invalid";

	return sysfs_emit(buf, "%s", board_sensor);
}
static DEVICE_ATTR_RO(board_sensor);

static ssize_t board_sensor_temp_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%s", board_sensor_temp);
}

static ssize_t board_sensor_temp_store(struct device *dev,
				       struct device_attribute *attr,
				       const char *buf, size_t len)
{
	snprintf(board_sensor_temp, sizeof(board_sensor_temp), "%.*s",
		 (int)min_t(size_t, len, sizeof(board_sensor_temp) - 1), buf);
	return len;
}
static DEVICE_ATTR_RW(board_sensor_temp);

static struct attribute *thermal_message_attrs[] = {
	&dev_attr_sconfig.attr,
	&dev_attr_boost.attr,
	&dev_attr_temp_state.attr,
	&dev_attr_lighter_event.attr,
	&dev_attr_cpu_limits.attr,
	&dev_attr_screen_state.attr,
	&dev_attr_board_sensor.attr,
	&dev_attr_board_sensor_temp.attr,
	NULL,
};

static const struct attribute_group thermal_message_group = {
	.attrs = thermal_message_attrs,
};

static int screen_state_disp_cb(struct notifier_block *nb,
				unsigned long event, void *data)
{
	int *blank = data;

	if (event != MTK_DISP_EARLY_EVENT_BLANK || !blank)
		return NOTIFY_DONE;

	switch (*blank) {
	case MTK_DISP_BLANK_POWERDOWN:
		sm.screen_state = 0;
		break;
	case MTK_DISP_BLANK_UNBLANK:
		sm.screen_state = 1;
		break;
	default:
		return NOTIFY_DONE;
	}

	if (thermal_message_registered)
		sysfs_notify(&thermal_message_dev.kobj, NULL, "screen_state");

	return NOTIFY_OK;
}

static void of_parse_thermal_message(void)
{
	struct device_node *np;

	np = of_find_node_by_name(NULL, "thermal-message");
	if (!np)
		return;

	if (!of_property_read_string(np, "board-sensor", &board_sensor))
		pr_info("thermal_message: board sensor: %s\n", board_sensor);

	of_node_put(np);
}

static int thermal_message_dummy_get_temp(struct thermal_zone_device *tz, int *temp)
{
	*temp = 0;
	return 0;
}

static struct thermal_zone_device_ops thermal_message_dummy_ops __maybe_unused = {
	.get_temp = thermal_message_dummy_get_temp,
};

static const struct class *thermal_message_get_class(void)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(7, 3, 0)
	return NULL;
#else
	struct thermal_zone_device *tz;
	const struct class *tclass;

	tz = thermal_zone_device_register_with_trips("tm_probe",
		NULL, 0, 0, NULL, &thermal_message_dummy_ops, NULL, 0, 0);
	if (IS_ERR(tz))
		return NULL;

	tclass = tz->device.class;
	thermal_zone_device_unregister(tz);
	return tclass;
#endif
}

static int __init thermal_message_init(void)
{
	const struct class *tclass;
	int ret;

	tclass = thermal_message_get_class();
	if (!tclass) {
		pr_warn("thermal_message: thermal_class not ready\n");
		return -ENODEV;
	}

	of_parse_thermal_message();

	thermal_message_dev.class = tclass;
	thermal_message_dev.release = thermal_message_release;
	dev_set_name(&thermal_message_dev, "thermal_message");

	ret = device_register(&thermal_message_dev);
	if (ret) {
		put_device(&thermal_message_dev);
		return ret;
	}

	ret = sysfs_create_group(&thermal_message_dev.kobj,
				 &thermal_message_group);
	if (ret) {
		device_unregister(&thermal_message_dev);
		return ret;
	}

	thermal_message_registered = true;

	sm.thermal_notifier.notifier_call = screen_state_disp_cb;
	ret = mtk_disp_notifier_register("thermal_message", &sm.thermal_notifier);
	if (ret)
		pr_warn("thermal_message: disp notifier register failed: %d\n", ret);

	return 0;
}

static void __exit thermal_message_exit(void)
{
	int i;

	mtk_disp_notifier_unregister(&sm.thermal_notifier);
	thermal_message_registered = false;
	sysfs_remove_group(&thermal_message_dev.kobj, &thermal_message_group);
	device_unregister(&thermal_message_dev);

	mutex_lock(&cpu_limits_lock);
	for (i = 0; i < CLUSTER_COUNT; i++) {
		if (cluster_limits[i].registered) {
			freq_qos_remove_request(&cluster_limits[i].req);
			cluster_limits[i].registered = false;
		}
	}
	mutex_unlock(&cpu_limits_lock);
}

module_init(thermal_message_init);
module_exit(thermal_message_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Xiaomi thermal_message sysfs interface");
