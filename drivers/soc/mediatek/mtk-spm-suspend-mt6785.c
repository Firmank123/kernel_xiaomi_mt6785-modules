// SPDX-License-Identifier: GPL-2.0
/*
 * MT6785 SPM firmware kick and deep-sleep suspend driver.
 *
 * Adapted from MediaTek MT6785 4.19/5.10 SPM suspend support:
 * - Kicks ATF's preloaded PCM suspend firmware at late_initcall.
 * - Registers the SPM IRQ0 handler to acknowledge SPM_IRQ_STA via ATF SMC.
 * - Installs platform_suspend_ops so PM_SUSPEND_MEM programs ATF SPM suspend
 *   parameters and enters PSCI CPU_SUSPEND (0x01010005) instead of raw
 *   PSCI SYSTEM_SUSPEND.
 */

#define pr_fmt(fmt) "mt6785-spm: " fmt

#include <linux/arm-smccc.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <mtk_cpuidle.h>
#include <linux/sched/clock.h>
#include <linux/spinlock.h>
#include <linux/suspend.h>
#include <asm/arch_timer.h>
#include <spm/mtk_spm_sleep.h>
#if IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_SUPPORT) && \
	IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_V1)
#include <sspm_ipi.h>
#endif

#define MTK_SIP_KERNEL_SPM_SUSPEND_ARGS		0xc2000220
#define MTK_SIP_KERNEL_SPM_FIRMWARE_STATUS	0xc2000221
#define MTK_SIP_KERNEL_SPM_IRQ0_HANDLER		0xc2000222
#define MTK_SIP_KERNEL_SPM_AP_MDSRC_REQ		0xc2000223
#define MTK_SIP_KERNEL_SPM_ARGS			0xc200022a
#define MTK_SIP_KERNEL_SPM_GET_PWR_CTRL_ARGS	0xc200022b

#define SPM_ARGS_SPMFW_IDX_KICK			0
#define SPM_ARGS_PCM_WDT			8
#define SPM_ARGS_SUSPEND_CALLBACK		9
#define SPM_PWR_CTRL_SUSPEND			17
#define PW_WAKE_SRC				12

#define SUSPEND_CALLBACK			0
#define RESUME_CALLBACK				1
#define SUSPEND_CALLBACK_USER_ADSP		0

#define SPMFW_IDX_DEFAULT			0
#define DRAM_STEPS_FREQ_DEFAULT			4266
#define MTK_SUSPEND_PSCI_PARAM			0x01010005U
#define MTK_SPM_TIMER_VAL			(5401U * 32768U)

/* SPM PCM flags matching MT6785 4.19/5.10 suspend_pcm_flags/flags1 */
#define SPM_FLAG_DISABLE_VCORE_DVS		BIT(3)
#define SPM_FLAG_DISABLE_VCORE_DFS		BIT(4)
#define SPM_FLAG_DISABLE_SSPM_SRAM_SLEEP	BIT(17)

#define SPM_FLAG1_ENABLE_BIG_BUCK_OFF		BIT(7)
#define SPM_FLAG1_ENABLE_BIG_BUCK_ON		BIT(8)
#define SPM_FLAG1_FORCE_CPU_BUCK_OFF		BIT(9)
#define SPM_FLAG1_DISABLE_VS1_VOTER		BIT(22)
#define SPM_FLAG1_DISABLE_VS2_VOTER		BIT(23)

#if IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_SUPPORT) && \
	IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_V1)
#define MTK_SPM_SUSPEND_PCM_FLAGS \
	(SPM_FLAG_DISABLE_VCORE_DVS | \
	 SPM_FLAG_DISABLE_VCORE_DFS)

#define MTK_SPM_SSPM_CMD_SUSPEND		0
#define MTK_SPM_SSPM_CMD_RESUME			1
#define MTK_SPM_SSPM_CMD_SUSPEND_PREPARE	8
#define MTK_SPM_SSPM_CMD_POST_SUSPEND		9
#define MTK_SPM_SSPM_DATA_LEN			8

struct mt6785_spm_sspm_data {
	u32 cmd;
	u32 sys_timestamp_l;
	u32 sys_timestamp_h;
	u32 sys_src_clk_l;
	u32 sys_src_clk_h;
	u32 spm_opt;
	u32 reserved[2];
};

