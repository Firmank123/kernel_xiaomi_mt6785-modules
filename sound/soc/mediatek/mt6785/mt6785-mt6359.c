// SPDX-License-Identifier: GPL-2.0
//
// mt6785-mt6359.c  --  mt6785 mt6359 ALSA SoC machine driver
//
// Copyright (c) 2018 MediaTek Inc.
// Copyright (C) 2021 XiaoMi, Inc.
// Author: Eason Yen <eason.yen@mediatek.com>

#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "../common/mtk-afe-platform-driver.h"
#include "mt6785-afe-common.h"
#include "mt6785-afe-clk.h"
#include "mt6785-afe-gpio.h"
#if IS_ENABLED(CONFIG_DEVICE_MODULES_SND_SOC_MT6359P)
#include "../../codecs/mt6359p.h"
#elif IS_ENABLED(CONFIG_DEVICE_MODULES_SND_SOC_MT6359)
#include "../../codecs/mt6359.h"
#endif
#include "../../codecs/mt6359p-accdet.h"
#include "../common/mtk-sp-spk-amp.h"

#ifdef CONFIG_SND_SOC_MT8185_EVB
#include <linux/of_gpio.h>
#include <linux/gpio.h>

#define EXT_SPK_HP_AMP_W_NAME "Ext_Headphone_Amp_Switch"

struct pinctrl *pinctrl_ext_hp_amp;
struct audhpamp_gpio_attr {
	const char *name;
	bool gpio_prepare;
	struct pinctrl_state *gpioctrl;
};

enum audhpamp_gpio_type {
	GPIO_EXTHPAMP_OFF = 0,
	GPIO_EXTHPAMP_ON,
	GPIO_NUM
};

static struct audhpamp_gpio_attr audhpamp_gpios[GPIO_NUM] = {
	[GPIO_EXTHPAMP_OFF] = {"ext_hp_amp_off", false, NULL},
	[GPIO_EXTHPAMP_ON] = {"ext_hp_amp_on", false, NULL},
};

static inline int audio_exthpamp_setup_gpio(struct platform_device *device)
{
	int index_gpio = 0;
	int ret;

	pinctrl_ext_hp_amp = devm_pinctrl_get(&device->dev);
	if (IS_ERR(pinctrl_ext_hp_amp)) {
		ret = PTR_ERR(pinctrl_ext_hp_amp);
		pr_info("[audio] Cannot find ext_hp_amp ret = %d !\n", ret);
		return ret;
	}
	for (index_gpio = 0; index_gpio < ARRAY_SIZE(audhpamp_gpios);
			index_gpio++) {
		audhpamp_gpios[index_gpio].gpioctrl =
			pinctrl_lookup_state(pinctrl_ext_hp_amp,
			audhpamp_gpios[index_gpio].name);
		if (IS_ERR(audhpamp_gpios[index_gpio].gpioctrl)) {
			ret = PTR_ERR(audhpamp_gpios[index_gpio].gpioctrl);
			pr_info("[audio] %s lookup_state %s fail %d\n",
			__func__, audhpamp_gpios[index_gpio].name, ret);
		} else {
			audhpamp_gpios[index_gpio].gpio_prepare = true;
			pr_debug("[audio] %s lookup_state %s success!\n",
				 __func__, audhpamp_gpios[index_gpio].name);
		}
	}
	return 0;
}

static void audio_exthpamp_enable(void)
{
	if (audhpamp_gpios[GPIO_EXTHPAMP_ON].gpio_prepare) {
		pinctrl_select_state(pinctrl_ext_hp_amp,
			audhpamp_gpios[GPIO_EXTHPAMP_ON].gpioctrl);
		pr_info("[audio] set audhpamp_gpios[GPIO_EXTHPAMP_ON] pins\n");
	} else {
		pr_info("[audio] audhpamp_gpios[GPIO_EXTHPAMP_ON] pins are not prepared!\n");
	}
}

static void audio_exthpamp_disable(void)
{
	if (audhpamp_gpios[GPIO_EXTHPAMP_OFF].gpio_prepare) {
		pinctrl_select_state(pinctrl_ext_hp_amp,
			audhpamp_gpios[GPIO_EXTHPAMP_OFF].gpioctrl);
		pr_info("[audio] set aud_gpios[GPIO_EXTHPAMP_OFF] pins\n");
	} else {
		pr_info("[audio] aud_gpios[GPIO_EXTHPAMP_OFF] pins are not prepared!\n");
	}
}
#endif

#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
static const char *const mode_function[] = { "Off", "Music", "Voice", "Fm", "Rcv" };
static SOC_ENUM_SINGLE_EXT_DECL(aw87xxx_mode, mode_function);

enum aw87xxx_scene_mode {
	AW87XXX_OFF_MODE = 0,
	AW87XXX_MUSIC_MODE = 1,
	AW87XXX_VOICE_MODE = 2,
	AW87XXX_FM_MODE = 3,
	AW87XXX_RCV_MODE = 4,
	AW87XXX_MODE_MAX = 5,
};

enum aw87xxx_channel {
	AW87XXX_RIGHT_CHANNEL = 0,
	AW87XXX_LEFT_CHANNEL = 1,
};

extern unsigned char aw87xxx_show_current_mode(int32_t channel);
extern int aw87xxx_audio_scene_load(uint8_t mode, int32_t channel);

static int aw87559_mode_get(struct snd_kcontrol *kcontrol,
		struct snd_ctl_elem_value *ucontrol)
{
	unsigned char current_mode;
	current_mode = aw87xxx_show_current_mode(AW87XXX_RIGHT_CHANNEL);
	ucontrol->value.integer.value[0] = current_mode;
	pr_info("%s: get mode:%d\n", __func__, current_mode);
	return 0;
}

static int aw87559_mode_set(struct snd_kcontrol *kcontrol,
		struct snd_ctl_elem_value *ucontrol)
{
	int ret = 0;
	unsigned char set_mode;
	set_mode = ucontrol->value.integer.value[0];
	ret = aw87xxx_audio_scene_load(set_mode, AW87XXX_RIGHT_CHANNEL);
	if (ret < 0) {
		pr_err("%s: mode:%d set failed\n", __func__, set_mode);
		return -EPERM;
	}
	pr_info("%s: set mode:%d success", __func__, set_mode);
	return 0;
}

static int aw87389_mode_get(struct snd_kcontrol *kcontrol,
		struct snd_ctl_elem_value *ucontrol)
{
	unsigned char current_mode;
	current_mode = aw87xxx_show_current_mode(AW87XXX_LEFT_CHANNEL);
	ucontrol->value.integer.value[0] = current_mode;
	pr_info("%s: get mode:%d\n", __func__, current_mode);
	return 0;
}

static int aw87389_mode_set(struct snd_kcontrol *kcontrol,
		struct snd_ctl_elem_value *ucontrol)
{
	int ret = 0;
	unsigned char set_mode;
	set_mode = ucontrol->value.integer.value[0];
	ret = aw87xxx_audio_scene_load(set_mode, AW87XXX_LEFT_CHANNEL);
	if (ret < 0) {
		pr_err("%s: mode:%d set failed\n", __func__, set_mode);
		return -EPERM;
	}
	pr_info("%s: set mode:%d success", __func__, set_mode);
	return 0;
}
#endif

/*
 * if need additional control for the ext spk amp that is connected
 * after Lineout Buffer / HP Buffer on the codec, put the control in
 * mt6785_mt6359_spk_amp_event()
 */
