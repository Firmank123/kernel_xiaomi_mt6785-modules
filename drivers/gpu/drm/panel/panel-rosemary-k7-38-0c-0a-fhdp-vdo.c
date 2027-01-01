// SPDX-License-Identifier: GPL-2.0
/*
 * DRM/MIPI-DSI panel driver for Xiaomi Redmi Note 10S / POCO M5s (rosemary)
 * Supports all three AMOLED VDO DSI panel variants:
 * - Samsung S6E8FC0 (dsi_panel_k7_38_0c_0a_fhdp_video)
 * - Visionox RM692xx (dsi_panel_k7_44_06_0b_fhdp_video)
 * - Visionox VTDR (dsi_panel_k7_44_0e_0b_fhdp_video)
 *
 * Timings, regulator sequencing, and DCS initialization sequences derived from
 * Xiaomi MT6785 vendor LCM drivers and mt6785-linux panel-samsung-s6e8fc0.
 */

#include <drm/drm_connector.h>
#include <drm/drm_device.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/regulator/consumer.h>
#include <linux/stddef.h>
#include <video/mipi_display.h>

#define CONFIG_MTK_PANEL_EXT
#include "../mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#include "../mediatek/mediatek_v2/mtk_panel_ext.h"

struct rosemary_tag_videolfb {
	u64 fb_base;
	u32 islcmfound;
	u32 fps;
	u32 vram;
	char lcmname[1];
};

#define ROSEMARY_HACT	1080
#define ROSEMARY_VACT	2400

struct rosemary_panel;

struct rosemary_panel_desc {
	const char *name;
	const char *lcm_name;
	unsigned long mode_flags;
	struct drm_display_mode mode;
	struct mtk_panel_params ext_params;
	int (*power_on)(struct rosemary_panel *ctx);
	void (*power_off)(struct rosemary_panel *ctx);
	void (*panel_init)(struct rosemary_panel *ctx);
	void (*panel_unprepare)(struct rosemary_panel *ctx);
};

struct rosemary_panel {
	struct device *dev;
	struct drm_panel panel;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data supplies[2];
	const struct rosemary_panel_desc *desc;
	struct mtk_panel_params ext_params;
	bool prepared;
	bool enabled;
	int error;
};

static inline struct rosemary_panel *panel_to_rosemary(struct drm_panel *panel)
{
	return container_of(panel, struct rosemary_panel, panel);
}

static void rosemary_dcs_write(struct rosemary_panel *ctx,
			       const void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;

	if (ctx->error < 0)
		return;

	ret = mipi_dsi_dcs_write_buffer(dsi, data, len);
	if (ret < 0) {
		dev_err(ctx->dev, "error %zd writing dcs seq: %*ph\n",
			ret, (int)min_t(size_t, len, 8), data);
		ctx->error = ret;
	}
}

#define rosemary_dcs_write_seq_static(ctx, seq...) \
	do { \
		static const u8 d[] = { seq }; \
		rosemary_dcs_write(ctx, d, ARRAY_SIZE(d)); \
	} while (0)

static int rosemary_power_on_vci_first(struct rosemary_panel *ctx,
				       unsigned long vci_delay_us,
				       unsigned int post_delay_ms)
{
	int ret;

	/* VDDI 1.8V (GPIO 14) must precede AVDD/ELVDD 3.0V (GPIO 127) */
	ret = regulator_enable(ctx->supplies[0].consumer);
	if (ret < 0) {
		dev_err(ctx->dev, "failed to enable vci: %d\n", ret);
		return ret;
	}
	if (vci_delay_us)
		usleep_range(vci_delay_us, vci_delay_us + 1000);

	ret = regulator_enable(ctx->supplies[1].consumer);
	if (ret < 0) {
		dev_err(ctx->dev, "failed to enable vdd: %d\n", ret);
		regulator_disable(ctx->supplies[0].consumer);
		return ret;
	}

	if (post_delay_ms)
		msleep(post_delay_ms);

	return 0;
}

