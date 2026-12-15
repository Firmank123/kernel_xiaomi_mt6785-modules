/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2020 MediaTek Inc.
 */

#include <linux/mutex.h>

#include <linux/io.h>
#include <linux/ktime.h>

#include "adsp_ipi.h"
#include "adsp_platform.h"
#include "adsp_core.h"
#include "adsp_platform_driver.h"
#include "adsp_excep.h"

#include <adsp_ipi_queue.h>
#include <audio_ipi_platform.h>
#include <audio_messenger_ipi.h>

#include "adsp_reg.h"

static int (*ipi_queue_recv_msg_hanlder)(
	uint32_t core_id, /* enum adsp_core_id */
	uint32_t ipi_id,  /* enum adsp_ipi_id */
	void *buf,
	uint32_t len,
	void (*ipi_handler)(int ipi_id, void *buf, unsigned int len));

void hook_ipi_queue_recv_msg_hanlder(
	int (*recv_msg_hanlder)(
		uint32_t core_id, /* enum adsp_core_id */
		uint32_t ipi_id,  /* enum adsp_ipi_id */
		void *buf,
		uint32_t len,
		void (*ipi_handler)(int ipi_id, void *buf, unsigned int len)))
{
	ipi_queue_recv_msg_hanlder = recv_msg_hanlder;
}
EXPORT_SYMBOL(hook_ipi_queue_recv_msg_hanlder);

void unhook_ipi_queue_recv_msg_hanlder(void)
{
	ipi_queue_recv_msg_hanlder = NULL;
}
EXPORT_SYMBOL(unhook_ipi_queue_recv_msg_hanlder);

/*
 * =============================================================================
 *                     log
 * =============================================================================
 */

#ifdef pr_fmt
#undef pr_fmt
#endif
#define pr_fmt(fmt) "[IPI][IPC] %s(), " fmt "\n", __func__

char *adsp_core_ids[ADSP_CORE_TOTAL] = {"ADSP A"};

#define PRINT_THRESHOLD 10000

struct adsp_ipi_desc adsp_ipi_desc[ADSP_NR_IPI];
struct ipi_ctrl_s adsp_ipi_ctrl;

/*
 * find an ipi handler and invoke it
 */
void adsp_ipi_handler(int irq, void *data, int cid)
{
	struct adsp_priv *pdata = (struct adsp_priv *)data;
	struct ipi_ctrl_s *ctrl;
	struct adsp_share_obj *recv_obj;

	enum adsp_ipi_id ipi_id;
	u8 share_buf[ADSP_IPC_BUF_SIZE - 16];
	u32 len;

	ktime_t start_time;
	s64 stop_time;

	start_time = ktime_get();

	if (!pdata) {
		pr_err("%s pdata[%p]\n", __func__, pdata);
		return;
	}
	if (pdata->id >= ADSP_CORE_TOTAL) {
		pr_err("%s core_id[%d] is invalid\n", __func__, pdata->id);
		return;
	}

	ctrl = pdata->ipi_ctrl;
	recv_obj = ctrl->recv_obj;
	ipi_id = recv_obj->id;
	len = recv_obj->len;
	memcpy_fromio(share_buf,
			(void *)recv_obj->share_buf, len);
	adsp_mt_clr_sysirq(cid);

	if (ipi_id >= ADSP_NR_IPI || ipi_id < 0)
		pr_debug("[ADSP] A ipi handler id abnormal, id=%d", ipi_id);
	else if (adsp_ipi_desc[ipi_id].handler) {

		if (ipi_id == ADSP_IPI_ADSP_A_READY ||
		    ipi_id == ADSP_IPI_DVFS_SUSPEND ||
		    ipi_id == ADSP_IPI_LOGGER_INIT ||
		    !ipi_queue_recv_msg_hanlder) {
			/*
			 * adsp_ready & logger init ipi bypass send to ipi
			 * queue and do callback directly. (which will in isr)
			 * Must ensure the callback can do in isr
			 */
			adsp_ipi_desc[ipi_id].handler(ipi_id, share_buf, len);
		} else {
			ipi_queue_recv_msg_hanlder(
				cid, ipi_id, share_buf, len,
				adsp_ipi_desc[ipi_id].handler);
		}
	} else {
		pr_debug("[ADSP] A ipi handler is null or abnormal, id=%d",
			 ipi_id);
	}

	stop_time = ktime_us_delta(ktime_get(), start_time);
	if (stop_time > 1000) /* 1 ms */
		pr_notice("IPC ISR %lld us too long!!", stop_time);
}

/*
 * ipi initialize
 */
void adsp_ipi_init(void)
{
	struct adsp_priv *pdata = get_adsp_core_by_id(ADSP_A_ID);
	struct ipi_ctrl_s *ctrl = NULL;
	void __iomem *base = adsp_get_sharedmem_base(pdata, ADSP_SHAREDMEM_IPCBUF);

	pdata->ipi_ctrl = &adsp_ipi_ctrl;
	ctrl = pdata->ipi_ctrl;
	mutex_init(&ctrl->lock);
	ctrl->recv_obj = (struct adsp_share_obj *)base;
	ctrl->send_obj = ctrl->recv_obj + 1;
	pr_debug("[adsp_ipi]ctrl->recv_obj = 0x%p\n", ctrl->recv_obj);
	pr_debug("[adsp_ipi]ctrl->send_obj = 0x%p\n", ctrl->send_obj);
}

