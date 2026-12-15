// SPDX-License-Identifier: GPL-2.0

/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/sysfs.h>

#include <apu_dvfs.h>



static ssize_t dvfs_req_vvpu_opp_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	apu_dvfs_update_vvpu_opp(APU_DVFS_VOTER_SYSFS1, val);

	return count;
}
static DEVICE_ATTR(dvfs_req_vvpu_opp, 0200,
		NULL, dvfs_req_vvpu_opp_store);

static ssize_t dvfs_req_vvpu2_opp_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	apu_dvfs_update_vvpu_opp(APU_DVFS_VOTER_SYSFS2, val);

	return count;
}
static DEVICE_ATTR(dvfs_req_vvpu2_opp, 0200,
		NULL, dvfs_req_vvpu2_opp_store);


static ssize_t dvfs_dump_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	char *p = buf;

	p = apu_dvfs_dump_reg(p);

	return p - buf;
}

static DEVICE_ATTR(dvfs_dump, 0444, dvfs_dump_show, NULL);


static struct attribute *apu_dvfs_attrs[] = {

	&dev_attr_dvfs_req_vvpu_opp.attr,
	&dev_attr_dvfs_req_vvpu2_opp.attr,
	&dev_attr_dvfs_dump.attr,

	NULL,
};

static struct attribute_group apu_dvfs_attr_group = {
	.name = "apu_dvfs",
	.attrs = apu_dvfs_attrs,
};

int apu_dvfs_add_interface(struct device *dev)
{
	return sysfs_create_group(&dev->kobj, &apu_dvfs_attr_group);
}

void apu_dvfs_remove_interface(struct device *dev)
{
	sysfs_remove_group(&dev->kobj, &apu_dvfs_attr_group);
}