#define EXT_SPK_AMP_W_NAME "Ext_Speaker_Amp"
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
#define EXT_RCV_AMP_W_NAME "Ext_Reciver_Amp"
#endif
// ALPS05007528 end

static const char *const mt6785_spk_type_str[] = {MTK_SPK_NOT_SMARTPA_STR,
						  MTK_SPK_RICHTEK_RT5509_STR,
						  MTK_SPK_MEDIATEK_MT6660_STR,
						  MTK_SPK_GOODIX_TFA98XX_STR
						  };
static const char *const mt6785_spk_i2s_type_str[] = {MTK_SPK_I2S_0_STR,
						      MTK_SPK_I2S_1_STR,
						      MTK_SPK_I2S_2_STR,
						      MTK_SPK_I2S_3_STR,
						      MTK_SPK_I2S_5_STR};

static const struct soc_enum mt6785_spk_type_enum[] = {
	SOC_ENUM_SINGLE_EXT(ARRAY_SIZE(mt6785_spk_type_str),
			    mt6785_spk_type_str),
	SOC_ENUM_SINGLE_EXT(ARRAY_SIZE(mt6785_spk_i2s_type_str),
			    mt6785_spk_i2s_type_str),
};

static int mt6785_spk_type_get(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	int idx = mtk_spk_get_type();

	pr_debug("%s() = %d\n", __func__, idx);
	ucontrol->value.integer.value[0] = idx;
	return 0;
}

static int mt6785_spk_i2s_out_type_get(struct snd_kcontrol *kcontrol,
				       struct snd_ctl_elem_value *ucontrol)
{
	int idx = mtk_spk_get_i2s_out_type();

	pr_debug("%s() = %d\n", __func__, idx);
	ucontrol->value.integer.value[0] = idx;
	return 0;
}

static int mt6785_spk_i2s_in_type_get(struct snd_kcontrol *kcontrol,
				      struct snd_ctl_elem_value *ucontrol)
{
	int idx = mtk_spk_get_i2s_in_type();

	pr_debug("%s() = %d\n", __func__, idx);
	ucontrol->value.integer.value[0] = idx;
	return 0;
}
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
static int rcv_amp_mode;
static const char *rcv_amp_type_str[] = {"SPEAKER_MODE", "RECIEVER_MODE", "FM_MODE", "VOICE_MODE"};
static const struct soc_enum rcv_amp_type_enum =
	SOC_ENUM_SINGLE_EXT(ARRAY_SIZE(rcv_amp_type_str), rcv_amp_type_str);

static int mt6785_rcv_amp_mode_get(struct snd_kcontrol *kcontrol,
				   struct snd_ctl_elem_value *ucontrol)
{
	pr_info("%s() = %d\n", __func__, rcv_amp_mode);
	ucontrol->value.integer.value[0] = rcv_amp_mode;
	return 0;
}

static int mt6785_rcv_amp_mode_set(struct snd_kcontrol *kcontrol,
				   struct snd_ctl_elem_value *ucontrol)
{
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;

	if (ucontrol->value.enumerated.item[0] >= e->items)
		return -EINVAL;

	rcv_amp_mode = ucontrol->value.integer.value[0];
	pr_debug("%s() = %d\n", __func__, rcv_amp_mode);
	return 0;
}

static int spk_amp_mode;
static const char *spk_amp_type_str[] = {"SPEAKER_MODE", "RECIEVER_MODE", "FM_MODE", "VOICE_MODE"};
static const struct soc_enum spk_amp_type_enum =
	SOC_ENUM_SINGLE_EXT(ARRAY_SIZE(spk_amp_type_str), spk_amp_type_str);

static int mt6785_spk_amp_mode_get(struct snd_kcontrol *kcontrol,
				   struct snd_ctl_elem_value *ucontrol)
{
	pr_info("%s() = %d\n", __func__, spk_amp_mode);
	ucontrol->value.integer.value[0] = spk_amp_mode;
	return 0;
}

static int mt6785_spk_amp_mode_set(struct snd_kcontrol *kcontrol,
				   struct snd_ctl_elem_value *ucontrol)
{
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;

	if (ucontrol->value.enumerated.item[0] >= e->items)
		return -EINVAL;

	spk_amp_mode = ucontrol->value.integer.value[0];
	pr_debug("%s() = %d\n", __func__, spk_amp_mode);
	return 0;
}
#endif
// ALPS05007528 end

