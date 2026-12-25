// SPDX-License-Identifier: GPL-2.0
/*
 * Minimal /proc/m4u compatibility node for legacy MTK secure video blobs on
 * the 6.6 MT6785 port.
 *
 * On 4.19 the vendor AVCSecureVdecCA (TLC helper used by libvcodecdrv_v3a)
 * opens /proc/m4u and issues MTK_M4U_T_SEC_INIT. The 4.19 M4U driver then
 * opens the Microtrust M4U TA and sends CMD_M4UTL_INIT with the normal-world
 * MM IOMMU page table PA so that secure world can set up its secure bank.
 * The 6.6 kernel has no /proc/m4u or M4U TA init path at all, so port the
 * same M4U TA handshake and feed it the page table PA from mtk_iommu.
 */

#define pr_fmt(fmt) "[m4u_compat] " fmt

#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/ioctl.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/stddef.h>
#include <linux/string.h>
#include <linux/types.h>

#include "tee_client_api.h"

#define MTK_M4U_MAGICNO				'g'
#define MTK_M4U_T_SEC_INIT			_IOW(MTK_M4U_MAGICNO, 50, int)

#define M4U_TA_UUID_STRING			"98fb95bcb4bf42d26473eae48690d7ea"
#define M4U_TA_UUID \
	{0x98fb95bc, 0xb4bf, 0x42d2, \
	 {0x64, 0x73, 0xea, 0xe4, 0x86, 0x90, 0xd7, 0xea} }

#define M4U_PORT_NR				114
#define TZ_M4U_MAX_MEM_CHUNK_NR			2

#define CMD_M4U_MAGIC				0x77880000
enum m4u_cmd {
	CMD_M4U_ADD = CMD_M4U_MAGIC,
	CMD_M4U_CFG_PORT,
	CMD_M4U_MAP_NONSEC_BUFFER,
	CMD_M4U_SEC_INIT,
	CMD_M4U_ALLOC_MVA,
	CMD_M4U_DEALLOC_MVA,
	CMD_M4U_REG_BACKUP,
	CMD_M4U_REG_RESTORE,
	CMD_M4U_PRINT_PORT,
	CMD_M4U_DUMP_SEC_PGTABLE,
	CMD_M4UTL_INIT,
};

struct m4u_sec_mem_param {
	uint64_t pa[TZ_M4U_MAX_MEM_CHUNK_NR];
	uint64_t sz[TZ_M4U_MAX_MEM_CHUNK_NR];
	uint64_t mva[TZ_M4U_MAX_MEM_CHUNK_NR];
	unsigned int nr;
};

struct m4u_init_param {
	unsigned long long nonsec_pt_pa;
	int l2_en;
	unsigned int sec_pt_pa;
	struct m4u_sec_mem_param sec_mem;
	unsigned int chunk_nr;
	int reinit;
};

/*
 * Must keep the exact layout of the 4.19
 * drivers/misc/mediatek/m4u/mt6785/tz_m4u.h struct m4u_msg: the TA reads this
 * fixed-size shared memory block (472 bytes on MT6785).
 */
struct m4u_msg {
	unsigned int cmd;
	unsigned int retval_for_tbase;
	unsigned int rsp;
	unsigned int iommu_type;
	union {
		struct m4u_init_param init_param;
		struct m4u_sec_mem_param sec_mem_param;
		unsigned int port_array_param[M4U_PORT_NR];
	};
};

_Static_assert(sizeof(struct m4u_msg) == 472, "m4u_msg ABI mismatch");

struct m4u_sec_gp_context {
	struct TEEC_UUID uuid;
	struct TEEC_Context ctx;
	struct TEEC_Session session;
	struct TEEC_SharedMemory shared_mem;
	struct mutex ctx_lock;
	int init;
};

struct m4u_sec_context {
	const char *name;
	struct m4u_msg *m4u_msg;
	void *imp;
};

extern u64 mtk_iommu_get_mm_pgd_pa(void);

static DEFINE_MUTEX(g_m4u_sec_init);
static bool m4u_tee_en;

