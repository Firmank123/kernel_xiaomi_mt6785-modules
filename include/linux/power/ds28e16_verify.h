/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _DS28E16_VERIFY_H_
#define _DS28E16_VERIFY_H_

#include <linux/errno.h>
#include <linux/types.h>

#if IS_ENABLED(CONFIG_BATT_VERIFY_BY_DS28E16)
int ds28e16_get_chip_ok(void);
int ds28e16_read_page0_data(unsigned char *buf, size_t len);
#else
static inline int ds28e16_get_chip_ok(void)
{
	return -ENODEV;
}
static inline int ds28e16_read_page0_data(unsigned char *buf, size_t len)
{
	return -ENODEV;
}
#endif

#endif /* _DS28E16_VERIFY_H_ */
