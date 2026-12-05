// SPDX-License-Identifier: GPL-2.0
/*
 * DRM/MIPI-DSI panel driver for Xiaomi Redmi Note 10S / POCO M5s (rosemary)
 * Samsung S6E8FC0 AMOLED panel (dsi_panel_k7_38_0c_0a_fhdp_video).
 *
 * Timings, regulator sequencing, and DCS initialization sequence derived from
 * Xiaomi MT6785 vendor LCM driver (dsi_panel_k7_38_0c_0a_fhdp_video.c) and
 * Kamil Gołda / Yedaya Katsman's mt6785-linux panel-samsung-s6e8fc0 driver.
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
#include <linux/regulator/consumer.h>
#include <video/mipi_display.h>

#define CONFIG_MTK_PANEL_EXT
#include "../mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#include "../mediatek/mediatek_v2/mtk_panel_ext.h"

#define ROSEMARY_HACT	1080
#define ROSEMARY_HFP	48
#define ROSEMARY_HSA	14
#define ROSEMARY_HBP	22
#define ROSEMARY_VACT	2400
#define ROSEMARY_VFP	21
#define ROSEMARY_VSA	2
#define ROSEMARY_VBP	9

struct rosemary_s6e8fc0 {
	struct device *dev;
	struct drm_panel panel;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data supplies[2];
	bool prepared;
	bool enabled;
	int error;
};

static inline struct rosemary_s6e8fc0 *panel_to_rosemary(struct drm_panel *panel)
{
	return container_of(panel, struct rosemary_s6e8fc0, panel);
}

static void rosemary_dcs_write(struct rosemary_s6e8fc0 *ctx,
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

static int rosemary_power_on(struct rosemary_s6e8fc0 *ctx)
{
	int ret;

	/* VDDI 1.8V (GPIO 14) must precede AVDD/ELVDD 3.0V (GPIO 127) by 1 ms */
	ret = regulator_enable(ctx->supplies[0].consumer);
	if (ret < 0) {
		dev_err(ctx->dev, "failed to enable vci: %d\n", ret);
		return ret;
	}
	usleep_range(1000, 2000);

	ret = regulator_enable(ctx->supplies[1].consumer);
	if (ret < 0) {
		dev_err(ctx->dev, "failed to enable vdd: %d\n", ret);
		regulator_disable(ctx->supplies[0].consumer);
		return ret;
	}

	return 0;
}

static void rosemary_power_off(struct rosemary_s6e8fc0 *ctx)
{
	/* Reverse power-down order: AVDD/ELVDD first, then VDDI */
	regulator_disable(ctx->supplies[1].consumer);
	usleep_range(1000, 2000);
	regulator_disable(ctx->supplies[0].consumer);
}

static void rosemary_panel_reset(struct rosemary_s6e8fc0 *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);
}

static void rosemary_panel_init(struct rosemary_s6e8fc0 *ctx)
{
	rosemary_panel_reset(ctx);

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

static int rosemary_disable(struct drm_panel *panel)
{
	struct rosemary_s6e8fc0 *ctx = panel_to_rosemary(panel);

	if (!ctx->enabled)
		return 0;

	ctx->enabled = false;
	return 0;
}

static int rosemary_unprepare(struct drm_panel *panel)
{
	struct rosemary_s6e8fc0 *ctx = panel_to_rosemary(panel);

	if (!ctx->prepared)
		return 0;

	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_SET_DISPLAY_OFF);
	usleep_range(10000, 20000);
	rosemary_dcs_write_seq_static(ctx, MIPI_DCS_ENTER_SLEEP_MODE);
	msleep(150);

	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	rosemary_power_off(ctx);

	ctx->error = 0;
	ctx->prepared = false;

	return 0;
}

static int rosemary_prepare(struct drm_panel *panel)
{
	struct rosemary_s6e8fc0 *ctx = panel_to_rosemary(panel);
	int ret;

	if (ctx->prepared)
		return 0;

	ret = rosemary_power_on(ctx);
	if (ret < 0)
		return ret;

	ctx->error = 0;
	rosemary_panel_init(ctx);
	ret = ctx->error;
	if (ret < 0) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		rosemary_power_off(ctx);
		return ret;
	}

	ctx->prepared = true;
	mtk_panel_tch_rst(panel);

	return 0;
}

static int rosemary_enable(struct drm_panel *panel)
{
	struct rosemary_s6e8fc0 *ctx = panel_to_rosemary(panel);

	if (ctx->enabled)
		return 0;

	ctx->enabled = true;
	return 0;
}