static int rosemary_s6e8fc0_power_on(struct rosemary_panel *ctx)
{
	return rosemary_power_on_vci_first(ctx, 1000, 0);
}

static int rosemary_k7_44_06_0b_power_on(struct rosemary_panel *ctx)
{
	return rosemary_power_on_vci_first(ctx, 0, 10);
}

static int rosemary_k7_44_0e_0b_power_on(struct rosemary_panel *ctx)
{
	return rosemary_power_on_vci_first(ctx, 2000, 10);
}

static void rosemary_power_off(struct rosemary_panel *ctx)
{
	/* Reverse power-down order: AVDD/ELVDD first, then VDDI */
	regulator_disable(ctx->supplies[1].consumer);
	usleep_range(1000, 2000);
	regulator_disable(ctx->supplies[0].consumer);
}

static void rosemary_k7_44_power_off(struct rosemary_panel *ctx)
{
	msleep(5);
	regulator_disable(ctx->supplies[1].consumer);
	msleep(5);
	regulator_disable(ctx->supplies[0].consumer);
	msleep(5);
}

static void rosemary_s6e8fc0_init(struct rosemary_panel *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);

	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	msleep(20);

	rosemary_dcs_write_seq_static(ctx, 0xfc, 0x5a, 0x5a);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x03, 0xed);
	rosemary_dcs_write_seq_static(ctx, 0xed,
				      0x40, 0x04, 0x08, 0xa8, 0x84, 0x4a, 0x73,
				      0x02, 0x0a);
	rosemary_dcs_write_seq_static(ctx, 0xfc, 0x5a, 0x5a);
	rosemary_dcs_write_seq_static(ctx, 0xed, 0x01, 0xcd, 0x00);
	rosemary_dcs_write_seq_static(ctx, 0xe1, 0x93);
	rosemary_dcs_write_seq_static(ctx, 0xfc, 0xa5, 0xa5);

	/* OFC setting (91.8 MHz) */
	rosemary_dcs_write_seq_static(ctx, 0xdf,
				      0x09, 0x30, 0x95, 0x43, 0x34, 0x05, 0x00,
				      0x27, 0x00, 0x2e, 0x4f, 0x7a, 0x77, 0x10,
				      0x3d, 0x73, 0x00, 0xff, 0x01, 0x8b, 0x08);
	rosemary_dcs_write_seq_static(ctx, 0xfc, 0xa5, 0xa5);

	rosemary_dcs_write_seq_static(ctx, 0xf0, 0x5a, 0x5a);
	rosemary_dcs_write_seq_static(ctx, 0xb3, 0x11, 0x4b);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x03);
	rosemary_dcs_write_seq_static(ctx, 0xcd, 0x04);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x04, 0xb3);
	rosemary_dcs_write_seq_static(ctx, 0xb3, 0xc0);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x06, 0xb3);
	rosemary_dcs_write_seq_static(ctx, 0xb3, 0x10);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x05, 0xb3);
	rosemary_dcs_write_seq_static(ctx, 0xb3, 0x93);

	/* CRC / sRGB and P3 gamma tables */
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0x5a, 0x5a);
	rosemary_dcs_write_seq_static(ctx, 0x80, 0x80);
	rosemary_dcs_write_seq_static(ctx, 0xb1, 0x01);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x01, 0xb1);
	rosemary_dcs_write_seq_static(ctx, 0xb1,
				      0xa7, 0x02, 0x05, 0x34, 0xcf, 0x14, 0x09,
				      0x04, 0xae, 0x46, 0xeb, 0xd0, 0xc7, 0x06,
				      0xc1, 0xe6, 0xe2, 0x1d, 0xff, 0xfa, 0xe1);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x16, 0xb1);
	rosemary_dcs_write_seq_static(ctx, 0xb1,
				      0xd9, 0x00, 0x00, 0x06, 0xcf, 0x02, 0x09,
				      0x03, 0xc6, 0x10, 0xf4, 0xd9, 0xfd, 0x00,
				      0xe0, 0xe8, 0xe1, 0x03, 0xff, 0xff, 0xff);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x55, 0xb1);
	rosemary_dcs_write_seq_static(ctx, 0xb1, 0x80);
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xa5, 0xa5);

	/* TE on (vsync only) and BCTRL brightness control on */
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_TEAR_ON, 0x00);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_WRITE_CONTROL_DISPLAY, 0x20);
	msleep(100);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_ON);
}