static int mt6785_spm_sspm_notify(u32 cmd)
{
	struct mt6785_spm_sspm_data spm_d = { .cmd = cmd };
	int ack_data = 0;
	int ret;

	if (cmd == MTK_SPM_SSPM_CMD_SUSPEND ||
	    cmd == MTK_SPM_SSPM_CMD_RESUME) {
		u64 ts = sched_clock();
		u64 clk = arch_timer_read_counter();

		spm_d.sys_timestamp_l = lower_32_bits(ts);
		spm_d.sys_timestamp_h = upper_32_bits(ts);
		spm_d.sys_src_clk_l = lower_32_bits(clk);
		spm_d.sys_src_clk_h = upper_32_bits(clk);
	}

	ret = sspm_ipi_send_sync(IPI_ID_SPM_SUSPEND, IPI_OPT_POLLING,
				 &spm_d, MTK_SPM_SSPM_DATA_LEN,
				 &ack_data, 1);
	if (ret != 0) {
		pr_warn("sspm notify cmd=%u ipi failed: ret=%d\n", cmd, ret);
		return ret;
	}
	if (ack_data < 0) {
		pr_warn("sspm notify cmd=%u rejected: ack=%d\n", cmd, ack_data);
		return ack_data;
	}
	return 0;
}

static int mt6785_spm_pm_notifier(struct notifier_block *nb,
				  unsigned long event, void *unused)
{
	int ret;

	switch (event) {
	case PM_SUSPEND_PREPARE:
		ret = mt6785_spm_sspm_notify(MTK_SPM_SSPM_CMD_SUSPEND_PREPARE);
		if (ret < 0)
			return NOTIFY_BAD;
		break;
	case PM_POST_SUSPEND:
		mt6785_spm_sspm_notify(MTK_SPM_SSPM_CMD_POST_SUSPEND);
		break;
	default:
		break;
	}

	return NOTIFY_DONE;
}

static struct notifier_block mt6785_spm_pm_nb = {
	.notifier_call = mt6785_spm_pm_notifier,
};
#else
#define MTK_SPM_SUSPEND_PCM_FLAGS \
	(SPM_FLAG_DISABLE_SSPM_SRAM_SLEEP | \
	 SPM_FLAG_DISABLE_VCORE_DVS | \
	 SPM_FLAG_DISABLE_VCORE_DFS)

static inline int mt6785_spm_sspm_notify(u32 cmd)
{
	return 0;
}
#define MTK_SPM_SSPM_CMD_SUSPEND		0
#define MTK_SPM_SSPM_CMD_RESUME			1
#endif

#define MTK_SPM_SUSPEND_PCM_FLAGS1 \
	(SPM_FLAG1_ENABLE_BIG_BUCK_OFF | \
	 SPM_FLAG1_ENABLE_BIG_BUCK_ON | \
	 SPM_FLAG1_FORCE_CPU_BUCK_OFF | \
	 SPM_FLAG1_DISABLE_VS1_VOTER | \
	 SPM_FLAG1_DISABLE_VS2_VOTER)

/* SPM register offsets from mediatek,sleep (0x10006000) */
#define PCM_REG13_DATA				0x0110
#define SRC_REQ_STA_0				0x0114
#define SPM_IRQ_STA				0x0130
#define SPM_WAKEUP_STA				0x0140
#define AP_MDSRC_REQ				0x0430
#define SPM_SW_DEBUG				0x0604
#define SPM_SW_RSV_0				0x0608
#define SPM_SW_RSV_5				0x061c
#define SPM_SW_RSV_6				0x0620

#define ISRS_PCM_RETURN				BIT(0)
#define ISRS_SW_INT1				BIT(3)
#define R13_MD1_APSRC_REQ			BIT(3)
#define AP_MDSMSRC_ACK_LSB			BIT(4)
#define SRC_REQ_STA_0_MD1_MASK			0x3f

static DEFINE_SPINLOCK(spm_lock);
static void __iomem *mt6785_spm_base;
static unsigned int spm_irq_0;
static bool (*mt6785_mcdi_task_pause_fn)(bool paused);
static int mt6785_spm_ap_mdsrc_req_cnt;

#if IS_ENABLED(CONFIG_MTK_ECCCI_DRIVER)
extern void ccci_set_spm_mdsrc_cb(void (*md_clock_src_cb)(u8 set));
extern void ccci_set_spm_md_sleep_cb(bool (*spm_md_sleep_cb)(void));
#endif

void mt6785_spm_register_mcdi_pause(bool (*fn)(bool paused))
{
	WRITE_ONCE(mt6785_mcdi_task_pause_fn, fn);
}
EXPORT_SYMBOL_GPL(mt6785_spm_register_mcdi_pause);

static long mt6785_spm_smc(u32 fn, unsigned long a1, unsigned long a2,
			   unsigned long a3, unsigned long a4)
{
	struct arm_smccc_res res;

	arm_smccc_smc(fn, a1, a2, a3, a4, 0, 0, 0, &res);
	return (long)res.a0;
}

static long mt6785_spm_fw_status(void)
{
	/* -1: not init, 0: not loaded, 1: loaded, 2: loaded and kicked */
	return mt6785_spm_smc(MTK_SIP_KERNEL_SPM_FIRMWARE_STATUS, 0, 0, 0, 0);
}

