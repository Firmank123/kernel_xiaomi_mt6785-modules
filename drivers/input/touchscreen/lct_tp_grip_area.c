// SPDX-License-Identifier: GPL-2.0
/*
 * Longcheer /proc/tp_grip_area bridge
 */

#include <linux/input/lct_tp_grip_area.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define TP_GRIP_AREA_NAME "tp_grip_area"

struct lct_tp_grip {
	int screen_angle;
	struct proc_dir_entry *proc_entry;
	set_screen_angle_callback set_angle_cb;
	get_screen_angle_callback get_angle_cb;
};

static struct lct_tp_grip *lct_tp_p;

static int lct_proc_tp_grip_area_open(struct inode *node, struct file *file)
{
	return 0;
}

static ssize_t lct_proc_tp_grip_area_read(struct file *file, char __user *buf,
					  size_t size, loff_t *ppos)
{
	char out[16];
	int len;
	int ret;

	if (!lct_tp_p)
		return -ENODEV;

	if (*ppos > 0)
		return 0;

	if (lct_tp_p->get_angle_cb) {
		ret = lct_tp_p->get_angle_cb();
		if (ret < 0)
			return ret;
		lct_tp_p->screen_angle = ret;
	}

	len = scnprintf(out, sizeof(out), "%d\n", lct_tp_p->screen_angle);
	return simple_read_from_buffer(buf, size, ppos, out, len);
}

static ssize_t lct_proc_tp_grip_area_write(struct file *file,
					   const char __user *buf,
					   size_t size, loff_t *ppos)
{
	char cmd[16];
	int angle;
	int ret;

	if (!lct_tp_p)
		return -ENODEV;

	if (size == 0 || size >= sizeof(cmd))
		return -EINVAL;

	if (copy_from_user(cmd, buf, size))
		return -EFAULT;
	cmd[size] = '\0';

	if (kstrtoint(strim(cmd), 10, &angle))
		return -EINVAL;

	if (angle < 0 || angle > 360)
		return -EINVAL;

	if (!lct_tp_p->set_angle_cb)
		return -EOPNOTSUPP;

	ret = lct_tp_p->set_angle_cb(angle);
	if (ret < 0)
		return ret;

	lct_tp_p->screen_angle = angle;
	return size;
}

static const struct proc_ops lct_proc_tp_grip_area_ops = {
	.proc_open = lct_proc_tp_grip_area_open,
	.proc_read = lct_proc_tp_grip_area_read,
	.proc_write = lct_proc_tp_grip_area_write,
};

int init_lct_tp_grip_area(set_screen_angle_callback set_fun,
			  get_screen_angle_callback get_fun)
{
	if (!set_fun)
		return -EINVAL;

	if (lct_tp_p) {
		lct_tp_p->set_angle_cb = set_fun;
		lct_tp_p->get_angle_cb = get_fun;
		return 0;
	}

	lct_tp_p = kzalloc(sizeof(*lct_tp_p), GFP_KERNEL);
	if (!lct_tp_p)
		return -ENOMEM;

	lct_tp_p->set_angle_cb = set_fun;
	lct_tp_p->get_angle_cb = get_fun;
	lct_tp_p->proc_entry = proc_create_data(TP_GRIP_AREA_NAME, 0666, NULL,
						&lct_proc_tp_grip_area_ops, NULL);
	if (!lct_tp_p->proc_entry) {
		kfree(lct_tp_p);
		lct_tp_p = NULL;
		return -ENOMEM;
	}

	return 0;
}
EXPORT_SYMBOL(init_lct_tp_grip_area);

void uninit_lct_tp_grip_area(void)
{
	if (!lct_tp_p)
		return;

	if (lct_tp_p->proc_entry) {
		remove_proc_entry(TP_GRIP_AREA_NAME, NULL);
		lct_tp_p->proc_entry = NULL;
	}

	kfree(lct_tp_p);
	lct_tp_p = NULL;
}
EXPORT_SYMBOL(uninit_lct_tp_grip_area);

int set_tp_grip_area_angle(int screen_angle)
{
	if (!lct_tp_p)
		return -ENODEV;

	lct_tp_p->screen_angle = screen_angle;
	return 0;
}
EXPORT_SYMBOL(set_tp_grip_area_angle);

int get_tp_grip_area_angle(void)
{
	if (!lct_tp_p)
		return -ENODEV;

	return lct_tp_p->screen_angle;
}
EXPORT_SYMBOL(get_tp_grip_area_angle);

MODULE_DESCRIPTION("Touchpad Grip Area Driver");
MODULE_LICENSE("GPL");