static void rosemary_k7_44_06_0b_init(struct rosemary_panel *ctx)
{
	/* GPIO_ACTIVE_LOW: 1 = physical LOW, 0 = physical HIGH */
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);

	rosemary_dcs_write_seq_static(ctx, 0xfe, 0xb0);
	rosemary_dcs_write_seq_static(ctx, 0x6d, 0x5f);
	rosemary_dcs_write_seq_static(ctx, 0xfe, 0x40);
	rosemary_dcs_write_seq_static(ctx, 0x9a, 0x00);
	rosemary_dcs_write_seq_static(ctx, 0xfe, 0x00);
	rosemary_dcs_write_seq_static(ctx, 0x5e, 0x01);
	rosemary_dcs_write_seq_static(ctx, 0xc2, 0x03);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_TEAR_ON, 0x00);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
				      0x07, 0xff);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	msleep(100);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_ON);
}

static void rosemary_k7_44_0e_0b_init(struct rosemary_panel *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	msleep(20);

	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xaa, 0x18);
	rosemary_dcs_write_seq_static(ctx, 0xb0, 0x00);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_TEAR_ON, 0x00);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_WRITE_CONTROL_DISPLAY, 0x20);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
				      0x07, 0xff);
	rosemary_dcs_write_seq_static(ctx, 0x6f, 0x01);
	rosemary_dcs_write_seq_static(ctx, 0x59, 0x09);
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xaa, 0x10);
	rosemary_dcs_write_seq_static(ctx, 0xea, 0x30, 0x00);
	rosemary_dcs_write_seq_static(ctx, 0x65, 0x0a);
	rosemary_dcs_write_seq_static(ctx, 0xd0, 0x32);
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xaa, 0x11);
	rosemary_dcs_write_seq_static(ctx, 0xc3, 0x00, 0x08);
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xaa, 0x15);
	rosemary_dcs_write_seq_static(ctx, 0x65, 0x05);
	rosemary_dcs_write_seq_static(ctx, 0xbe, 0x00);
	rosemary_dcs_write_seq_static(ctx, 0xf0, 0xaa, 0x00);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	msleep(120);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_ON);
}

static void rosemary_s6e8fc0_unprepare(struct rosemary_panel *ctx)
{
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_OFF);
	usleep_range(10000, 20000);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_ENTER_SLEEP_MODE);
	msleep(150);
}

static void rosemary_k7_44_unprepare(struct rosemary_panel *ctx)
{
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_OFF);
	msleep(10);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_ENTER_SLEEP_MODE);
	msleep(90);
}

static int rosemary_disable(struct drm_panel *panel)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);

	if (!ctx->enabled)
		return 0;

	ctx->enabled = false;
	return 0;
}

static int rosemary_unprepare(struct drm_panel *panel)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);

	if (!ctx->prepared)
		return 0;

	ctx->desc->panel_unprepare(ctx);

	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	ctx->desc->power_off(ctx);

	ctx->error = 0;
	ctx->prepared = false;

	return 0;
}

static int rosemary_prepare(struct drm_panel *panel)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);
	int ret;

	if (ctx->prepared)
		return 0;

	ret = ctx->desc->power_on(ctx);
	if (ret < 0)
		return ret;

	ctx->error = 0;
	ctx->desc->panel_init(ctx);
	ret = ctx->error;
	if (ret < 0) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		ctx->desc->power_off(ctx);
		return ret;
	}

	ctx->prepared = true;
	mtk_panel_tch_rst(panel);

	return 0;
}

static int rosemary_enable(struct drm_panel *panel)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);

	if (ctx->enabled)
		return 0;

	ctx->enabled = true;
	return 0;
}

