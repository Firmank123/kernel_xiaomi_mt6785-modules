/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __LCT_TP_GRIP_AREA_H__
#define __LCT_TP_GRIP_AREA_H__

typedef int (*get_screen_angle_callback)(void);
typedef int (*set_screen_angle_callback)(int angle);

#if IS_ENABLED(CONFIG_LCT_TP_GRIP_AREA)
int init_lct_tp_grip_area(set_screen_angle_callback set_fun,
			  get_screen_angle_callback get_fun);
void uninit_lct_tp_grip_area(void);
int set_tp_grip_area_angle(int screen_angle);
int get_tp_grip_area_angle(void);
#else
static inline int init_lct_tp_grip_area(set_screen_angle_callback set_fun,
					get_screen_angle_callback get_fun)
{
	return 0;
}

static inline void uninit_lct_tp_grip_area(void)
{
}

static inline int set_tp_grip_area_angle(int screen_angle)
{
	return 0;
}

static inline int get_tp_grip_area_angle(void)
{
	return 0;
}
#endif

#endif /* __LCT_TP_GRIP_AREA_H__ */