static bool mt6785_spm_is_md1_sleep(void)
{
	if (!mt6785_spm_base)
		return true;

	return !(readl(mt6785_spm_base + SRC_REQ_STA_0) &
		 SRC_REQ_STA_0_MD1_MASK);
}

static void mt6785_spm_ap_mdsrc_req(u8 set)
{
	unsigned long flags;
	u32 i = 0;

	if (!mt6785_spm_base)
		return;

	if (set) {
		spin_lock_irqsave(&spm_lock, flags);
		if (mt6785_spm_ap_mdsrc_req_cnt < 0) {
			pr_warn("ap_mdsrc_req imbalance: set=%u cnt=%d\n",
				set, mt6785_spm_ap_mdsrc_req_cnt);
			spin_unlock_irqrestore(&spm_lock, flags);
			return;
		}
		mt6785_spm_ap_mdsrc_req_cnt++;
		mt6785_spm_smc(MTK_SIP_KERNEL_SPM_AP_MDSRC_REQ, 1, 0, 0, 0);
		spin_unlock_irqrestore(&spm_lock, flags);

		if ((readl(mt6785_spm_base + PCM_REG13_DATA) &
		     R13_MD1_APSRC_REQ) == 0)
			mdelay(3);

		while ((readl(mt6785_spm_base + AP_MDSRC_REQ) &
			AP_MDSMSRC_ACK_LSB) == 0) {
			if (i++ < 10)
				mdelay(1);
			else {
				pr_warn("timeout waiting for AP_MDSRC_ACK\n");
				break;
			}
		}
	} else {
		spin_lock_irqsave(&spm_lock, flags);
		mt6785_spm_ap_mdsrc_req_cnt--;
		if (mt6785_spm_ap_mdsrc_req_cnt < 0) {
			pr_warn("ap_mdsrc_req imbalance: set=%u cnt=%d\n",
				set, mt6785_spm_ap_mdsrc_req_cnt);
			mt6785_spm_ap_mdsrc_req_cnt = 0;
		} else if (mt6785_spm_ap_mdsrc_req_cnt == 0) {
			mt6785_spm_smc(MTK_SIP_KERNEL_SPM_AP_MDSRC_REQ,
				       0, 0, 0, 0);
		}
		spin_unlock_irqrestore(&spm_lock, flags);
	}
}

static irqreturn_t mt6785_spm_irq0_handler(int irq, void *dev_id)
{
	unsigned long flags;
	u32 isr;

	spin_lock_irqsave(&spm_lock, flags);
	isr = readl(mt6785_spm_base + SPM_IRQ_STA);
	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_IRQ0_HANDLER, isr, 0, 0, 0);
	spin_unlock_irqrestore(&spm_lock, flags);

	if (isr & (ISRS_PCM_RETURN | ISRS_SW_INT1))
		pr_info("unexpected spm irq0 status=0x%x\n", isr);

	return IRQ_HANDLED;
}

static int mt6785_spm_suspend_valid(suspend_state_t state)
{
	return state == PM_SUSPEND_MEM;
}

void spm_adsp_mem_protect(void)
{
	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS,
		       SPM_ARGS_SUSPEND_CALLBACK,
		       SUSPEND_CALLBACK_USER_ADSP,
		       SUSPEND_CALLBACK, 0);
}
EXPORT_SYMBOL(spm_adsp_mem_protect);

void spm_adsp_mem_unprotect(void)
{
	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS,
		       SPM_ARGS_SUSPEND_CALLBACK,
		       SUSPEND_CALLBACK_USER_ADSP,
		       RESUME_CALLBACK, 0);
}
EXPORT_SYMBOL(spm_adsp_mem_unprotect);