#define ROSEMARY_DISP_MODE(_hfp, _hsa, _hbp, _vfp, _vsa, _vbp, _wmm, _hmm) \
{ \
	.clock = (ROSEMARY_HACT + (_hfp) + (_hsa) + (_hbp)) * \
		 (ROSEMARY_VACT + (_vfp) + (_vsa) + (_vbp)) * 60 / 1000, \
	.hdisplay = ROSEMARY_HACT, \
	.hsync_start = ROSEMARY_HACT + (_hfp), \
	.hsync_end = ROSEMARY_HACT + (_hfp) + (_hsa), \
	.htotal = ROSEMARY_HACT + (_hfp) + (_hsa) + (_hbp), \
	.vdisplay = ROSEMARY_VACT, \
	.vsync_start = ROSEMARY_VACT + (_vfp), \
	.vsync_end = ROSEMARY_VACT + (_vfp) + (_vsa), \
	.vtotal = ROSEMARY_VACT + (_vfp) + (_vsa) + (_vbp), \
	.width_mm = (_wmm), \
	.height_mm = (_hmm), \
}

#define ROSEMARY_EXT_PARAMS(_pll_clk, _wum, _hum, _cust_esd, _esd_cmd, _esd_val) \
{ \
	.pll_clk = (_pll_clk), \
	.data_rate = (_pll_clk) * 2, \
	.cust_esd_check = (_cust_esd), \
	.esd_check_enable = 1, \
	.lcm_esd_check_table[0] = { \
		.cmd = (_esd_cmd), \
		.count = 1, \
		.para_list[0] = (_esd_val), \
	}, \
	.physical_width_um = (_wum), \
	.physical_height_um = (_hum), \
	.output_mode = MTK_PANEL_SINGLE_PORT, \
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3, \
	.min_luminance = 2, \
	.average_luminance = 450, \
	.max_luminance = 1100, \
}

static const struct rosemary_panel_desc rosemary_k7_38_0c_0a_desc = {
	.name = "Samsung S6E8FC0 k7-38-0c-0a",
	.lcm_name = "dsi_panel_k7_38_0c_0a_fhdp_video",
	.mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
		      MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS,
	.mode = ROSEMARY_DISP_MODE(48, 14, 22, 21, 2, 9, 67, 149),
	.ext_params = ROSEMARY_EXT_PARAMS(549, 67000, 149000, 0, 0x0a, 0x9c),
	.power_on = rosemary_s6e8fc0_power_on,
	.power_off = rosemary_power_off,
	.panel_init = rosemary_s6e8fc0_init,
	.panel_unprepare = rosemary_s6e8fc0_unprepare,
};

static const struct rosemary_panel_desc rosemary_k7_44_06_0b_desc = {
	.name = "Visionox k7-44-06-0b",
	.lcm_name = "dsi_panel_k7_44_06_0b_fhdp_video",
	.mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
		      MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS,
	.mode = ROSEMARY_DISP_MODE(40, 2, 40, 16, 4, 12, 71, 153),
	.ext_params = ROSEMARY_EXT_PARAMS(552, 71000, 153000, 0, 0x0a, 0x9c),
	.power_on = rosemary_k7_44_06_0b_power_on,
	.power_off = rosemary_k7_44_power_off,
	.panel_init = rosemary_k7_44_06_0b_init,
	.panel_unprepare = rosemary_k7_44_unprepare,
};

static const struct rosemary_panel_desc rosemary_k7_44_0e_0b_desc = {
	.name = "Visionox k7-44-0e-0b",
	.lcm_name = "dsi_panel_k7_44_0e_0b_fhdp_video",
	.mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
		      MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS,
	.mode = ROSEMARY_DISP_MODE(50, 10, 50, 16, 4, 12, 71, 153),
	.ext_params = ROSEMARY_EXT_PARAMS(520, 71000, 153000, 0, 0x0a, 0x9c),
	.power_on = rosemary_k7_44_0e_0b_power_on,
	.power_off = rosemary_k7_44_power_off,
	.panel_init = rosemary_k7_44_0e_0b_init,
	.panel_unprepare = rosemary_k7_44_unprepare,
};

