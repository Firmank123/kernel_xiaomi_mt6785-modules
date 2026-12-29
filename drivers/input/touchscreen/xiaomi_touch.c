// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi touch feature / palm_sensor bridge
 */

#include <linux/fs.h>
#include <linux/init.h>
#include <linux/input/xiaomi_touch.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

static struct xiaomi_touch_pdata *touch_pdata;

static int xiaomi_touch_dev_open(struct inode *inode, struct file *file)
{
	struct xiaomi_touch *dev;
	int minor = MINOR(inode->i_rdev);

	dev = xiaomi_touch_dev_get(minor);
	if (!dev || !dev->dev) {
		pr_err("%s: cannot get dev\n", __func__);
		return -ENODEV;
	}

	file->private_data = dev_get_drvdata(dev->dev);
	return 0;
}

static ssize_t xiaomi_touch_dev_read(struct file *file, char __user *buf,
				     size_t count, loff_t *pos)
{
	return 0;
}

static ssize_t xiaomi_touch_dev_write(struct file *file,
				      const char __user *buf, size_t count,
				      loff_t *pos)
{
	return 0;
}

static __poll_t xiaomi_touch_dev_poll(struct file *file, poll_table *wait)
{
	return 0;
}

static long xiaomi_touch_dev_ioctl(struct file *file, unsigned int cmd,
				   unsigned long arg)
{
	int ret = 0;
	int buf[VALUE_TYPE_SIZE] = { 0 };
	struct xiaomi_touch_pdata *pdata = file->private_data;
	void __user *argp = (void __user *)arg;
	struct xiaomi_touch_interface *touch_data;
	struct xiaomi_touch *dev;
	int user_cmd = _IOC_NR(cmd);

	if (!pdata || !pdata->touch_data || !pdata->device)
		return -ENODEV;

	touch_data = pdata->touch_data;
	dev = pdata->device;

	if (copy_from_user(&buf, argp, sizeof(buf)))
		return -EFAULT;

	mutex_lock(&dev->mutex);
	switch (user_cmd) {
	case SET_CUR_VALUE:
		if (touch_data->setModeValue)
			buf[0] = touch_data->setModeValue(buf[0], buf[1]);
		else
			ret = -EOPNOTSUPP;
		break;
	case GET_CUR_VALUE:
	case GET_DEF_VALUE:
	case GET_MIN_VALUE:
	case GET_MAX_VALUE:
		if (touch_data->getModeValue)
			buf[0] = touch_data->getModeValue(buf[0], user_cmd);
		else
			ret = -EOPNOTSUPP;
		break;
	case RESET_MODE:
		if (touch_data->resetMode)
			buf[0] = touch_data->resetMode(buf[0]);
		else
			ret = -EOPNOTSUPP;
		break;
	case GET_MODE_VALUE:
		if (touch_data->getModeAll)
			ret = touch_data->getModeAll(buf[0], buf);
		else
			ret = -EOPNOTSUPP;
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&dev->mutex);

	if (ret < 0)
		return ret;

	if (copy_to_user(argp, &buf, sizeof(buf)))
		return -EFAULT;

	return 0;
}

static int xiaomi_touch_dev_release(struct inode *inode, struct file *file)
{
	return 0;
}

static const struct file_operations xiaomitouch_dev_fops = {
	.owner = THIS_MODULE,
	.open = xiaomi_touch_dev_open,
	.read = xiaomi_touch_dev_read,
	.write = xiaomi_touch_dev_write,
	.poll = xiaomi_touch_dev_poll,
	.unlocked_ioctl = xiaomi_touch_dev_ioctl,
	.compat_ioctl = xiaomi_touch_dev_ioctl,
	.release = xiaomi_touch_dev_release,
	.llseek = no_llseek,
};

static struct xiaomi_touch xiaomi_touch_dev = {
	.misc_dev = {
		.minor = MISC_DYNAMIC_MINOR,
		.name = "xiaomi-touch",
		.fops = &xiaomitouch_dev_fops,
	},
	.mutex = __MUTEX_INITIALIZER(xiaomi_touch_dev.mutex),
	.palm_mutex = __MUTEX_INITIALIZER(xiaomi_touch_dev.palm_mutex),
	.psensor_mutex = __MUTEX_INITIALIZER(xiaomi_touch_dev.psensor_mutex),
	.wait_queue = __WAIT_QUEUE_HEAD_INITIALIZER(xiaomi_touch_dev.wait_queue),
};

struct xiaomi_touch *xiaomi_touch_dev_get(int minor)
{
	if (xiaomi_touch_dev.misc_dev.minor == minor)
		return &xiaomi_touch_dev;
	return NULL;
}
EXPORT_SYMBOL_GPL(xiaomi_touch_dev_get);

struct class *get_xiaomi_touch_class(void)
{
	return xiaomi_touch_dev.class;
}
EXPORT_SYMBOL_GPL(get_xiaomi_touch_class);

struct device *get_xiaomi_touch_dev(void)
{
	return xiaomi_touch_dev.dev;
}
EXPORT_SYMBOL_GPL(get_xiaomi_touch_dev);

int xiaomitouch_register_modedata(struct xiaomi_touch_interface *data)
{
	struct xiaomi_touch_interface *touch_data;

	if (!data)
		return -EINVAL;

	if (!touch_pdata || !touch_pdata->touch_data)
		return -ENODEV;

	touch_data = touch_pdata->touch_data;

	mutex_lock(&xiaomi_touch_dev.mutex);
	touch_data->setModeValue = data->setModeValue;
	touch_data->getModeValue = data->getModeValue;
	touch_data->resetMode = data->resetMode;
	touch_data->getModeAll = data->getModeAll;
	touch_data->palm_sensor_read = data->palm_sensor_read;
	touch_data->palm_sensor_write = data->palm_sensor_write;
	mutex_unlock(&xiaomi_touch_dev.mutex);

	return 0;
}
EXPORT_SYMBOL_GPL(xiaomitouch_register_modedata);