static int mt6785_spm_suspend_enter(suspend_state_t state)
{
	bool (*mcdi_pause_fn)(bool) = READ_ONCE(mt6785_mcdi_task_pause_fn);
	bool mcdi_paused = false;
	u32 r12, raw_sta, wake_misc, timer_out, r13, dbg;
	int ret;

	if (state != PM_SUSPEND_MEM)
		return -EINVAL;

	if (!mt6785_spm_base)
		return -EOPNOTSUPP;

	if (mt6785_spm_fw_status() < 1) {
		pr_err("SPM firmware is not ready, aborting deep sleep\n");
		return -EPERM;
	}

	if (mcdi_pause_fn)
		mcdi_paused = mcdi_pause_fn(true);

	/* Arm 30s PCM watchdog during AP->ATF sleep transition. */
	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS, SPM_ARGS_PCM_WDT, 1, 30, 0);

	ret = mt6785_spm_sspm_notify(MTK_SPM_SSPM_CMD_SUSPEND);
	if (ret < 0) {
		mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS, SPM_ARGS_PCM_WDT,
			       0, 0, 0);
		if (mcdi_paused)
			mcdi_pause_fn(false);
		return -EBUSY;
	}

	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_SUSPEND_ARGS,
		       MTK_SPM_SUSPEND_PCM_FLAGS,
		       MTK_SPM_SUSPEND_PCM_FLAGS1,
		       MTK_SPM_TIMER_VAL, 0);

	ret = mtk_enter_idle_state(MTK_SUSPEND_MODE);
	if (ret >= 0)
		ret = 0;

	mt6785_spm_sspm_notify(MTK_SPM_SSPM_CMD_RESUME);

	mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS, SPM_ARGS_PCM_WDT, 0, 0, 0);

	if (mcdi_paused)
		mcdi_pause_fn(false);

	r12 = readl(mt6785_spm_base + SPM_SW_RSV_0);
	raw_sta = readl(mt6785_spm_base + SPM_WAKEUP_STA);
	wake_misc = readl(mt6785_spm_base + SPM_SW_RSV_5);
	timer_out = readl(mt6785_spm_base + SPM_SW_RSV_6);
	r13 = readl(mt6785_spm_base + PCM_REG13_DATA);
	dbg = readl(mt6785_spm_base + SPM_SW_DEBUG);

	pr_info("resume: ret=%d r12=0x%x raw=0x%x misc=0x%x ticks=%u r13=0x%x dbg=0x%x\n",
		ret, r12, raw_sta, wake_misc, timer_out, r13, dbg);

	return ret;
}

static const struct platform_suspend_ops mt6785_spm_suspend_ops = {
	.valid = mt6785_spm_suspend_valid,
	.enter = mt6785_spm_suspend_enter,
};

static int __init mt6785_spm_suspend_init(void)
{
	struct device_node *np;
	long fw_status, kick_ret, wake_src;
	int err;

	if (!of_machine_is_compatible("mediatek,mt6785"))
		return 0;

	np = of_find_compatible_node(NULL, NULL, "mediatek,sleep");
	if (!np) {
		pr_err("failed to find mediatek,sleep DT node\n");
		return -ENODEV;
	}

	mt6785_spm_base = of_iomap(np, 0);
	spm_irq_0 = irq_of_parse_and_map(np, 0);
	of_node_put(np);

	if (!mt6785_spm_base) {
		pr_err("failed to iomap mediatek,sleep registers\n");
		return -ENOMEM;
	}

#if IS_ENABLED(CONFIG_MTK_ECCCI_DRIVER)
	ccci_set_spm_mdsrc_cb(mt6785_spm_ap_mdsrc_req);
	ccci_set_spm_md_sleep_cb(mt6785_spm_is_md1_sleep);
#endif

	if (spm_irq_0) {
		err = request_irq(spm_irq_0, mt6785_spm_irq0_handler,
				  IRQF_NO_SUSPEND, "SPM", NULL);
		if (err)
			pr_warn("failed to request spm_irq_0=%u (%d)\n",
				spm_irq_0, err);
	} else {
		pr_warn("spm_irq_0 missing from DT\n");
	}

	fw_status = mt6785_spm_fw_status();
	pr_info("firmware status before kick: %ld\n", fw_status);

	kick_ret = mt6785_spm_smc(MTK_SIP_KERNEL_SPM_ARGS,
				  SPM_ARGS_SPMFW_IDX_KICK,
				  SPMFW_IDX_DEFAULT,
				  DRAM_STEPS_FREQ_DEFAULT, 0);
	fw_status = mt6785_spm_fw_status();
	pr_info("kick ret=%ld, firmware status after kick: %ld\n",
		kick_ret, fw_status);

	if (fw_status < 1) {
		pr_warn("SPM firmware unavailable (%ld); keeping default suspend ops\n",
			fw_status);
		return 0;
	}

	wake_src = mt6785_spm_smc(MTK_SIP_KERNEL_SPM_GET_PWR_CTRL_ARGS,
				  SPM_PWR_CTRL_SUSPEND, PW_WAKE_SRC, 0, 0);
	pr_info("registered MT6785 SPM suspend_ops (irq=%u, wake_src=0x%lx)\n",
		spm_irq_0, wake_src);

	suspend_set_ops(&mt6785_spm_suspend_ops);
#if IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_SUPPORT) && \
	IS_ENABLED(CONFIG_MTK_TINYSYS_SSPM_V1)
	register_pm_notifier(&mt6785_spm_pm_nb);
#endif

	return 0;
}
late_initcall(mt6785_spm_suspend_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MediaTek MT6785 SPM Deep-Sleep Suspend Driver");