static const struct rosemary_panel_desc * const rosemary_panel_variants[] = {
	&rosemary_k7_38_0c_0a_desc,
	&rosemary_k7_44_06_0b_desc,
	&rosemary_k7_44_0e_0b_desc,
};

static const struct rosemary_panel_desc *
rosemary_match_lcm_name(const char *name)
{
	size_t i;

	if (!name || !name[0])
		return NULL;

	for (i = 0; i < ARRAY_SIZE(rosemary_panel_variants); i++) {
		if (strstr(name, rosemary_panel_variants[i]->lcm_name))
			return rosemary_panel_variants[i];
	}

	return NULL;
}

static const struct rosemary_panel_desc *
rosemary_detect_panel_desc(struct device *dev)
{
	const struct rosemary_panel_desc *desc;
	struct device_node *chosen;
	const char *lcmname = NULL;
	const struct rosemary_tag_videolfb *videolfb_tag;
	int size = 0;

	desc = of_device_get_match_data(dev);
	if (desc)
		return desc;

	chosen = of_find_node_by_path("/chosen");
	if (chosen) {
		videolfb_tag = of_get_property(chosen, "atag,videolfb", &size);
		if (videolfb_tag &&
		    size > (int)offsetof(struct rosemary_tag_videolfb, lcmname)) {
			char buf[128];
			size_t max_len = min_t(size_t,
					       size - offsetof(struct rosemary_tag_videolfb, lcmname),
					       sizeof(buf) - 1);

			memcpy(buf, videolfb_tag->lcmname, max_len);
			buf[max_len] = '\0';
			desc = rosemary_match_lcm_name(buf);
			if (desc) {
				of_node_put(chosen);
				return desc;
			}
		}

		if (!of_property_read_string(chosen, "atag,videolfb-lcmname",
					     &lcmname)) {
			desc = rosemary_match_lcm_name(lcmname);
			if (desc) {
				of_node_put(chosen);
				return desc;
			}
		}

		of_node_put(chosen);
	}

	return &rosemary_k7_38_0c_0a_desc;
}

static int rosemary_ext_reset(struct drm_panel *panel, int on)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);

	/*
	 * DT uses GPIO_ACTIVE_LOW on reset-gpios, whereas mtk_panel_funcs.reset
	 * passes physical level (1 = high/inactive, 0 = low/asserted).
	 */
	gpiod_set_value_cansleep(ctx->reset_gpio, !on);
	return 0;
}

static int rosemary_setbacklight_cmdq(void *dsi, dcs_write_gce cb,
				      void *handle, unsigned int level)
{
	char bl_tb0[] = { MIPI_DCS_SET_DISPLAY_BRIGHTNESS, 0x03, 0xff };

	if (!cb)
		return -EINVAL;

	if (level > 2047)
		level = 2047;

	bl_tb0[1] = (level >> 8) & 0x07;
	bl_tb0[2] = level & 0xff;

	cb(dsi, handle, bl_tb0, ARRAY_SIZE(bl_tb0));
	return 0;
}

static int rosemary_get_virtual_height(void)
{
	return ROSEMARY_VACT;
}

static int rosemary_get_virtual_width(void)
{
	return ROSEMARY_HACT;
}

static struct mtk_panel_funcs ext_funcs = {
	.reset = rosemary_ext_reset,
	.set_backlight_cmdq = rosemary_setbacklight_cmdq,
	.get_virtual_heigh = rosemary_get_virtual_height,
	.get_virtual_width = rosemary_get_virtual_width,
};

static int rosemary_get_modes(struct drm_panel *panel,
			      struct drm_connector *connector)
{
	struct rosemary_panel *ctx = panel_to_rosemary(panel);
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ctx->desc->mode);
	if (!mode) {
		dev_err(connector->dev->dev, "failed to add mode %ux%u@60\n",
			ctx->desc->mode.hdisplay,
			ctx->desc->mode.vdisplay);
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = ctx->desc->mode.width_mm;
	connector->display_info.height_mm = ctx->desc->mode.height_mm;

	return 1;
}