static struct m4u_sec_gp_context m4u_gp_ta_ctx = {
	.uuid = (struct TEEC_UUID)M4U_TA_UUID,
	.ctx_lock = __MUTEX_INITIALIZER(m4u_gp_ta_ctx.ctx_lock),
};

static struct m4u_sec_context m4u_ta_ctx;

static void m4u_sec_set_context(void)
{
	m4u_ta_ctx.name = "m4u_ta";
	m4u_ta_ctx.imp = &m4u_gp_ta_ctx;
}

static int m4u_exec_session(struct m4u_sec_context *ctx)
{
	struct m4u_sec_gp_context *gp_ctx = ctx->imp;
	struct TEEC_Operation op;
	TEEC_Result ret;

	if (!ctx->m4u_msg) {
		pr_err("%s: TCI/DCI error\n", __func__);
		return -EINVAL;
	}

	memset(&op, 0, sizeof(op));
	op.paramTypes = TEEC_PARAM_TYPES(TEEC_MEMREF_PARTIAL_INPUT,
					 TEEC_NONE, TEEC_NONE, TEEC_NONE);
	op.params[0].memref.parent = &gp_ctx->shared_mem;
	op.params[0].memref.offset = 0;
	op.params[0].memref.size = gp_ctx->shared_mem.size;

	ret = TEEC_InvokeCommand(&gp_ctx->session, ctx->m4u_msg->cmd,
				 &op, NULL);
	if (ret != TEEC_SUCCESS) {
		pr_err("M4U TA cmd 0x%x failed: 0x%x\n", ctx->m4u_msg->cmd, ret);
		return -EIO;
	}

	pr_info("M4U TA cmd 0x%x ok, rsp=0x%x\n",
		ctx->m4u_msg->cmd, ctx->m4u_msg->rsp);

	return 0;
}

static int m4u_sec_gp_init(struct m4u_sec_context *ctx)
{
	struct m4u_sec_gp_context *gp_ctx = ctx->imp;
	TEEC_Result ret;

	ret = TEEC_InitializeContext(M4U_TA_UUID_STRING, &gp_ctx->ctx);
	if (ret != TEEC_SUCCESS) {
		pr_err("TEEC_InitializeContext failed: 0x%x\n", ret);
		return -EIO;
	}

	memset(&gp_ctx->shared_mem, 0, sizeof(gp_ctx->shared_mem));
	gp_ctx->shared_mem.size = sizeof(struct m4u_msg);
	gp_ctx->shared_mem.flags = TEEC_MEM_INPUT;

	ret = TEEC_AllocateSharedMemory(&gp_ctx->ctx, &gp_ctx->shared_mem);
	if (ret != TEEC_SUCCESS) {
		pr_err("TEEC_AllocateSharedMemory failed: 0x%x\n", ret);
		goto err_finalize;
	}

	ctx->m4u_msg = gp_ctx->shared_mem.buffer;
	if (!ctx->m4u_msg) {
		pr_err("m4u_msg is NULL\n");
		ret = TEEC_ERROR_OUT_OF_MEMORY;
		goto err_release;
	}

	if (!gp_ctx->init) {
		ret = TEEC_OpenSession(&gp_ctx->ctx, &gp_ctx->session,
				       &gp_ctx->uuid, TEEC_LOGIN_PUBLIC,
				       NULL, NULL, NULL);
		if (ret != TEEC_SUCCESS) {
			pr_err("TEEC_OpenSession(M4U TA) failed: 0x%x\n", ret);
			goto err_release;
		}
		gp_ctx->init = 1;
	}

	pr_info("M4U TA session opened\n");
	return 0;

err_release:
	TEEC_ReleaseSharedMemory(&gp_ctx->shared_mem);
	ctx->m4u_msg = NULL;
err_finalize:
	TEEC_FinalizeContext(&gp_ctx->ctx);
	return -EIO;
}

static int m4u_sec_gp_deinit(struct m4u_sec_context *ctx)
{
	struct m4u_sec_gp_context *gp_ctx = ctx->imp;

	TEEC_ReleaseSharedMemory(&gp_ctx->shared_mem);
	TEEC_CloseSession(&gp_ctx->session);
	TEEC_FinalizeContext(&gp_ctx->ctx);
	gp_ctx->init = 0;
	ctx->m4u_msg = NULL;
	return 0;
}