int update_palm_sensor_value(int value)
{
	mutex_lock(&xiaomi_touch_dev.palm_mutex);
	if (!touch_pdata || !xiaomi_touch_dev.dev) {
		mutex_unlock(&xiaomi_touch_dev.palm_mutex);
		return -ENODEV;
	}

	if (value != touch_pdata->palm_value) {
		touch_pdata->palm_value = value;
		touch_pdata->palm_changed = true;
		sysfs_notify(&xiaomi_touch_dev.dev->kobj, NULL, "palm_sensor");
	}
	mutex_unlock(&xiaomi_touch_dev.palm_mutex);

	return 0;
}
EXPORT_SYMBOL_GPL(update_palm_sensor_value);

static ssize_t palm_sensor_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct xiaomi_touch_pdata *pdata = dev_get_drvdata(dev);

	pdata->palm_changed = false;
	return sysfs_emit(buf, "%d\n", pdata->palm_value);
}

static ssize_t palm_sensor_store(struct device *dev,
				 struct device_attribute *attr,
				 const char *buf, size_t count)
{
	unsigned int input;
	struct xiaomi_touch_pdata *pdata = dev_get_drvdata(dev);

	if (kstrtouint(buf, 10, &input))
		return -EINVAL;

	if (pdata->touch_data->palm_sensor_write)
		pdata->touch_data->palm_sensor_write(!!input);
	else
		pr_debug("%s: palm_sensor_write not implemented\n", __func__);

	return count;
}
static DEVICE_ATTR_RW(palm_sensor);

static struct attribute *touch_attr_group[] = {
	&dev_attr_palm_sensor.attr,
	NULL,
};

static const struct of_device_id xiaomi_touch_of_match[] = {
	{ .compatible = "xiaomi-touch", },
	{ },
};
MODULE_DEVICE_TABLE(of, xiaomi_touch_of_match);

static int xiaomi_touch_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct xiaomi_touch_pdata *pdata;
	int ret;

	pdata = devm_kzalloc(dev, sizeof(*pdata), GFP_KERNEL);
	if (!pdata)
		return -ENOMEM;

	ret = of_property_read_string(dev->of_node, "touch,name", &pdata->name);
	if (ret)
		pdata->name = "xiaomi-touch";

	pdata->touch_data = devm_kzalloc(dev, sizeof(*pdata->touch_data),
					 GFP_KERNEL);
	if (!pdata->touch_data)
		return -ENOMEM;

	ret = misc_register(&xiaomi_touch_dev.misc_dev);
	if (ret) {
		pr_err("%s: misc_register failed: %d\n", __func__, ret);
		return ret;
	}

	if (!xiaomi_touch_dev.class) {
		xiaomi_touch_dev.class = class_create("touch");
		if (IS_ERR(xiaomi_touch_dev.class)) {
			ret = PTR_ERR(xiaomi_touch_dev.class);
			xiaomi_touch_dev.class = NULL;
			goto err_misc;
		}
	}

	xiaomi_touch_dev.dev = device_create(xiaomi_touch_dev.class, NULL,
					     MKDEV(0, 'T'), pdata, "touch_dev");
	if (IS_ERR(xiaomi_touch_dev.dev)) {
		ret = PTR_ERR(xiaomi_touch_dev.dev);
		xiaomi_touch_dev.dev = NULL;
		goto err_class;
	}

	pdata->device = &xiaomi_touch_dev;
	touch_pdata = pdata;

	xiaomi_touch_dev.attrs.attrs = touch_attr_group;
	ret = sysfs_create_group(&xiaomi_touch_dev.dev->kobj,
				 &xiaomi_touch_dev.attrs);
	if (ret)
		goto err_device;

	return 0;

err_device:
	touch_pdata = NULL;
	device_destroy(xiaomi_touch_dev.class, MKDEV(0, 'T'));
	xiaomi_touch_dev.dev = NULL;
err_class:
	class_destroy(xiaomi_touch_dev.class);
	xiaomi_touch_dev.class = NULL;
err_misc:
	misc_deregister(&xiaomi_touch_dev.misc_dev);
	return ret;
}

static int xiaomi_touch_remove(struct platform_device *pdev)
{
	if (xiaomi_touch_dev.dev) {
		sysfs_remove_group(&xiaomi_touch_dev.dev->kobj,
				   &xiaomi_touch_dev.attrs);
		device_destroy(xiaomi_touch_dev.class, MKDEV(0, 'T'));
		xiaomi_touch_dev.dev = NULL;
	}
	if (xiaomi_touch_dev.class) {
		class_destroy(xiaomi_touch_dev.class);
		xiaomi_touch_dev.class = NULL;
	}
	misc_deregister(&xiaomi_touch_dev.misc_dev);
	touch_pdata = NULL;
	return 0;
}

static struct platform_driver xiaomi_touch_device_driver = {
	.probe = xiaomi_touch_probe,
	.remove = xiaomi_touch_remove,
	.driver = {
		.name = "xiaomi-touch",
		.of_match_table = xiaomi_touch_of_match,
	},
};

static int __init xiaomi_touch_init(void)
{
	return platform_driver_register(&xiaomi_touch_device_driver);
}

static void __exit xiaomi_touch_exit(void)
{
	platform_driver_unregister(&xiaomi_touch_device_driver);
}

subsys_initcall(xiaomi_touch_init);
module_exit(xiaomi_touch_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Xiaomi Touch Feature Driver");