static const struct drm_panel_funcs rosemary_drm_funcs = {
	.disable = rosemary_disable,
	.unprepare = rosemary_unprepare,
	.prepare = rosemary_prepare,
	.enable = rosemary_enable,
	.get_modes = rosemary_get_modes,
};

static int rosemary_panel_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct rosemary_panel *ctx;
	int ret;

#if LINUX_VERSION_CODE < KERNEL_VERSION(7, 3, 0)
	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
#else
	ctx = devm_drm_panel_alloc(dev, struct rosemary_panel, panel,
				   &rosemary_drm_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);
#endif

	mipi_dsi_set_drvdata(dsi, ctx);

	ctx->dev = dev;
	ctx->desc = rosemary_detect_panel_desc(dev);
	ctx->ext_params = ctx->desc->ext_params;

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = ctx->desc->mode_flags;

	ctx->supplies[0].supply = "vci";
	ctx->supplies[1].supply = "vdd";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ctx->supplies),
				      ctx->supplies);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to get panel regulators\n");

	/*
	 * LK already enabled vci/vdd and released reset before handing off the
	 * active splash; acquire logical reset deasserted (0 = pin high) and keep
	 * regulator use counts balanced against future unprepare().
	 */
	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "failed to get reset-gpios\n");

	ret = ctx->desc->power_on(ctx);
	if (ret < 0)
		return ret;

	ctx->prepared = true;
	ctx->enabled = true;

#if LINUX_VERSION_CODE < KERNEL_VERSION(7, 3, 0)
	drm_panel_init(&ctx->panel, dev, &rosemary_drm_funcs,
		       DRM_MODE_CONNECTOR_DSI);
#endif
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		ctx->desc->power_off(ctx);
		return ret;
	}

	mtk_panel_tch_handle_reg(&ctx->panel);
	ret = mtk_panel_ext_create(dev, &ctx->ext_params, &ext_funcs, &ctx->panel);
	if (ret < 0) {
		mipi_dsi_detach(dsi);
		drm_panel_remove(&ctx->panel);
		ctx->desc->power_off(ctx);
		return ret;
	}

	dev_info(dev, "%s AMOLED panel probed\n", ctx->desc->name);
	return 0;
}

static void rosemary_panel_remove(struct mipi_dsi_device *dsi)
{
	struct rosemary_panel *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);

	if (ext_ctx) {
		mtk_panel_detach(ext_ctx);
		mtk_panel_remove(ext_ctx);
	}

	if (ctx->prepared) {
		ctx->desc->power_off(ctx);
		ctx->prepared = false;
	}
}

static const struct of_device_id rosemary_panel_of_match[] = {
	{ .compatible = "samsung,s6e8fc0-k7-38-0c-0a", .data = NULL },
	{ .compatible = "xiaomi,rosemary-s6e8fc0", .data = NULL },
	{ .compatible = "visionox,k7-44-06-0b", .data = &rosemary_k7_44_06_0b_desc },
	{ .compatible = "visionox,k7-44-0e-0b", .data = &rosemary_k7_44_0e_0b_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, rosemary_panel_of_match);

static struct mipi_dsi_driver rosemary_panel_driver = {
	.probe = rosemary_panel_probe,
	.remove = rosemary_panel_remove,
	.driver = {
		.name = "panel-rosemary-k7-38-0c-0a-fhdp-vdo",
		.of_match_table = rosemary_panel_of_match,
	},
};
module_mipi_dsi_driver(rosemary_panel_driver);

MODULE_AUTHOR("Kamil Gołda <kamil.golda@protonmail.com>");
MODULE_AUTHOR("Yedaya Katsman <yedaya.ka@gmail.com>");
MODULE_DESCRIPTION("Xiaomi rosemary AMOLED VDO DSI Panel Driver");
MODULE_LICENSE("GPL");