static struct m4u_sec_context *m4u_sec_ctx_get(void)
{
	struct m4u_sec_context *ctx = &m4u_ta_ctx;
	struct m4u_sec_gp_context *gp_ctx = ctx->imp;

	if (!gp_ctx->init) {
		pr_err("%s: before init\n", __func__);
		return NULL;
	}
	mutex_lock(&gp_ctx->ctx_lock);
	return ctx;
}

static void m4u_sec_ctx_put(struct m4u_sec_context *ctx)
{
	struct m4u_sec_gp_context *gp_ctx = ctx->imp;

	mutex_unlock(&gp_ctx->ctx_lock);
}

static int __m4u_sec_init(void)
{
	struct m4u_sec_context *ctx;
	u64 pt_pa_nonsec = mtk_iommu_get_mm_pgd_pa();
	int ret;

	if (!pt_pa_nonsec) {
		pr_err("MM IOMMU page table PA unavailable\n");
		return -ENODEV;
	}

	ctx = m4u_sec_ctx_get();
	if (!ctx)
		return -EFAULT;

	memset(ctx->m4u_msg, 0, sizeof(*ctx->m4u_msg));
	ctx->m4u_msg->cmd = CMD_M4UTL_INIT;
	ctx->m4u_msg->init_param.nonsec_pt_pa = pt_pa_nonsec;
	ctx->m4u_msg->init_param.l2_en = 1;
	ctx->m4u_msg->init_param.sec_pt_pa = 0;

	pr_info("CMD_M4UTL_INIT nonsec_pt_pa=0x%llx l2_en=%d\n",
		pt_pa_nonsec, ctx->m4u_msg->init_param.l2_en);

	ret = m4u_exec_session(ctx);
	m4u_sec_ctx_put(ctx);
	return ret;
}

int m4u_sec_init(void)
{
	int ret;

	mutex_lock(&g_m4u_sec_init);
	if (m4u_tee_en) {
		pr_info("re-initiating M4U TA\n");
		goto reinit;
	}

	m4u_sec_set_context();
	ret = m4u_sec_gp_init(&m4u_ta_ctx);
	if (ret) {
		mutex_unlock(&g_m4u_sec_init);
		return ret;
	}
	m4u_tee_en = true;

reinit:
	ret = __m4u_sec_init();
	if (ret) {
		m4u_tee_en = false;
		m4u_sec_gp_deinit(&m4u_ta_ctx);
		pr_err("m4u_sec_init failed: %d\n", ret);
		mutex_unlock(&g_m4u_sec_init);
		return ret;
	}

	pr_info("M4U TA secure init done\n");
	mutex_unlock(&g_m4u_sec_init);
	return 0;
}
EXPORT_SYMBOL_GPL(m4u_sec_init);

static long m4u_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int ret;

	switch (cmd) {
	case MTK_M4U_T_SEC_INIT:
		pr_info("MTK_M4U_T_SEC_INIT from %s\n", current->comm);
		ret = m4u_sec_init();
		break;
	default:
		pr_err("unsupported ioctl 0x%x from %s\n", cmd, current->comm);
		ret = -EINVAL;
		break;
	}

	return ret;
}

#if IS_ENABLED(CONFIG_COMPAT)
static long m4u_compat_ioctl(struct file *filp, unsigned int cmd,
			     unsigned long arg)
{
	if (cmd == MTK_M4U_T_SEC_INIT)
		return m4u_ioctl(filp, cmd, arg);
	return -ENOIOCTLCMD;
}
#endif

static const struct proc_ops m4u_proc_ops = {
	.proc_ioctl = m4u_ioctl,
#if IS_ENABLED(CONFIG_COMPAT)
	.proc_compat_ioctl = m4u_compat_ioctl,
#endif
};

static int __init m4u_compat_init(void)
{
	if (!proc_create("m4u", 0644, NULL, &m4u_proc_ops)) {
		pr_err("failed to create /proc/m4u\n");
		return -ENOMEM;
	}
	pr_info("/proc/m4u created\n");
	return 0;
}
late_initcall_sync(m4u_compat_init);

MODULE_LICENSE("GPL");