static const struct drm_display_mode rosemary_default_mode = {
	.clock = (ROSEMARY_HACT + ROSEMARY_HFP + ROSEMARY_HSA + ROSEMARY_HBP) *
		 (ROSEMARY_VACT + ROSEMARY_VFP + ROSEMARY_VSA + ROSEMARY_VBP) * 60 / 1000,
	.hdisplay = ROSEMARY_HACT,
	.hsync_start = ROSEMARY_HACT + ROSEMARY_HFP,
	.hsync_end = ROSEMARY_HACT + ROSEMARY_HFP + ROSEMARY_HSA,
	.htotal = ROSEMARY_HACT + ROSEMARY_HFP + ROSEMARY_HSA + ROSEMARY_HBP,
	.vdisplay = ROSEMARY_VACT,
	.vsync_start = ROSEMARY_VACT + ROSEMARY_VFP,
	.vsync_end = ROSEMARY_VACT + ROSEMARY_VFP + ROSEMARY_VSA,
	.vtotal = ROSEMARY_VACT + ROSEMARY_VFP + ROSEMARY_VSA + ROSEMARY_VBP,
	.width_mm = 67,
	.height_mm = 149,
};

static int rosemary_ext_reset(struct drm_panel *panel, int on)
{
	struct rosemary_s6e8fc0 *ctx = panel_to_rosemary(panel);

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

static struct mtk_panel_params ext_params = {
	.pll_clk = 549,
	.data_rate = 1098,
	.cust_esd_check = 0,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a,
		.count = 1,
		.para_list[0] = 0x9c,
	},
	.physical_width_um = 67000,
	.physical_height_um = 149000,
	.output_mode = MTK_PANEL_SINGLE_PORT,
};

static struct mtk_panel_funcs ext_funcs = {
	.reset = rosemary_ext_reset,
	.set_backlight_cmdq = rosemary_setbacklight_cmdq,
	.get_virtual_heigh = rosemary_get_virtual_height,
	.get_virtual_width = rosemary_get_virtual_width,
};

static int rosemary_get_modes(struct drm_panel *panel,
			      struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &rosemary_default_mode);
	if (!mode) {
		dev_err(connector->dev->dev, "failed to add mode %ux%u@60\n",
			rosemary_default_mode.hdisplay,
			rosemary_default_mode.vdisplay);
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = 67;
	connector->display_info.height_mm = 149;

	return 1;
}

static const struct drm_panel_funcs rosemary_drm_funcs = {
	.disable = rosemary_disable,
	.unprepare = rosemary_unprepare,
	.prepare = rosemary_prepare,
	.enable = rosemary_enable,
	.get_modes = rosemary_get_modes,
};

static int rosemary_s6e8fc0_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct rosemary_s6e8fc0 *ctx;
	int ret;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mipi_dsi_set_drvdata(dsi, ctx);

	ctx->dev = dev;
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS;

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

	ret = rosemary_power_on(ctx);
	if (ret < 0)
		return ret;

	ctx->prepared = true;
	ctx->enabled = true;

	drm_panel_init(&ctx->panel, dev, &rosemary_drm_funcs,
		       DRM_MODE_CONNECTOR_DSI);
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		rosemary_power_off(ctx);
		return ret;
	}

	mtk_panel_tch_handle_reg(&ctx->panel);
	ret = mtk_panel_ext_create(dev, &ext_params, &ext_funcs, &ctx->panel);
	if (ret < 0) {
		mipi_dsi_detach(dsi);
		drm_panel_remove(&ctx->panel);
		rosemary_power_off(ctx);
		return ret;
	}

	dev_info(dev, "Samsung S6E8FC0 k7-38-0c-0a AMOLED panel probed\n");
	return 0;
}

static void rosemary_s6e8fc0_remove(struct mipi_dsi_device *dsi)
{
	struct rosemary_s6e8fc0 *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);

	if (ext_ctx) {
		mtk_panel_detach(ext_ctx);
		mtk_panel_remove(ext_ctx);
	}

	if (ctx->prepared) {
		rosemary_power_off(ctx);
		ctx->prepared = false;
	}
}

static const struct of_device_id rosemary_s6e8fc0_of_match[] = {
	{ .compatible = "samsung,s6e8fc0-k7-38-0c-0a", },
	{ .compatible = "xiaomi,rosemary-s6e8fc0", },
	{ }
};
MODULE_DEVICE_TABLE(of, rosemary_s6e8fc0_of_match);

static struct mipi_dsi_driver rosemary_s6e8fc0_driver = {
	.probe = rosemary_s6e8fc0_probe,
	.remove = rosemary_s6e8fc0_remove,
	.driver = {
		.name = "panel-rosemary-k7-38-0c-0a-fhdp-vdo",
		.of_match_table = rosemary_s6e8fc0_of_match,
	},
};
module_mipi_dsi_driver(rosemary_s6e8fc0_driver);

MODULE_AUTHOR("Kamil Gołda <kamil.golda@protonmail.com>");
MODULE_AUTHOR("Yedaya Katsman <yedaya.ka@gmail.com>");
MODULE_DESCRIPTION("Xiaomi rosemary Samsung S6E8FC0 AMOLED VDO DSI Panel Driver");
MODULE_LICENSE("GPL");