/*
 * API let apps can register an ipi handler to receive IPI
 * @param id:      IPI ID
 * @param handler:  IPI handler
 * @param name:  IPI name
 */
enum adsp_ipi_status adsp_ipi_registration(
	enum adsp_ipi_id id,
	void (*ipi_handler)(int id, void *data, unsigned int len),
	const char *name)
{
	if (id < ADSP_NR_IPI && id >= 0) {
		adsp_ipi_desc[id].name = name;

		if (ipi_handler == NULL)
			return ADSP_IPI_ERROR;

		adsp_ipi_desc[id].handler = ipi_handler;
		return ADSP_IPI_DONE;
	} else
		return ADSP_IPI_ERROR;
}
EXPORT_SYMBOL_GPL(adsp_ipi_registration);

/*
 * API let apps unregister an ipi handler
 * @param id:      IPI ID
 */
enum adsp_ipi_status adsp_ipi_unregistration(enum adsp_ipi_id id)
{
	if (id < ADSP_NR_IPI && id >= 0) {
		adsp_ipi_desc[id].name = "";
		adsp_ipi_desc[id].handler = NULL;
		return ADSP_IPI_DONE;
	} else
		return ADSP_IPI_ERROR;
}
EXPORT_SYMBOL_GPL(adsp_ipi_unregistration);

/*
 * API for apps to send an IPI to adsp
 * @param id:   IPI ID
 * @param buf:  the pointer of data
 * @param len:  data length
 * @param wait: If true, wait (atomically) until data have been gotten by Host
 * @param len:  data length
 */
enum adsp_ipi_status adsp_ipi_send(enum adsp_ipi_id id, void *buf,
				   unsigned int  len, unsigned int wait,
				   enum adsp_core_id adsp_id)
{
	return adsp_push_message(id, buf, len,
				 wait ? ADSP_IPI_QUEUE_DEFAULT_WAIT_MS : 0,
				 adsp_id);
}


enum adsp_ipi_status adsp_ipi_send_ipc(enum adsp_ipi_id id, void *buf,
				       unsigned int  len, unsigned int wait,
				       unsigned int  adsp_id)
{
	struct adsp_priv *pdata = get_adsp_core_by_id(adsp_id);
	struct ipi_ctrl_s *ctrl;
	struct adsp_share_obj *send_obj;
	struct ipi_msg_t *p_ipi_msg = NULL;
	ktime_t start_time;
	s64     time_ipc_us;
	static bool busy_log_flag;
	static u8 share_buf[ADSP_IPC_BUF_SIZE - 16];

	if (unlikely(!pdata))
		return -EACCES;
	ctrl = pdata->ipi_ctrl;
	send_obj = ctrl->send_obj;

	if (in_interrupt() && wait) {
		pr_info("adsp_ipi_send: cannot use in isr");
		return ADSP_IPI_ERROR;
	}

	if (len > sizeof(send_obj->share_buf) || buf == NULL) {
		pr_info("adsp_ipi_send: %s buffer error",
			adsp_core_ids[pdata->id]);
		return ADSP_IPI_ERROR;
	}

	if (mutex_trylock(&ctrl->lock) == 0) {
		pr_info("adsp_ipi_send:%s %d mutex_trylock busy,owner=%d",
			adsp_core_ids[pdata->id], id,
			ctrl->ipi_mutex_owner);
		return ADSP_IPI_BUSY;
	}

	/* get adsp ipi mutex owner */
	ctrl->ipi_mutex_owner = id;

	if (adsp_mt_check_sw_int(pdata->id) > 0) {
		if (busy_log_flag == false) {
			busy_log_flag = true;
			p_ipi_msg = (struct ipi_msg_t *)share_buf;
			if (p_ipi_msg->magic == IPI_MSG_MAGIC_NUMBER)
				DUMP_IPI_MSG("busy. ipc owner", p_ipi_msg);
			else
				pr_info("adsp_ipi_send: %s %d host to adsp busy, ipi last time = %d",
					adsp_core_ids[pdata->id], id,
					ctrl->ipi_owner);
		}
		mutex_unlock(&ctrl->lock);
		return ADSP_IPI_BUSY;
	}
	busy_log_flag = false;

	/* get adsp ipi send owner */
	ctrl->ipi_owner = id;

	memcpy(share_buf, buf, len);
	memcpy_toio((void *)send_obj->share_buf, buf, len);

	send_obj->len = len;
	send_obj->id = id;
	dsb(SY);

	/* send host to adsp ipi */
	adsp_mt_set_sw_int(pdata->id);

	if (wait) {
		start_time = ktime_get();
		while (adsp_mt_check_sw_int(pdata->id) > 0) {
			time_ipc_us = ktime_us_delta(ktime_get(), start_time);
			if (time_ipc_us > 1000) /* 1 ms */
				break;
		}
	}

#ifdef Liang_Check
	if (adsp_awake_unlock(pdata->id) == -1)
		pr_debug("adsp_ipi_send: awake unlock fail");
#endif
	mutex_unlock(&ctrl->lock);

	return ADSP_IPI_DONE;
}
EXPORT_SYMBOL_GPL(adsp_ipi_send);