static int mt6785_mt6359_spk_amp_event(struct snd_soc_dapm_widget *w,
				       struct snd_kcontrol *kcontrol,
				       int event)
{
	struct snd_soc_dapm_context *dapm = w->dapm;
	struct snd_soc_card *card = dapm->card;

	dev_dbg(card->dev, "%s(), event %d\n", __func__, event);

	switch (event) {
	case SND_SOC_DAPM_POST_PMU:
		/* spk amp on control */
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
		if (1 == spk_amp_mode) {
			pr_debug("%s(), aw87559_audio_krcv()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_RCV_MODE, AW87XXX_RIGHT_CHANNEL);
			#endif
		} else if (2 == spk_amp_mode) {
			pr_debug("%s(), aw87559_audio_kfm()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_FM_MODE, AW87XXX_RIGHT_CHANNEL);
			#endif
		} else if (3 == spk_amp_mode) {
			pr_debug("%s(), aw87559_audio_kvoice()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_VOICE_MODE, AW87XXX_RIGHT_CHANNEL);
			#endif
		} else {
			pr_debug("%s(), aw87559_audio_kspk()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_MUSIC_MODE, AW87XXX_RIGHT_CHANNEL);
			#endif
		}
#endif
// ALPS05007528 end
		break;
	case SND_SOC_DAPM_PRE_PMD:
		/* spk amp off control */
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
		pr_debug("%s(), aw87559_audio_off()\n", __func__);
		#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
		aw87xxx_audio_scene_load(AW87XXX_OFF_MODE, AW87XXX_RIGHT_CHANNEL);
		#endif
#endif
// ALPS05007528 end
		break;
	default:
		break;
	}

	return 0;
};

// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
static int mt6785_mt6359_rcv_amp_event(struct snd_soc_dapm_widget *w,
				       struct snd_kcontrol *kcontrol,
				       int event)
{
	struct snd_soc_dapm_context *dapm = w->dapm;
	struct snd_soc_card *card = dapm->card;

	dev_dbg(card->dev, "%s(), event %d\n", __func__, event);

	switch (event) {
	case SND_SOC_DAPM_POST_PMU:
		/* spk amp on control */
		if (1 == rcv_amp_mode) {
			pr_debug("%s(), aw87389_audio_drcv()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_RCV_MODE, AW87XXX_LEFT_CHANNEL);
			#endif
		} else if (2 == rcv_amp_mode) {
			pr_debug("%s(), aw87389_audio_dfm()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_FM_MODE, AW87XXX_LEFT_CHANNEL);
			#endif
		} else if (3 == spk_amp_mode) {
			pr_debug("%s(), aw87389_audio_kvoice()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_VOICE_MODE, AW87XXX_LEFT_CHANNEL);
			#endif
		} else {
			pr_debug("%s(), aw87389_audio_dspk()\n", __func__);
			#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
			aw87xxx_audio_scene_load(AW87XXX_MUSIC_MODE, AW87XXX_LEFT_CHANNEL);
			#endif
		}
		break;
	case SND_SOC_DAPM_PRE_PMD:
		/* spk amp off control */
		pr_debug("%s(), aw87389_audio_off()\n", __func__);
		#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
		aw87xxx_audio_scene_load(AW87XXX_OFF_MODE, AW87XXX_LEFT_CHANNEL);
		#endif
		break;
	default:
		break;
	}

	return 0;
};
#endif
// ALPS05007528 end

#ifdef CONFIG_SND_SOC_MT8185_EVB
static int mt6785_mt6359_headphone_amp_event(struct snd_soc_dapm_widget *w,
				       struct snd_kcontrol *kcontrol,
				       int event)
{
	struct snd_soc_dapm_context *dapm = w->dapm;
	struct snd_soc_card *card = dapm->card;

	dev_info(card->dev, "%s(), event %d\n", __func__, event);

	switch (event) {
	case SND_SOC_DAPM_POST_PMU:
		/* spk amp on control */
#ifdef CONFIG_SND_SOC_MT8185_EVB
		audio_exthpamp_enable();
#endif
		break;
	case SND_SOC_DAPM_PRE_PMD:
		/* spk amp off control */
#ifdef CONFIG_SND_SOC_MT8185_EVB
		audio_exthpamp_disable();
#endif
		break;
	default:
		break;
	}

	return 0;
};
#endif

static const struct snd_soc_dapm_widget mt6785_mt6359_widgets[] = {
	SND_SOC_DAPM_SPK(EXT_SPK_AMP_W_NAME, mt6785_mt6359_spk_amp_event),
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
	SND_SOC_DAPM_SPK(EXT_RCV_AMP_W_NAME, mt6785_mt6359_rcv_amp_event),
#endif
// ALPS05007528 end
#ifdef CONFIG_SND_SOC_MT8185_EVB
	SND_SOC_DAPM_SPK(EXT_SPK_HP_AMP_W_NAME,
		     mt6785_mt6359_headphone_amp_event),
#endif
};

static const struct snd_soc_dapm_route mt6785_mt6359_routes[] = {
	{EXT_SPK_AMP_W_NAME, NULL, "LINEOUT L"},
	{EXT_SPK_AMP_W_NAME, NULL, "Headphone L Ext Spk Amp"},
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
	{EXT_RCV_AMP_W_NAME, NULL, "Receiver"},
	{EXT_RCV_AMP_W_NAME, NULL, "Headphone R Ext Spk Amp"},
#else
	{EXT_SPK_AMP_W_NAME, NULL, "Headphone R Ext Spk Amp"},
#endif
// ALPS05007528 end
#ifdef CONFIG_SND_SOC_MT8185_EVB
	{EXT_SPK_HP_AMP_W_NAME, NULL, "LINEOUT L"},
	{EXT_SPK_HP_AMP_W_NAME, NULL, "Headphone L Ext Spk Amp"},
	{EXT_SPK_HP_AMP_W_NAME, NULL, "Headphone R Ext Spk Amp"},
#endif
};

static const struct snd_kcontrol_new mt6785_mt6359_controls[] = {
	SOC_DAPM_PIN_SWITCH(EXT_SPK_AMP_W_NAME),
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
	SOC_DAPM_PIN_SWITCH(EXT_RCV_AMP_W_NAME),
	SOC_ENUM_EXT("RCV_AMP_MODE", rcv_amp_type_enum,
		     mt6785_rcv_amp_mode_get, mt6785_rcv_amp_mode_set),
	SOC_ENUM_EXT("SPK_AMP_MODE", spk_amp_type_enum,
		     mt6785_spk_amp_mode_get, mt6785_spk_amp_mode_set),
#endif
// ALPS05007528 end
#ifdef CONFIG_SND_SOC_MT8185_EVB
	SOC_DAPM_PIN_SWITCH(EXT_SPK_HP_AMP_W_NAME),
#endif
	SOC_ENUM_EXT("MTK_SPK_TYPE_GET", mt6785_spk_type_enum[0],
		     mt6785_spk_type_get, NULL),
	SOC_ENUM_EXT("MTK_SPK_I2S_OUT_TYPE_GET", mt6785_spk_type_enum[1],
		     mt6785_spk_i2s_out_type_get, NULL),
	SOC_ENUM_EXT("MTK_SPK_I2S_IN_TYPE_GET", mt6785_spk_type_enum[1],
		     mt6785_spk_i2s_in_type_get, NULL),
#if IS_ENABLED(CONFIG_SND_SOC_AW87XXX)
	SOC_ENUM_EXT("aw87xxx_rcv_switch",aw87xxx_mode ,
			aw87389_mode_get, aw87389_mode_set),
	SOC_ENUM_EXT("aw87xxx_spk_switch",aw87xxx_mode ,
			aw87559_mode_get, aw87559_mode_set),
#endif
};

/*
 * define mtk_spk_i2s_mck node in dts when need mclk,
 * BE i2s need assign snd_soc_ops = mt6785_mt6359_i2s_ops
 */
static int mt6785_mt6359_i2s_hw_params(struct snd_pcm_substream *substream,
				       struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = substream->private_data;
	unsigned int rate = params_rate(params);
#ifdef CONFIG_SND_SOC_CS35L41
	unsigned int mclk_fs_ratio = 256;
#else
	unsigned int mclk_fs_ratio = 128;
#endif
	unsigned int mclk_fs = rate * mclk_fs_ratio;

	return snd_soc_dai_set_sysclk(asoc_rtd_to_cpu(rtd, 0),
				      0, mclk_fs, SND_SOC_CLOCK_OUT);
}

static const struct snd_soc_ops mt6785_mt6359_i2s_ops = {
	.hw_params = mt6785_mt6359_i2s_hw_params,
};

static int mt6785_mt6359_mtkaif_calibration(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_component *component =
		snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(component);
	struct mt6785_afe_private *afe_priv = afe->platform_priv;
	struct snd_soc_component *codec_component =
		snd_soc_rtdcom_lookup(rtd, CODEC_MT6359_NAME);
	int phase;
	unsigned int monitor;
	int test_done_1, test_done_2, test_done_3;
	int cycle_1, cycle_2, cycle_3;
	int prev_cycle_1, prev_cycle_2, prev_cycle_3;
	int counter;
	int mtkaif_calib_ok;

	dev_info(afe->dev, "%s(), start\n", __func__);

	pm_runtime_get_sync(afe->dev);
	mt6785_afe_gpio_request(afe, true, MT6785_DAI_ADDA, 1);
	mt6785_afe_gpio_request(afe, true, MT6785_DAI_ADDA, 0);
	mt6785_afe_gpio_request(afe, true, MT6785_DAI_ADDA_CH34, 1);
	mt6785_afe_gpio_request(afe, true, MT6785_DAI_ADDA_CH34, 0);

	mt6359_mtkaif_calibration_enable(codec_component);

	/* set clock protocol 2 */
	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP, 0xff, 0x38);
	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP, 0xff, 0x39);

	/* set test type to synchronizer pulse */
	set_cksys_reg(CKSYS_AUD_TOP_CFG, 0xffff, 0x4);

	mtkaif_calib_ok = true;
	afe_priv->mtkaif_calibration_num_phase = 42;	/* mt6359: 0 ~ 42 */
	afe_priv->mtkaif_chosen_phase[0] = -1;
	afe_priv->mtkaif_chosen_phase[1] = -1;
	afe_priv->mtkaif_chosen_phase[2] = -1;

	for (phase = 0;
	     phase <= afe_priv->mtkaif_calibration_num_phase &&
	     mtkaif_calib_ok;
	     phase++) {
		mt6359_set_mtkaif_calibration_phase(codec_component,
						    phase, phase, phase);

		set_cksys_reg(CKSYS_AUD_TOP_CFG, 0x1, 0x1);

		test_done_1 = 0;
		test_done_2 = 0;
		test_done_3 = 0;
		cycle_1 = -1;
		cycle_2 = -1;
		cycle_3 = -1;
		counter = 0;
		while (test_done_1 == 0 ||
		       test_done_2 == 0 ||
		       test_done_3 == 0) {
			monitor = get_cksys_reg(CKSYS_AUD_TOP_MON);

			test_done_1 = (monitor >> 28) & 0x1;
			test_done_2 = (monitor >> 29) & 0x1;
			test_done_3 = (monitor >> 30) & 0x1;
			if (test_done_1 == 1)
				cycle_1 = monitor & 0xf;

			if (test_done_2 == 1)
				cycle_2 = (monitor >> 4) & 0xf;

			if (test_done_3 == 1)
				cycle_3 = (monitor >> 8) & 0xf;

			/* handle if never test done */
			if (++counter > 10000) {
				dev_err(afe->dev, "%s(), test fail, cycle_1 %d, cycle_2 %d, cycle_3 %d, monitor 0x%x\n",
					__func__,
					cycle_1, cycle_2, cycle_3, monitor);
				mtkaif_calib_ok = false;
				break;
			}
		}

		if (phase == 0) {
			prev_cycle_1 = cycle_1;
			prev_cycle_2 = cycle_2;
			prev_cycle_3 = cycle_3;
		}

		if (cycle_1 != prev_cycle_1 &&
		    afe_priv->mtkaif_chosen_phase[0] < 0) {
			afe_priv->mtkaif_chosen_phase[0] = phase - 1;
			afe_priv->mtkaif_phase_cycle[0] = prev_cycle_1;
		}

		if (cycle_2 != prev_cycle_2 &&
		    afe_priv->mtkaif_chosen_phase[1] < 0) {
			afe_priv->mtkaif_chosen_phase[1] = phase - 1;
			afe_priv->mtkaif_phase_cycle[1] = prev_cycle_2;
		}

		if (cycle_3 != prev_cycle_3 &&
		    afe_priv->mtkaif_chosen_phase[2] < 0) {
			afe_priv->mtkaif_chosen_phase[2] = phase - 1;
			afe_priv->mtkaif_phase_cycle[2] = prev_cycle_3;
		}

		set_cksys_reg(CKSYS_AUD_TOP_CFG, 0x1, 0x0);

		if (afe_priv->mtkaif_chosen_phase[0] >= 0 &&
		    afe_priv->mtkaif_chosen_phase[1] >= 0 &&
		    afe_priv->mtkaif_chosen_phase[2] >= 0)
			break;
	}

	mt6359_set_mtkaif_calibration_phase(codec_component,
		(afe_priv->mtkaif_chosen_phase[0] < 0) ?
		0 : afe_priv->mtkaif_chosen_phase[0],
		(afe_priv->mtkaif_chosen_phase[1] < 0) ?
		0 : afe_priv->mtkaif_chosen_phase[1],
		(afe_priv->mtkaif_chosen_phase[2] < 0) ?
		0 : afe_priv->mtkaif_chosen_phase[2]);

	/* disable rx fifo */
	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP, 0xff, 0x38);

	mt6359_mtkaif_calibration_disable(codec_component);

	mt6785_afe_gpio_request(afe, false, MT6785_DAI_ADDA, 1);
	mt6785_afe_gpio_request(afe, false, MT6785_DAI_ADDA, 0);
	mt6785_afe_gpio_request(afe, false, MT6785_DAI_ADDA_CH34, 1);
	mt6785_afe_gpio_request(afe, false, MT6785_DAI_ADDA_CH34, 0);
	pm_runtime_put(afe->dev);

	dev_info(afe->dev, "%s(), mtkaif_chosen_phase[0/1/2]:%d/%d/%d\n",
		 __func__,
		 afe_priv->mtkaif_chosen_phase[0],
		 afe_priv->mtkaif_chosen_phase[1],
		 afe_priv->mtkaif_chosen_phase[2]);

	return 0;
}

static int mt6785_mt6359_init(struct snd_soc_pcm_runtime *rtd)
{
	struct mt6359_codec_ops ops;
	struct snd_soc_component *component =
		snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(component);
	struct mt6785_afe_private *afe_priv = afe->platform_priv;
	struct snd_soc_dapm_context *dapm = &rtd->card->dapm;
	struct snd_soc_component *codec_component =
		snd_soc_rtdcom_lookup(rtd, CODEC_MT6359_NAME);

	if (!component || !codec_component) {
		dev_err(rtd->dev, "%s(), null component (%p, %p)\n",
			__func__, component, codec_component);
		return -ENODEV;
	}

	ops.enable_dc_compensation = mt6785_enable_dc_compensation;
	ops.set_lch_dc_compensation = mt6785_set_lch_dc_compensation;
	ops.set_rch_dc_compensation = mt6785_set_rch_dc_compensation;
	ops.adda_dl_gain_control = mt6785_adda_dl_gain_control;
	mt6359_set_codec_ops(codec_component, &ops);

	/* set mtkaif protocol */
	mt6359_set_mtkaif_protocol(codec_component,
				   MT6359_MTKAIF_PROTOCOL_2_CLK_P2);
	afe_priv->mtkaif_protocol = MTKAIF_PROTOCOL_2_CLK_P2;

	/* mtkaif calibration */
	if (afe_priv->mtkaif_protocol == MTKAIF_PROTOCOL_2_CLK_P2)
		mt6785_mt6359_mtkaif_calibration(rtd);

	/* disable ext amp connection */
	snd_soc_dapm_disable_pin(dapm, EXT_SPK_AMP_W_NAME);
// ALPS05007528 begin
#if defined(CONFIG_SND_SOC_DSPK_LOL_HP)
	snd_soc_dapm_disable_pin(dapm, EXT_RCV_AMP_W_NAME);
#endif
// ALPS05007528 end

#if IS_ENABLED(CONFIG_SND_SOC_MT6359P_ACCDET)
	mt6359p_accdet_init(codec_component, rtd->card);
#endif

	return 0;
}

static int mt6785_i2s_hw_params_fixup(struct snd_soc_pcm_runtime *rtd,
				      struct snd_pcm_hw_params *params)
{
	dev_info(rtd->dev, "%s(), fix format to 32bit\n", __func__);

	/* fix BE i2s format to 32bit, clean param mask first */
	snd_mask_reset_range(hw_param_mask(params, SNDRV_PCM_HW_PARAM_FORMAT),
			     0, SNDRV_PCM_FORMAT_LAST);

	params_set_format(params, SNDRV_PCM_FORMAT_S32_LE);
	return 0;
}

#if IS_ENABLED(CONFIG_MTK_VOW_SUPPORT)
static const struct snd_pcm_hardware mt6785_mt6359_vow_hardware = {
	.info = (SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_INTERLEAVED |
		 SNDRV_PCM_INFO_MMAP_VALID),
	.period_bytes_min = 256,
	.period_bytes_max = 2 * 1024,
	.periods_min = 2,
	.periods_max = 4,
	.buffer_bytes_max = 2 * 2 * 1024,
};

static int mt6785_mt6359_vow_startup(struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd = substream->private_data;
	struct snd_soc_component *component =
		snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(component);
	struct snd_soc_component *comp = NULL;
	int i;

	dev_info(afe->dev, "%s(), start\n", __func__);
	snd_soc_set_runtime_hwparams(substream, &mt6785_mt6359_vow_hardware);

	mt6785_afe_gpio_request(afe, true, MT6785_DAI_VOW, 0);

	/* ASoC will call pm_runtime_get, but vow don't need */
	for_each_rtd_components(rtd, i, comp)
		pm_runtime_put_autosuspend(comp->dev);

	return 0;
}

static void mt6785_mt6359_vow_shutdown(struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd = substream->private_data;
	struct snd_soc_component *component =
		snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(component);
	struct snd_soc_component *comp = NULL;
	int i;

	dev_info(afe->dev, "%s(), end\n", __func__);
	mt6785_afe_gpio_request(afe, false, MT6785_DAI_VOW, 0);

	/* restore to fool ASoC */
	for_each_rtd_components(rtd, i, comp)
		pm_runtime_get_sync(comp->dev);
}

static const struct snd_soc_ops mt6785_mt6359_vow_ops = {
	.startup = mt6785_mt6359_vow_startup,
	.shutdown = mt6785_mt6359_vow_shutdown,
};
#endif  // #if IS_ENABLED(CONFIG_MTK_VOW_SUPPORT)

#ifdef CONFIG_SND_SOC_CS35L41
static int cirrus_prince_devs = 4;
static struct snd_soc_codec_conf *mt_prince_codec_conf;

#define CS35L41_REG_ASP_EN        0x4800
#define CS35L41_ASP_TX_MASK       0x03
#define CS35L41_ASP_TX_EN         0x01
#define CS35L41_ASP_TX_DISABLE    0x0

#define CS35L41_ASP_CTL2          0x4808
#define CS35L41_ASP_DATA_CTL1     0x4830

#define CS35L41_ASP_WIDTH_MASK    0xff0000
#define CS35L41_ASP_WIDTH_16BIT   0x100000
#define CS35L41_ASP_TX_WL_MASK    0x3f
#define CS35L41_ASP_TX_WL_16BIT   0x10

static int cs35l41_enable_tx(struct snd_soc_codec *codec, int ch_num)
{
	unsigned int value = 0;

//TODO:   By default, Amp TX is 24bit.
//If need change to 16bit, use the same way to update ASP_WIDTH & ASP_TX_WL reg
#ifdef PRINCE_TX_16BIT
	/* Change to 16Bit data width */
	dev_info(codec->dev, "%s: Set echo ref to 16bit data format\n",
				__func__);
	snd_soc_update_bits(codec, CS35L41_ASP_CTL2, CS35L41_ASP_WIDTH_MASK,
				CS35L41_ASP_WIDTH_16BIT);
	snd_soc_update_bits(codec, CS35L41_ASP_DATA_CTL1, CS35L41_ASP_TX_WL_MASK,
				CS35L41_ASP_TX_WL_16BIT);
#endif
	value = snd_soc_read(codec, CS35L41_REG_ASP_EN);
	dev_info(codec->dev, "%s: before enable_tx reg = 0x%x\n",
				__func__, value);
	snd_soc_update_bits(codec, CS35L41_REG_ASP_EN, CS35L41_ASP_TX_MASK,
				CS35L41_ASP_TX_EN << ch_num);
	value = snd_soc_read(codec, CS35L41_REG_ASP_EN);
	dev_info(codec->dev, "%s: after enable_tx reg = 0x%x\n",
				__func__, value);
	return 0;
}

static int cs35l41_disable_tx(struct snd_soc_codec *codec)
{
	unsigned int value = 0;

	value = snd_soc_read(codec, CS35L41_REG_ASP_EN);

	dev_info(codec->dev, "%s: before disable_tx reg = 0x%x\n",
				__func__, value);
	snd_soc_update_bits(codec, CS35L41_REG_ASP_EN, CS35L41_ASP_TX_MASK, CS35L41_ASP_TX_DISABLE);
	value = snd_soc_read(codec, CS35L41_REG_ASP_EN);
	dev_info(codec->dev, "%s: after disable_tx reg = 0x%x\n",
				__func__, value);
	return 0;
}

static int cs35l41_snd_startup(struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd = substream->private_data;
	struct snd_soc_card *card = rtd->card;
	struct snd_soc_dai **codec_dais = rtd->codec_dais;
	int ret, i;

	for (i = 0; i < rtd->num_codecs; i++) {
		// Set codec_dai as slave
		ret = snd_soc_dai_set_fmt(codec_dais[i],
						SND_SOC_DAIFMT_CBS_CFS | SND_SOC_DAIFMT_I2S);
		if (ret < 0) {
			dev_info(card->dev, "%s: Failed to set fmt codec dai: %d\n",
				__func__, ret);
			return ret;
		}

		ret = snd_soc_codec_set_sysclk(codec_dais[i]->codec, 0, 0,
						1536000*2,
						SND_SOC_CLOCK_IN);
		if (ret < 0) {
			dev_info(card->dev, "%s: Failed to set codec sysclk: %d\n",
					__func__, ret);
			return ret;
		}

		ret = snd_soc_dai_set_sysclk(codec_dais[i], 0,
						1536000*2,
						SND_SOC_CLOCK_IN);
		if (ret < 0) {
			dev_info(card->dev, "%s: Failed to set dai sysclk: %d\n",
					__func__, ret);
			return ret;
		}
		/* Enable Amp TX path */
		if (i < 2) { /* Enable CH0 for SPK1 & SPK2 */
			cs35l41_enable_tx(codec_dais[i]->codec, 0);
		} else {  /* Enable CH1 for SPK1 & SPK2 */
			cs35l41_enable_tx(codec_dais[i]->codec, 1);
		}
	}

	dev_info(card->dev, "-%s\n", __func__);
	return 0;
}

void cs35l41_snd_shutdown(struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd = substream->private_data;
	struct snd_soc_card *card = rtd->card;
	struct snd_soc_dai **codec_dais = rtd->codec_dais;
	int i;

	for (i = 0; i < rtd->num_codecs; i++) {
		/* Disable Amp TX path */
		cs35l41_disable_tx(codec_dais[i]->codec);
	}

	dev_info(card->dev, "-%s\n", __func__);
}

static struct snd_soc_ops cs35l41_be_ops = {
	.startup = cs35l41_snd_startup,
	.shutdown = cs35l41_snd_shutdown,
};

static int cs35l41_mi2s_snd_init(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_card *card = rtd->card;
	struct snd_soc_codec *spk1_cdc = rtd->codec_dais[0]->codec;
	struct snd_soc_dapm_context *spk1_dapm = snd_soc_codec_get_dapm(spk1_cdc);
	struct snd_soc_codec *spk2_cdc = rtd->codec_dais[1]->codec;
	struct snd_soc_dapm_context *spk2_dapm = snd_soc_codec_get_dapm(spk2_cdc);
	struct snd_soc_codec *spk3_cdc = rtd->codec_dais[2]->codec;
	struct snd_soc_dapm_context *spk3_dapm = snd_soc_codec_get_dapm(spk3_cdc);
	struct snd_soc_codec *spk4_cdc = rtd->codec_dais[3]->codec;
	struct snd_soc_dapm_context *spk4_dapm = snd_soc_codec_get_dapm(spk4_cdc);


	dev_info(card->dev, "%s: found codec[%s]\n", __func__, dev_name(spk1_cdc->dev));
	snd_soc_dapm_ignore_suspend(spk1_dapm, "SPK1 AMP Playback");
	snd_soc_dapm_ignore_suspend(spk1_dapm, "SPK1 SPK");
	snd_soc_dapm_ignore_suspend(spk1_dapm, "SPK1 VMON ADC");
	snd_soc_dapm_ignore_suspend(spk1_dapm, "SPK1 AMP Capture");
	snd_soc_dapm_sync(spk1_dapm);

	dev_info(card->dev, "%s: found codec[%s]\n", __func__, dev_name(spk2_cdc->dev));
	snd_soc_dapm_ignore_suspend(spk2_dapm, "SPK2 AMP Playback");
	snd_soc_dapm_ignore_suspend(spk2_dapm, "SPK2 SPK");
	snd_soc_dapm_ignore_suspend(spk2_dapm, "SPK2 VMON ADC");
	snd_soc_dapm_ignore_suspend(spk2_dapm, "SPK2 AMP Capture");
	snd_soc_dapm_sync(spk2_dapm);

	dev_info(card->dev, "%s: found codec[%s]\n", __func__, dev_name(spk3_cdc->dev));
	snd_soc_dapm_ignore_suspend(spk3_dapm, "SPK3 AMP Playback");
	snd_soc_dapm_ignore_suspend(spk3_dapm, "SPK3 SPK");
	snd_soc_dapm_ignore_suspend(spk3_dapm, "SPK3 VMON ADC");
	snd_soc_dapm_ignore_suspend(spk3_dapm, "SPK3 AMP Capture");
	snd_soc_dapm_sync(spk3_dapm);

	dev_info(card->dev, "%s: found codec[%s]\n", __func__, dev_name(spk4_cdc->dev));
	snd_soc_dapm_ignore_suspend(spk4_dapm, "SPK4 AMP Playback");
	snd_soc_dapm_ignore_suspend(spk4_dapm, "SPK4 SPK");
	snd_soc_dapm_ignore_suspend(spk4_dapm, "SPK4 VMON ADC");
	snd_soc_dapm_ignore_suspend(spk4_dapm, "SPK4 AMP Capture");
	snd_soc_dapm_sync(spk4_dapm);

	return 0;
}

static struct snd_soc_dai_link_component cirrus_prince[] = {
	{
		.name = "cs35l41.6-0040",
		.dai_name = "cs35l41-pcm",
	},
	{
		.name = "cs35l41.6-0041",
		.dai_name = "cs35l41-pcm",
	},
	{
		.name = "cs35l41.6-0042",
		.dai_name = "cs35l41-pcm",
	},
	{
		.name = "cs35l41.6-0043",
		.dai_name = "cs35l41-pcm",
	},
};


#endif
SND_SOC_DAILINK_DEFS(mt6785_link_0,
	DAILINK_COMP_ARRAY(COMP_CPU("DL1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_1,
	DAILINK_COMP_ARRAY(COMP_CPU("DL12")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_2,
	DAILINK_COMP_ARRAY(COMP_CPU("DL2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_3,
	DAILINK_COMP_ARRAY(COMP_CPU("DL3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_4,
	DAILINK_COMP_ARRAY(COMP_CPU("DL4")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_5,
	DAILINK_COMP_ARRAY(COMP_CPU("DL5")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_6,
	DAILINK_COMP_ARRAY(COMP_CPU("DL6")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_7,
	DAILINK_COMP_ARRAY(COMP_CPU("DL7")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_8,
	DAILINK_COMP_ARRAY(COMP_CPU("DL8")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_9,
	DAILINK_COMP_ARRAY(COMP_CPU("UL1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_10,
	DAILINK_COMP_ARRAY(COMP_CPU("UL2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_11,
	DAILINK_COMP_ARRAY(COMP_CPU("UL3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_12,
	DAILINK_COMP_ARRAY(COMP_CPU("UL4")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_13,
	DAILINK_COMP_ARRAY(COMP_CPU("UL5")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_14,
	DAILINK_COMP_ARRAY(COMP_CPU("UL6")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_15,
	DAILINK_COMP_ARRAY(COMP_CPU("UL7")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_16,
	DAILINK_COMP_ARRAY(COMP_CPU("UL8")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_17,
	DAILINK_COMP_ARRAY(COMP_CPU("UL_MONO_1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_18,
	DAILINK_COMP_ARRAY(COMP_CPU("UL_MONO_2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_19,
	DAILINK_COMP_ARRAY(COMP_CPU("UL_MONO_3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_20,
	DAILINK_COMP_ARRAY(COMP_CPU("HDMI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_21,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless LPBK DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_22,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless FM DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_23,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless Speech DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_24,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_Sph_Echo_Ref_DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_25,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_Spk_Init_DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_26,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_ADDA_DL_I2S_OUT DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_27,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_SRC_1_DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_28,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_SRC_Bargein_DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_29,
	DAILINK_COMP_ARRAY(COMP_CPU("ADDA")),
	DAILINK_COMP_ARRAY(COMP_CODEC(NULL, "mt6359-snd-codec-aif1")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_30,
	DAILINK_COMP_ARRAY(COMP_CPU("ADDA_CH34")),
	DAILINK_COMP_ARRAY(COMP_CODEC(NULL, "mt6359-snd-codec-aif2")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_31,
	DAILINK_COMP_ARRAY(COMP_CPU("AP_DMIC")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_32,
	DAILINK_COMP_ARRAY(COMP_CPU("AP_DMIC_CH34")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_33,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_34,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S0")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#if defined(CONFIG_SND_SOC_CS35L41)
SND_SOC_DAILINK_DEFS(mt6785_link_35,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S1")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#else
SND_SOC_DAILINK_DEFS(mt6785_link_36,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#endif
#ifdef CONFIG_SND_SOC_AS33970
SND_SOC_DAILINK_DEFS(mt6785_link_37,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S2")),
	DAILINK_COMP_ARRAY(COMP_CODEC("cx33970.9-0041", "cx33970-aif")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#else
SND_SOC_DAILINK_DEFS(mt6785_link_37,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#endif
SND_SOC_DAILINK_DEFS(mt6785_link_38,
	DAILINK_COMP_ARRAY(COMP_CPU("I2S5")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_39,
	DAILINK_COMP_ARRAY(COMP_CPU("HW Gain 1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_40,
	DAILINK_COMP_ARRAY(COMP_CPU("HW Gain 2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_41,
	DAILINK_COMP_ARRAY(COMP_CPU("HW_SRC_1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_42,
	DAILINK_COMP_ARRAY(COMP_CPU("HW_SRC_2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_43,
	DAILINK_COMP_ARRAY(COMP_CPU("CONNSYS_I2S")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_44,
	DAILINK_COMP_ARRAY(COMP_CPU("PCM 1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_45,
	DAILINK_COMP_ARRAY(COMP_CPU("PCM 2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_46,
	DAILINK_COMP_ARRAY(COMP_CPU("TDM")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_47,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_UL1 DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_48,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_UL2 DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_49,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_UL3 DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_50,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_UL6 DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_51,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless_DSP_DL DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_52,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless HW Gain AAudio DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_53,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless SRC AAudio DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#if IS_ENABLED(CONFIG_DEVICE_MODULES_SND_SOC_MTK_BTCVSD)
SND_SOC_DAILINK_DEFS(mt6785_link_54,
	DAILINK_COMP_ARRAY(COMP_CPU("snd-soc-dummy-dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_PLATFORM("18050000.mtk-btcvsd-snd")));
#endif
#if IS_ENABLED(CONFIG_SND_SOC_MTK_AUDIO_DSP)
#if defined(CONFIG_MTK_AUDIO_TUNNELING_SUPPORT)
SND_SOC_DAILINK_DEFS(mt6785_link_55,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_offload_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_PLATFORM("mt_soc_offload_common")));
#endif
SND_SOC_DAILINK_DEFS(mt6785_link_56,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_voip_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_57,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_primary_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_58,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_deepbuf_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_59,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_Playback_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_60,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_capture_ul1_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
/*
SND_SOC_DAILINK_DEFS(mt6785_link_61,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_A2DP_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_62,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_dataprovider_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
*/
SND_SOC_DAILINK_DEFS(mt6785_link_63,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_call_final_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_64,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_ktv_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(mt6785_link_65,
	DAILINK_COMP_ARRAY(COMP_CPU("audio_task_capture_raw_dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_PLATFORM("snd-audio-dsp")));
#endif
#if IS_ENABLED(CONFIG_MTK_VOW_SUPPORT)
SND_SOC_DAILINK_DEFS(mt6785_link_66,
	DAILINK_COMP_ARRAY(COMP_CPU("snd-soc-dummy-dai")),
	DAILINK_COMP_ARRAY(COMP_CODEC(NULL, "mt6359-snd-codec-vow")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));
#endif
#if defined(CONFIG_SND_SOC_MTK_SCP_SMARTPA)
SND_SOC_DAILINK_DEFS(mt6785_link_67,
	DAILINK_COMP_ARRAY(COMP_CPU("snd-soc-dummy-dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_PLATFORM("snd_scp_spk")));
#endif
#if IS_ENABLED(CONFIG_MTK_ULTRASND_PROXIMITY)
SND_SOC_DAILINK_DEFS(mt6785_link_68,
	DAILINK_COMP_ARRAY(COMP_CPU("snd-soc-dummy-dai")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_PLATFORM("snd_scp_ultra")));
#endif

static struct snd_soc_dai_link mt6785_mt6359_dai_links[] = {
	/* Front End DAI links */
	{
		.name = "Playback_1",
		.stream_name = "Playback_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_0),
	},
	{
		.name = "Playback_12",
		.stream_name = "Playback_12",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_1),
	},
	{
		.name = "Playback_2",
		.stream_name = "Playback_2",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_2),
	},
	{
		.name = "Playback_3",
		.stream_name = "Playback_3",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_3),
	},
	{
		.name = "Playback_4",
		.stream_name = "Playback_4",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_4),
	},
	{
		.name = "Playback_5",
		.stream_name = "Playback_5",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_5),
	},
	{
		.name = "Playback_6",
		.stream_name = "Playback_6",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_6),
	},
	{
		.name = "Playback_7",
		.stream_name = "Playback_7",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_7),
	},
	{
		.name = "Playback_8",
		.stream_name = "Playback_8",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_8),
	},
	{
		.name = "Capture_1",
		.stream_name = "Capture_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_9),
	},
	{
		.name = "Capture_2",
		.stream_name = "Capture_2",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_10),
	},
	{
		.name = "Capture_3",
		.stream_name = "Capture_3",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_11),
	},
	{
		.name = "Capture_4",
		.stream_name = "Capture_4",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_12),
	},
	{
		.name = "Capture_5",
		.stream_name = "Capture_5",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_13),
	},
	{
		.name = "Capture_6",
		.stream_name = "Capture_6",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_14),
	},
	{
		.name = "Capture_7",
		.stream_name = "Capture_7",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_15),
	},
	{
		.name = "Capture_8",
		.stream_name = "Capture_8",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_16),
	},
	{
		.name = "Capture_Mono_1",
		.stream_name = "Capture_Mono_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_17),
	},
	{
		.name = "Capture_Mono_2",
		.stream_name = "Capture_Mono_2",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_18),
	},
	{
		.name = "Capture_Mono_3",
		.stream_name = "Capture_Mono_3",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(mt6785_link_19),
	},
	{
		.name = "Playback_HDMI",
		.stream_name = "Playback_HDMI",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(mt6785_link_20),
	},
	{
		.name = "Hostless_LPBK",
		.stream_name = "Hostless_LPBK",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_21),
	},
	{
		.name = "Hostless_FM",
		.stream_name = "Hostless_FM",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_22),
	},
	{
		.name = "Hostless_Speech",
		.stream_name = "Hostless_Speech",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_23),
	},
	{
		.name = "Hostless_Sph_Echo_Ref",
		.stream_name = "Hostless_Sph_Echo_Ref",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_24),
	},
	{
		.name = "Hostless_Spk_Init",
		.stream_name = "Hostless_Spk_Init",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_25),
	},
	{
		.name = "Hostless_ADDA_DL_I2S_OUT",
		.stream_name = "Hostless_ADDA_DL_I2S_OUT",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_26),
	},
	{
		.name = "Hostless_SRC_1",
		.stream_name = "Hostless_SRC_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_27),
	},
	{
		.name = "Hostless_SRC_Bargein",
		.stream_name = "Hostless_SRC_Bargein",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_28),
	},
	/* Back End DAI links */
	{
		.name = "Primary Codec",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		.init = mt6785_mt6359_init,
		SND_SOC_DAILINK_REG(mt6785_link_29),
	},
	{
		.name = "Primary Codec CH34",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_30),
	},
	{
		.name = "AP_DMIC",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_31),
	},
	{
		.name = "AP_DMIC_CH34",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_32),
	},
	{
		.name = "I2S3",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		SND_SOC_DAILINK_REG(mt6785_link_33),
	},
	{
		.name = "I2S0",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		SND_SOC_DAILINK_REG(mt6785_link_34),
	},
#if defined(CONFIG_SND_SOC_CS35L41)
	{
		.name = "I2S1",
		.codecs = cirrus_prince,
		.num_codecs = ARRAY_SIZE(cirrus_prince),
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ops = &cs35l41_be_ops,
		.init = cs35l41_mi2s_snd_init,
		.ignore_suspend = 1,
		.ignore_pmdown_time = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		.cpus = mt6785_link_35_cpus,
		.num_cpus = ARRAY_SIZE(mt6785_link_35_cpus),
		.platforms = mt6785_link_35_platforms,
		.num_platforms = ARRAY_SIZE(mt6785_link_35_platforms),
	},
#else
	{
		.name = "I2S1",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		SND_SOC_DAILINK_REG(mt6785_link_36),
	},
#endif
	{
		.name = "I2S2",
#ifdef CONFIG_SND_SOC_AS33970
		.ops = &mt6785_mt6359_i2s_ops,
#else
#endif
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		SND_SOC_DAILINK_REG(mt6785_link_37),
	},
	{
		.name = "I2S5",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6785_i2s_hw_params_fixup,
		SND_SOC_DAILINK_REG(mt6785_link_38),
	},
	{
		.name = "HW Gain 1",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_39),
	},
	{
		.name = "HW Gain 2",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_40),
	},
	{
		.name = "HW_SRC_1",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_41),
	},
	{
		.name = "HW_SRC_2",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_42),
	},
	{
		.name = "CONNSYS_I2S",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_43),
	},
	{
		.name = "PCM 1",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_44),
	},
	{
		.name = "PCM 2",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_45),
	},
	{
		.name = "TDM",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_46),
	},
	/* dummy BE for ul memif to record from dl memif */
	{
		.name = "Hostless_UL1",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_47),
	},
	{
		.name = "Hostless_UL2",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_48),
	},
	{
		.name = "Hostless_UL3",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_49),
	},
	{
		.name = "Hostless_UL6",
		.no_pcm = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_50),
	},
	{
		.name = "Hostless_DSP_DL",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_51),
	},
	{
		.name = "Hostless_HW_Gain_AAudio",
		.stream_name = "Hostless_HW_Gain_AAudio",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_52),
	},
	{
		.name = "Hostless_SRC_AAudio",
		.stream_name = "Hostless_SRC_AAudio",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(mt6785_link_53),
	},
	/* BTCVSD */
#if IS_ENABLED(CONFIG_DEVICE_MODULES_SND_SOC_MTK_BTCVSD)
	{
		.name = "BTCVSD",
		.stream_name = "BTCVSD",
		SND_SOC_DAILINK_REG(mt6785_link_54),
	},
#endif
#if IS_ENABLED(CONFIG_SND_SOC_MTK_AUDIO_DSP)
#if defined(CONFIG_MTK_AUDIO_TUNNELING_SUPPORT)
	{
		.name = "Offload_Playback",
		.stream_name = "Offload_Playback",
		SND_SOC_DAILINK_REG(mt6785_link_55),
	},
#endif
	{
		.name = "DSP_Playback_Voip",
		.stream_name = "DSP_Playback_Voip",
		SND_SOC_DAILINK_REG(mt6785_link_56),
	},
	{
		.name = "DSP_Playback_Primary",
		.stream_name = "DSP_Playback_Primary",
		SND_SOC_DAILINK_REG(mt6785_link_57),
	},
	{
		.name = "DSP_Playback_DeepBuf",
		.stream_name = "DSP_Playback_DeepBuf",
		SND_SOC_DAILINK_REG(mt6785_link_58),
	},
	{
		.name = "DSP_Playback_Playback",
		.stream_name = "DSP_Playback_Playback",
		SND_SOC_DAILINK_REG(mt6785_link_59),
	},
	{
		.name = "DSP_Capture_Ul1",
		.stream_name = "DSP_Capture_Ul1",
		SND_SOC_DAILINK_REG(mt6785_link_60),
	},
/*
	{
		.name = "DSP_Playback_A2DP",
		.stream_name = "DSP_Playback_A2DP",
		SND_SOC_DAILINK_REG(mt6785_link_61),
	},
	{
		.name = "DSP_Playback_DataProvider",
		.stream_name = "DSP_Playback_DataProvider",
		SND_SOC_DAILINK_REG(mt6785_link_62),
	},
*/
	{
		.name = "DSP_Call_Final",
		.stream_name = "DSP_Call_Final",
		SND_SOC_DAILINK_REG(mt6785_link_63),
	},
	{
		.name = "DSP_Playback_Ktv",
		.stream_name = "DSP_Playback_Ktv",
		SND_SOC_DAILINK_REG(mt6785_link_64),
	},
	{
		.name = "DSP_Capture_Raw",
		.stream_name = "DSP_Capture_Raw",
		SND_SOC_DAILINK_REG(mt6785_link_65),
	},
#endif
#if IS_ENABLED(CONFIG_MTK_VOW_SUPPORT)
	{
		.name = "VOW_Capture",
		.stream_name = "VOW_Capture",
		.ignore_suspend = 1,
		.ops = &mt6785_mt6359_vow_ops,
		SND_SOC_DAILINK_REG(mt6785_link_66),
	},
#endif  // #if IS_ENABLED(CONFIG_MTK_VOW_SUPPORT)
#if defined(CONFIG_SND_SOC_MTK_SCP_SMARTPA)
	{
		.name = "SCP_SPK_Playback",
		.stream_name = "SCP_SPK_Playback",
		SND_SOC_DAILINK_REG(mt6785_link_67),
	},
#endif
#if IS_ENABLED(CONFIG_MTK_ULTRASND_PROXIMITY)
	{
		.name = "SCP_ULTRA_Playback",
		.stream_name = "SCP_ULTRA_Playback",
		.nonatomic = 1,
		SND_SOC_DAILINK_REG(mt6785_link_68),
	},
#endif
};

static struct snd_soc_card mt6785_mt6359_soc_card = {
	.name = "mt6785-mt6359",
	.owner = THIS_MODULE,
	.dai_link = mt6785_mt6359_dai_links,
	.num_links = ARRAY_SIZE(mt6785_mt6359_dai_links),

	.controls = mt6785_mt6359_controls,
	.num_controls = ARRAY_SIZE(mt6785_mt6359_controls),
	.dapm_widgets = mt6785_mt6359_widgets,
	.num_dapm_widgets = ARRAY_SIZE(mt6785_mt6359_widgets),
	.dapm_routes = mt6785_mt6359_routes,
	.num_dapm_routes = ARRAY_SIZE(mt6785_mt6359_routes),
};

static int mt6785_mt6359_dev_probe(struct platform_device *pdev)
{
	struct snd_soc_card *card = &mt6785_mt6359_soc_card;
	struct device_node *platform_node, *codec_node, *dsp_node;
	struct snd_soc_dai_link *dai_link;
	int ret, i;
	const char *name;

	ret = mtk_spk_update_info(card, pdev);
	if (ret) {
		dev_err(&pdev->dev, "%s(), mtk_spk_update_info error\n",
			__func__);
		return -EINVAL;
	}

	platform_node = of_parse_phandle(pdev->dev.of_node,
					 "mediatek,platform", 0);
	if (!platform_node) {
		dev_err(&pdev->dev, "Property 'platform' missing or invalid\n");
		return -EINVAL;
	}

	dsp_node = of_parse_phandle(pdev->dev.of_node,
				    "mediatek,snd_audio_dsp", 0);
	if (!dsp_node)
		dev_info(&pdev->dev, "Property 'snd_audio_dsp' missing or invalid\n");

	codec_node = of_parse_phandle(pdev->dev.of_node,
				      "mediatek,audio-codec", 0);
	if (!codec_node) {
		dev_err(&pdev->dev,
			"Property 'audio-codec' missing or invalid\n");
		return -EINVAL;
	}

	for_each_card_prelinks(card, i, dai_link) {
		if (!dai_link->platforms->name) {
			name = dai_link->name;
			if (!strncmp(name, "DSP", strlen("DSP")) && dsp_node)
				dai_link->platforms->of_node = dsp_node;
			else
				dai_link->platforms->of_node = platform_node;
		}
		if (!dai_link->codecs->name && dai_link->codecs->dai_name &&
		    !strncmp(dai_link->codecs->dai_name, "mt6359", 6))
			dai_link->codecs->of_node = codec_node;
	}

	card->dev = &pdev->dev;

	ret = devm_snd_soc_register_card(&pdev->dev, card);
	if (ret)
		dev_err(&pdev->dev, "%s snd_soc_register_card fail %d\n",
			__func__, ret);
	return ret;
}

#ifdef CONFIG_OF
static const struct of_device_id mt6785_mt6359_dt_match[] = {
	{.compatible = "mediatek,mt6785-mt6359-sound",},
	{}
};
#endif

static const struct dev_pm_ops mt6785_mt6359_pm_ops = {
	.poweroff = snd_soc_poweroff,
	.restore = snd_soc_resume,
};

static struct platform_driver mt6785_mt6359_driver = {
	.driver = {
		.name = "mt6785-mt6359",
#ifdef CONFIG_OF
		.of_match_table = mt6785_mt6359_dt_match,
#endif
		.pm = &mt6785_mt6359_pm_ops,
	},
	.probe = mt6785_mt6359_dev_probe,
};

module_platform_driver(mt6785_mt6359_driver);

/* Module information */
MODULE_DESCRIPTION("MT6785 MT6359 ALSA SoC machine driver");
MODULE_AUTHOR("KaiChieh Chuang <kaichieh.chuang@mediatek.com>");
MODULE_LICENSE("GPL v2");
MODULE_ALIAS("mt6785 mt6359 soc card");
