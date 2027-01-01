/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _ROSEMARY_73_COMPAT_H
#define _ROSEMARY_73_COMPAT_H

#include <linux/version.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(7, 3, 0)
#ifdef __KERNEL__
#include <linux/types.h>

/*
 * Linux 7.3 removed strncpy(). Declare only the minimal primitives so this
 * force-included header never pulls in <linux/printk.h> before a driver's
 * own `#define pr_fmt(...)`.
 */
extern __kernel_size_t strnlen(const char *s, __kernel_size_t count);
extern void *memcpy(void *dest, const void *src, __kernel_size_t n);
extern void *memset(void *s, int c, __kernel_size_t n);

static inline char *rosemary_strncpy(char *dest, const char *src, size_t count)
{
	size_t length = strnlen(src, count);

	memcpy(dest, src, length);
	if (length < count)
		memset(dest + length, 0, count - length);
	return dest;
}
#define strncpy rosemary_strncpy

/* Removed legacy aliases / helpers in Linux 6.8 - 7.3 */
#define strlcpy strscpy
#define del_timer timer_delete
#define del_timer_sync timer_delete_sync
#define from_timer timer_container_of
#define asoc_rtd_to_cpu snd_soc_rtd_to_cpu
#define asoc_rtd_to_codec snd_soc_rtd_to_codec
#define dapm_kcontrol_get_value snd_soc_dapm_kcontrol_get_value

#endif /* __KERNEL__ */
#endif /* >= 7.3.0 */

#endif /* _ROSEMARY_73_COMPAT_H */
