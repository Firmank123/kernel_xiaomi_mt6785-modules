// SPDX-License-Identifier: GPL-2.0-only

#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_platform.h>
#include <linux/hex.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/unaligned.h>

#include <tcpci.h>
#include <tcpm.h>

#include "mtk_cp_direct_charge.h"

#define XIAOMI_PD_SVID		0x2717
#define XIAOMI_PD_REQUEST	0x100
#define XIAOMI_PD_WORDS		4
#define XIAOMI_PD_VERIFY_WAIT_MS 2500

enum xiaomi_pd_command {
	XIAOMI_PD_DISCONNECT,
	XIAOMI_PD_CHARGER_VERSION,
	XIAOMI_PD_CHARGER_VOLTAGE,
	XIAOMI_PD_CHARGER_TEMP,
	XIAOMI_PD_SESSION_SEED,
	XIAOMI_PD_AUTHENTICATION,
	XIAOMI_PD_VERIFIED,
	XIAOMI_PD_CONNECT = 8,
	XIAOMI_PD_NAK,
};

struct xiaomi_pd_session {
	u32 generation;
	u32 response[XIAOMI_PD_WORDS];
	unsigned long ready_jiffies;
	u16 svid;
	u16 id;
	u8 reply;
	bool ready;
	bool verifying;
	bool authenticated;
	bool verified;
	bool digest_received;
};

struct xiaomi_pd_auth {
	struct tcpc_device *tcpc;
	struct notifier_block notifier;
	struct power_supply *usb;
	struct class *adapter_class;
	struct device *adapter_dev;
	/* TCPM may deliver a state notification while a request blocks. */
	struct mutex request_lock;
	struct mutex state_lock;
	struct xiaomi_pd_session session;
};

static bool xiaomi_pd_session_active(const struct xiaomi_pd_session *session, u32 generation)
{
	return session->ready && session->generation == generation;
}

static bool xiaomi_pd_update_session(struct xiaomi_pd_session *session, bool ready, u32 generation)
{
	bool changed = ready != session->ready || (ready && generation != session->generation);

	if (!ready || changed)
		*session = (struct xiaomi_pd_session) {
			.generation = generation,
			.ready_jiffies = ready ? jiffies : 0,
			.ready = ready,
			.reply = ready ? XIAOMI_PD_CONNECT : XIAOMI_PD_DISCONNECT,
		};

	return changed;
}

static int xiaomi_pd_build_vdm(const char *buf, size_t count,
			       struct tcp_dpm_custom_vdm_data *vdm)
{
	u8 bytes[XIAOMI_PD_WORDS * sizeof(u32)];
	size_t size;
	unsigned int i;
	u8 command;
	int ret = 0;

	if (count < 3 || buf[1] != ',' || buf[0] < '1' || buf[0] > '6')
		return -EINVAL;

	command = buf[0] - '0';
	if (buf[count - 1] == '\n')
		count--;
	buf += 2;
	count -= 2;
	*vdm = (struct tcp_dpm_custom_vdm_data) {
		.wait_resp = true,
		.cnt = 1,
		.data[0] = PD_UVDM_HDR(XIAOMI_PD_SVID, XIAOMI_PD_REQUEST | command),
	};

	if (command <= XIAOMI_PD_CHARGER_TEMP)
		return count == 4 && !memcmp(buf, "null", 4) ? 0 : -EINVAL;

	size = command == XIAOMI_PD_VERIFIED ? sizeof(u32) : sizeof(bytes);
	if (count != size * 2 || hex2bin(bytes, buf, size)) {
		ret = -EINVAL;
		goto clear;
	}

	/* The verification result uses the legacy little-endian flag word. */
	if (command == XIAOMI_PD_VERIFIED) {
		vdm->data[1] = get_unaligned_le32(bytes);
		if (vdm->data[1] > 1) {
			ret = -EINVAL;
			goto clear;
		}
	} else {
		for (i = 0; i < XIAOMI_PD_WORDS; i++)
			vdm->data[i + 1] = get_unaligned_be32(bytes + i * sizeof(u32));
	}
	vdm->cnt += size / sizeof(u32);

clear:
	memzero_explicit(bytes, sizeof(bytes));
	return ret;
}

static int xiaomi_pd_record_reply(struct xiaomi_pd_session *session, u32 generation,
				 u8 command, const struct tcp_dpm_custom_vdm_data *vdm)
{
	unsigned int words = 0;

	if (!xiaomi_pd_session_active(session, generation))
		return -ENOTCONN;

	if (command == XIAOMI_PD_SESSION_SEED || command == XIAOMI_PD_AUTHENTICATION) {
		session->authenticated = false;
		session->verified = false;
		session->digest_received = false;
	}
	if (command <= XIAOMI_PD_CHARGER_TEMP)
		words = 1;
	else if (command == XIAOMI_PD_AUTHENTICATION)
		words = XIAOMI_PD_WORDS;

	memset(session->response, 0, sizeof(session->response));
	if (vdm->cnt < words + 1 || vdm->cnt > PD_DATA_OBJ_SIZE ||
	    PD_VDM_HDR_VID(vdm->data[0]) != XIAOMI_PD_SVID ||
	    (vdm->data[0] & BIT(15)) || (vdm->data[0] & 0xff) != command) {
		session->reply = XIAOMI_PD_NAK;
		return -EPROTO;
	}

	memcpy(session->response, &vdm->data[1], words * sizeof(u32));
	session->reply = command;
	if (command == XIAOMI_PD_AUTHENTICATION)
		session->digest_received = true;

	return 0;
}

static int xiaomi_pd_can_verify(const struct xiaomi_pd_session *session, u32 generation)
{
	if (!xiaomi_pd_session_active(session, generation))
		return -ENOTCONN;
	if (session->svid != XIAOMI_PD_SVID || !session->digest_received)
		return -EPERM;
	return 0;
}

static bool xiaomi_pd_ready(struct xiaomi_pd_auth *pd)
{
	bool ready;

	mutex_lock(&pd->state_lock);
	ready = xiaomi_pd_session_active(&pd->session, tcpc_pd_session_id(pd->tcpc));
	mutex_unlock(&pd->state_lock);
	return ready;
}

static int xiaomi_pd_get_identity(struct xiaomi_pd_auth *pd, u32 *generation,
				  u16 *svid, u16 *id)
{
	struct tcpm_svid_list svids;
	struct pd_source_cap_ext cap = {};
	u32 vdos[VDO_MAX_NR];
	unsigned int i;

	mutex_lock(&pd->state_lock);
	*generation = tcpc_pd_session_id(pd->tcpc);
	if (!xiaomi_pd_session_active(&pd->session, *generation)) {
		mutex_unlock(&pd->state_lock);
		return -ENOTCONN;
	}
	*svid = pd->session.svid;
	*id = pd->session.id;
	mutex_unlock(&pd->state_lock);
	if (*svid)
		return 0;

	if (tcpm_inquire_pd_partner_inform(pd->tcpc, vdos) == TCPM_SUCCESS) {
		*svid = vdos[0] & 0xffff;
		*id = vdos[2] & 0xffff;
		if (tcpm_inquire_pd_partner_svids(pd->tcpc, &svids) == TCPM_SUCCESS) {
			for (i = 0; i < min_t(unsigned int, svids.cnt, ARRAY_SIZE(svids.svids)); i++) {
				if (svids.svids[i] == XIAOMI_PD_SVID) {
					*svid = XIAOMI_PD_SVID;
					break;
				}
			}
		}
	} else if (tcpm_dpm_pd_get_source_cap_ext(pd->tcpc, NULL, &cap) == TCPM_SUCCESS) {
		*svid = cap.vid;
		*id = cap.pid;
	} else {
		return -EIO;
	}

	mutex_lock(&pd->state_lock);
	if (!xiaomi_pd_session_active(&pd->session, *generation) ||
	    !tcpc_pd_session_matches(pd->tcpc, *generation)) {
		mutex_unlock(&pd->state_lock);
		return -ENOTCONN;
	}
	pd->session.svid = *svid;
	pd->session.id = *id;
	mutex_unlock(&pd->state_lock);

	return 0;
}

static ssize_t xiaomi_pd_show_identity(struct device *dev, char *buf, bool show_svid)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	u32 generation;
	u16 svid, id;
	int ret;

	mutex_lock(&pd->request_lock);
	ret = xiaomi_pd_get_identity(pd, &generation, &svid, &id);
	mutex_unlock(&pd->request_lock);
	if (show_svid)
		return sysfs_emit(buf, "%04x\n", ret ? 0 : svid);
	return sysfs_emit(buf, "%08x\n", ret ? 0 : id);
}

static ssize_t adapter_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return xiaomi_pd_show_identity(dev, buf, false);
}
static DEVICE_ATTR_RO(adapter_id);

static ssize_t adapter_svid_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return xiaomi_pd_show_identity(dev, buf, true);
}
static DEVICE_ATTR_RO(adapter_svid);

static ssize_t current_pr_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", xiaomi_pd_ready(pd) ? "sink" : "none");
}
static DEVICE_ATTR_RO(current_pr);

static ssize_t current_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", xiaomi_pd_ready(pd) ? "SNK_Ready" : "UNKNOWN");
}
static DEVICE_ATTR_RO(current_state);

static ssize_t pdo2_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	struct tcpm_power_cap caps;
	u32 pdo = 0;

	if (xiaomi_pd_ready(pd) &&
	    tcpm_inquire_pd_source_cap(pd->tcpc, &caps) == TCPM_SUCCESS && caps.cnt >= 2)
		pdo = caps.pdos[1];
	return sysfs_emit(buf, "%08x\n", pdo);
}
static DEVICE_ATTR_RO(pdo2);

static ssize_t request_vdm_cmd_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	const struct xiaomi_pd_session *session = &pd->session;
	const u32 *data = session->response;
	ssize_t len;

	mutex_lock(&pd->state_lock);
	if (!tcpc_pd_session_matches(pd->tcpc, session->generation)) {
		len = sysfs_emit(buf, "%u,Null\n", XIAOMI_PD_DISCONNECT);
		goto out;
	}
	switch (session->reply) {
	case XIAOMI_PD_CHARGER_VERSION:
		len = sysfs_emit(buf, "%u,%x\n", session->reply, data[0]);
		break;
	case XIAOMI_PD_CHARGER_VOLTAGE:
		len = sysfs_emit(buf, "%u,%u\n", session->reply, (data[0] & 0xffff) * 10000);
		break;
	case XIAOMI_PD_CHARGER_TEMP:
		len = sysfs_emit(buf, "%u,%u\n", session->reply, (data[0] & 0xffff) * 10);
		break;
	case XIAOMI_PD_AUTHENTICATION:
		len = sysfs_emit(buf, "%u,%08x%08x%08x%08x\n", session->reply,
				 data[0], data[1], data[2], data[3]);
		break;
	default:
		len = sysfs_emit(buf, "%u,Null\n", session->reply);
		break;
	}
out:
	mutex_unlock(&pd->state_lock);

	return len;
}

static ssize_t request_vdm_cmd_store(struct device *dev, struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	struct tcp_dpm_custom_vdm_data vdm;
	u32 generation;
	u16 svid, id;
	u8 command;
	int ret;

	ret = xiaomi_pd_build_vdm(buf, count, &vdm);
	if (ret)
		return ret;
	command = vdm.data[0] & 0xff;

	mutex_lock(&pd->request_lock);
	ret = xiaomi_pd_get_identity(pd, &generation, &svid, &id);
	if (ret)
		goto out;
	if (svid != XIAOMI_PD_SVID) {
		ret = -EOPNOTSUPP;
		goto out;
	}

	if (tcpm_dpm_send_custom_vdm_for_session(pd->tcpc, &vdm, generation) != TCPM_SUCCESS)
		vdm.cnt = 0;
	mutex_lock(&pd->state_lock);
	if (tcpc_pd_session_matches(pd->tcpc, generation))
		ret = xiaomi_pd_record_reply(&pd->session, generation, command, &vdm);
	else
		ret = -ENOTCONN;
	mutex_unlock(&pd->state_lock);
out:
	mutex_unlock(&pd->request_lock);
	memzero_explicit(&vdm, sizeof(vdm));
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_RW(request_vdm_cmd);

static ssize_t verify_process_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	bool verifying;

	mutex_lock(&pd->state_lock);
	verifying = pd->session.verifying &&
		    tcpc_pd_session_matches(pd->tcpc, pd->session.generation);
	mutex_unlock(&pd->state_lock);
	return sysfs_emit(buf, "%u\n", verifying);
}

static ssize_t verify_process_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct xiaomi_pd_auth *pd = dev_get_drvdata(dev);
	bool verifying;
	int ret;

	ret = kstrtobool(buf, &verifying);
	if (ret)
		return ret;

	mutex_lock(&pd->state_lock);
	if (verifying && !xiaomi_pd_session_active(&pd->session, tcpc_pd_session_id(pd->tcpc)))
		ret = -ENOTCONN;
	else
		pd->session.verifying = verifying;
	mutex_unlock(&pd->state_lock);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_RW(verify_process);

static ssize_t xiaomi_pd_show_result(struct xiaomi_pd_auth *pd, char *buf, bool after_refresh)
{
	bool result;

	mutex_lock(&pd->state_lock);
	result = (after_refresh ? pd->session.verified : pd->session.authenticated) &&
		 tcpc_pd_session_matches(pd->tcpc, pd->session.generation);
	mutex_unlock(&pd->state_lock);
	return sysfs_emit(buf, "%u\n", result);
}

static ssize_t xiaomi_pd_store_result(struct xiaomi_pd_auth *pd, const char *buf, size_t count,
				    bool refresh_caps)
{
	struct xiaomi_pd_session *session = &pd->session;
	bool refresh = false;
	u32 generation;
	bool success;
	int ret;

	ret = kstrtobool(buf, &success);
	if (ret)
		return ret;

	mutex_lock(&pd->request_lock);
	mutex_lock(&pd->state_lock);
	generation = tcpc_pd_session_id(pd->tcpc);
	if (success) {
		ret = xiaomi_pd_can_verify(session, generation);
		if (!ret && !refresh_caps)
			session->authenticated = true;
		refresh = !ret && refresh_caps && !session->verified;
	} else {
		session->authenticated = false;
		session->verified = false;
		session->digest_received = false;
		if (session->reply == XIAOMI_PD_AUTHENTICATION) {
			session->reply = XIAOMI_PD_NAK;
			memset(session->response, 0, sizeof(session->response));
		}
	}
	mutex_unlock(&pd->state_lock);
	if (!refresh)
		goto out;

	ret = tcpm_dpm_get_source_cap_for_session(pd->tcpc, generation);
	mutex_lock(&pd->state_lock);
	if (!xiaomi_pd_session_active(session, generation) ||
	    !tcpc_pd_session_matches(pd->tcpc, generation)) {
		ret = -ENOTCONN;
	} else if (ret != TCPM_SUCCESS) {
		ret = -EIO;
	} else {
		session->verified = true;
		session->reply = XIAOMI_PD_VERIFIED;
		memset(session->response, 0, sizeof(session->response));
	}
	mutex_unlock(&pd->state_lock);
out:
	mutex_unlock(&pd->request_lock);
	if (ret)
		return ret;
	return count;
}

static ssize_t usbpd_verifed_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return xiaomi_pd_show_result(dev_get_drvdata(dev), buf, true);
}

static ssize_t usbpd_verifed_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	return xiaomi_pd_store_result(dev_get_drvdata(dev), buf, count, true);
}
/* The spelling is part of the batterysecret ABI. */
static DEVICE_ATTR_RW(usbpd_verifed);

static struct attribute *xiaomi_pd_adapter_attrs[] = {
	&dev_attr_adapter_id.attr,
	&dev_attr_adapter_svid.attr,
	&dev_attr_current_pr.attr,
	&dev_attr_current_state.attr,
	&dev_attr_pdo2.attr,
	&dev_attr_request_vdm_cmd.attr,
	&dev_attr_usbpd_verifed.attr,
	&dev_attr_verify_process.attr,
	NULL,
};
ATTRIBUTE_GROUPS(xiaomi_pd_adapter);

static ssize_t real_type_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct xiaomi_pd_auth *pd = power_supply_get_drvdata(psy);

	return sysfs_emit(buf, "%s\n", xiaomi_pd_ready(pd) ? "USB_PD" : "Unknown");
}
static DEVICE_ATTR_RO(real_type);

static ssize_t pd_authentication_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);

	return xiaomi_pd_show_result(power_supply_get_drvdata(psy), buf, false);
}

static ssize_t pd_authentication_store(struct device *dev, struct device_attribute *attr,
				       const char *buf, size_t count)
{
	struct power_supply *psy = dev_get_drvdata(dev);

	return xiaomi_pd_store_result(power_supply_get_drvdata(psy), buf, count, false);
}
static DEVICE_ATTR_RW(pd_authentication);

static struct attribute *xiaomi_pd_usb_attrs[] = {
	&dev_attr_real_type.attr,
	&dev_attr_pd_authentication.attr,
	NULL,
};
ATTRIBUTE_GROUPS(xiaomi_pd_usb);

static enum power_supply_property xiaomi_pd_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static int xiaomi_pd_usb_get_property(struct power_supply *psy, enum power_supply_property prop,
				      union power_supply_propval *val)
{
	struct xiaomi_pd_auth *pd = power_supply_get_drvdata(psy);

	if (prop != POWER_SUPPLY_PROP_ONLINE)
		return -EINVAL;
	val->intval = xiaomi_pd_ready(pd);
	return 0;
}

static const struct power_supply_desc xiaomi_pd_usb_desc = {
	.name = "usb",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = xiaomi_pd_usb_props,
	.num_properties = ARRAY_SIZE(xiaomi_pd_usb_props),
	.get_property = xiaomi_pd_usb_get_property,
};

static int xiaomi_pd_notify(struct notifier_block *nb, unsigned long event, void *data)
{
	struct xiaomi_pd_auth *pd = container_of(nb, struct xiaomi_pd_auth, notifier);
	const struct tcp_notify *noti = data;
	bool ready, changed;
	u32 generation;

	switch (event) {
	case TCP_NOTIFY_PD_STATE:
		if (noti->pd_state.connected == PD_CONNECT_NEW_SRC_CAP)
			return NOTIFY_DONE;
		generation = noti->pd_state.pd_session;
		ready = noti->pd_state.connected == PD_CONNECT_PE_READY_SNK ||
			noti->pd_state.connected == PD_CONNECT_PE_READY_SNK_PD30 ||
			noti->pd_state.connected == PD_CONNECT_PE_READY_SNK_APDO;
		break;
	case TCP_NOTIFY_TYPEC_STATE:
		if (noti->typec_state.new_state == TYPEC_ATTACHED_SNK)
			return NOTIFY_DONE;
		generation = noti->typec_state.pd_session;
		ready = false;
		break;
	default:
		return NOTIFY_DONE;
	}

	mutex_lock(&pd->state_lock);
	changed = tcpc_pd_session_matches(pd->tcpc, generation) &&
		  xiaomi_pd_update_session(&pd->session, ready, generation);
	mutex_unlock(&pd->state_lock);
	if (changed)
		power_supply_changed(pd->usb);
	return NOTIFY_OK;
}

static void xiaomi_pd_unregister_notifier(void *data)
{
	struct xiaomi_pd_auth *pd = data;

	unregister_tcp_dev_notifier(pd->tcpc, &pd->notifier, TCP_NOTIFY_TYPE_USB);
}

static void xiaomi_pd_unregister_adapter(void *data)
{
	struct xiaomi_pd_auth *pd = data;

	device_unregister(pd->adapter_dev);
	class_destroy(pd->adapter_class);
}

static void xiaomi_pd_put_tcpc(void *data)
{
	struct tcpc_device *tcpc = data;

	put_device(&tcpc->dev);
}

static int xiaomi_pd_get_tcpc(struct device *dev, struct xiaomi_pd_auth *pd)
{
	struct i2c_client *supplier;
	struct device_node *node;
	struct device_link *link;
	int ret = -EPROBE_DEFER;

	node = of_parse_phandle(dev->of_node, "mediatek,tcpc", 0);
	if (!node)
		return -EINVAL;
	supplier = of_find_i2c_device_by_node(node);
	of_node_put(node);
	if (!supplier)
		return -EPROBE_DEFER;

	device_lock(&supplier->dev);
	link = device_link_add(dev, &supplier->dev, DL_FLAG_AUTOREMOVE_CONSUMER);
	if (!link) {
		ret = -EINVAL;
	} else if (READ_ONCE(link->status) == DL_STATE_CONSUMER_PROBE) {
		pd->tcpc = tcpc_dev_get_by_name("type_c_port0");
		if (pd->tcpc) {
			if (pd->tcpc->dev.parent == &supplier->dev)
				ret = 0;
			else
				put_device(&pd->tcpc->dev);
		}
	}
	device_unlock(&supplier->dev);
	put_device(&supplier->dev);
	if (ret)
		return ret;

	return devm_add_action_or_reset(dev, xiaomi_pd_put_tcpc, pd->tcpc);
}

static int xiaomi_pd_register_adapter(struct device *dev, struct xiaomi_pd_auth *pd)
{
	struct platform_device *parent;
	struct device_node *node;

	node = of_parse_phandle(dev->of_node, "mediatek,pd-adapter", 0);
	if (!node)
		return -EINVAL;
	parent = of_find_device_by_node(node);
	of_node_put(node);
	if (!parent)
		return -EPROBE_DEFER;

	pd->adapter_class = class_create("Charging_Adapter");
	if (IS_ERR(pd->adapter_class)) {
		put_device(&parent->dev);
		return PTR_ERR(pd->adapter_class);
	}

	/* Android labels the adapter attributes under the original platform device. */
	pd->adapter_dev = device_create_with_groups(pd->adapter_class, &parent->dev, 0, pd,
						    xiaomi_pd_adapter_groups, "pd_adapter");
	put_device(&parent->dev);
	if (IS_ERR(pd->adapter_dev)) {
		class_destroy(pd->adapter_class);
		return PTR_ERR(pd->adapter_dev);
	}

	return devm_add_action_or_reset(dev, xiaomi_pd_unregister_adapter, pd);
}

static int xiaomi_pd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct power_supply_config cfg = { .attr_grp = xiaomi_pd_usb_groups };
	struct xiaomi_pd_auth *pd;
	bool changed = false;
	u32 generation;
	int ret;

	pd = devm_kzalloc(dev, sizeof(*pd), GFP_KERNEL);
	if (!pd)
		return -ENOMEM;
	mutex_init(&pd->request_lock);
	mutex_init(&pd->state_lock);

	ret = xiaomi_pd_get_tcpc(dev, pd);
	if (ret)
		return ret;

	ret = xiaomi_pd_register_adapter(dev, pd);
	if (ret)
		return dev_err_probe(dev, ret, "could not register the legacy PD adapter\n");

	cfg.drv_data = pd;
	pd->usb = devm_power_supply_register(dev, &xiaomi_pd_usb_desc, &cfg);
	if (IS_ERR(pd->usb))
		return dev_err_probe(dev, PTR_ERR(pd->usb), "could not register the USB supply\n");

	pd->notifier.notifier_call = xiaomi_pd_notify;
	ret = register_tcp_dev_notifier(pd->tcpc, &pd->notifier, TCP_NOTIFY_TYPE_USB);
	if (ret)
		return dev_err_probe(dev, ret, "could not register the PD notifier\n");
	ret = devm_add_action_or_reset(dev, xiaomi_pd_unregister_notifier, pd);
	if (ret)
		return ret;

	generation = tcpm_inquire_pd_sink_session(pd->tcpc);
	if (generation) {
		mutex_lock(&pd->state_lock);
		if (tcpc_pd_session_matches(pd->tcpc, generation))
			changed = xiaomi_pd_update_session(&pd->session, true, generation);
		mutex_unlock(&pd->state_lock);
	}
	if (changed)
		power_supply_changed(pd->usb);

	platform_set_drvdata(pdev, pd);
	return 0;
}

static const struct of_device_id xiaomi_pd_of_match[] = {
	{ .compatible = "xiaomi,cp-pd-auth" },
	{ }
};
MODULE_DEVICE_TABLE(of, xiaomi_pd_of_match);

static struct platform_driver xiaomi_pd_driver = {
	.probe = xiaomi_pd_probe,
	.driver = {
		.name = "mtk-xiaomi-pd-auth",
		.of_match_table = xiaomi_pd_of_match,
	},
};

#if IS_ENABLED(CONFIG_MTK_CP_DIRECT_CHARGE)
static int xiaomi_pd_has_pps_pdo(const struct tcpm_power_cap *caps)
{
	unsigned int i;

	for (i = 0; i < min_t(unsigned int, caps->cnt, ARRAY_SIZE(caps->pdos)); i++) {
		u32 pdo = caps->pdos[i];
		int min_mv, max_mv, max_ma;

		if (PDO_TYPE(pdo) != PDO_TYPE_APDO || APDO_TYPE(pdo) != APDO_TYPE_PPS)
			continue;
		min_mv = APDO_PPS_EXTRACT_MIN_VOLT(pdo);
		max_mv = APDO_PPS_EXTRACT_MAX_VOLT(pdo);
		max_ma = APDO_PPS_EXTRACT_CURR(pdo);
		if ((min_mv == 3300 || min_mv == 3600) && max_mv == 11000 &&
		    max_ma >= CP_BQ_MAX_PPS_MA)
			return i + 1;
	}
	return -EOPNOTSUPP;
}

static u32 xiaomi_pd_session_generation(struct xiaomi_pd_auth *pd, bool *verified,
					bool allow_unverified)
{
	u32 generation;
	bool is_verified;
	bool wait_verify;

	mutex_lock(&pd->state_lock);
	generation = tcpc_pd_session_id(pd->tcpc);
	if (!xiaomi_pd_session_active(&pd->session, generation) ||
	    pd->session.verifying) {
		generation = 0;
		is_verified = false;
		wait_verify = false;
	} else {
		is_verified = pd->session.verified;
		wait_verify = !is_verified &&
			      (pd->session.svid == 0 ||
			       pd->session.svid == XIAOMI_PD_SVID) &&
			      time_before(jiffies,
					  pd->session.ready_jiffies +
					  msecs_to_jiffies(XIAOMI_PD_VERIFY_WAIT_MS));
		if (!is_verified && (!allow_unverified || wait_verify))
			generation = 0;
	}
	mutex_unlock(&pd->state_lock);
	if (verified)
		*verified = is_verified;
	return generation;
}

u32 xiaomi_pd_direct_session(struct platform_device *pdev, bool *verified)
{
	struct tcpm_power_cap caps;
	struct xiaomi_pd_auth *pd;
	u32 generation = 0;
	bool is_verified = false;

	device_lock(&pdev->dev);
	pd = platform_get_drvdata(pdev);
	if (pdev->dev.driver == &xiaomi_pd_driver.driver && pd) {
		generation = xiaomi_pd_session_generation(pd, &is_verified, true);
		if (generation && !is_verified) {
			if (tcpm_inquire_pd_source_cap(pd->tcpc, &caps) != TCPM_SUCCESS ||
			    xiaomi_pd_has_pps_pdo(&caps) < 0)
				generation = 0;
		}
	}
	device_unlock(&pdev->dev);
	if (verified)
		*verified = is_verified;
	return generation;
}

bool xiaomi_pd_is_verified(struct platform_device *pdev)
{
	struct xiaomi_pd_auth *pd;
	bool is_verified = false;

	if (!pdev)
		return false;
	device_lock(&pdev->dev);
	pd = platform_get_drvdata(pdev);
	if (pdev->dev.driver == &xiaomi_pd_driver.driver && pd)
		xiaomi_pd_session_generation(pd, &is_verified, false);
	device_unlock(&pdev->dev);
	return is_verified;
}

static int xiaomi_pd_find_direct_pdo(const struct tcpm_power_cap *caps, bool pps, int mv, int ma)
{
	unsigned int i;
	u32 pdo;

	for (i = 0; i < min_t(unsigned int, caps->cnt, ARRAY_SIZE(caps->pdos)); i++) {
		int min_mv, max_mv, max_ma;

		pdo = caps->pdos[i];
		if (!pps && PDO_TYPE(pdo) == PDO_TYPE_FIXED && mv == PDO_FIXED_EXTRACT_VOLT(pdo) &&
		    PDO_FIXED_EXTRACT_CURR(pdo) > 0)
			return i + 1;
		if (!pps || PDO_TYPE(pdo) != PDO_TYPE_APDO || APDO_TYPE(pdo) != APDO_TYPE_PPS)
			continue;

		min_mv = APDO_PPS_EXTRACT_MIN_VOLT(pdo);
		max_mv = APDO_PPS_EXTRACT_MAX_VOLT(pdo);
		max_ma = APDO_PPS_EXTRACT_CURR(pdo);
		if ((min_mv == 3300 || min_mv == 3600) && max_mv == 11000 &&
		    max_ma >= CP_BQ_MAX_PPS_MA &&
		    mv >= min_mv && mv <= max_mv && ma <= max_ma)
			return i + 1;
	}
	return -EOPNOTSUPP;
}

static int xiaomi_pd_direct_contract(struct platform_device *pdev, u32 session, int mv, int ma,
				     bool recover)
{
	struct tcpm_power_cap caps;
	struct xiaomi_pd_auth *pd;
	bool pps = session != 0;
	int ret = -ENODEV;
	int contract_mv, contract_ma;
	int pos;

	device_lock(&pdev->dev);
	if (pdev->dev.driver != &xiaomi_pd_driver.driver)
		goto unlock_device;
	pd = platform_get_drvdata(pdev);
	if (!pd)
		goto unlock_device;
	mutex_lock(&pd->request_lock);
	if (pps && xiaomi_pd_session_generation(pd, NULL, true) != session) {
		ret = -ESTALE;
		goto unlock_request;
	}
	if (!pps) {
		if (tcpm_inquire_typec_attach_state(pd->tcpc) == TYPEC_UNATTACHED) {
			ret = 0;
			goto unlock_request;
		}
		session = tcpm_inquire_pd_sink_session(pd->tcpc);
		if (!session) {
			ret = tcpm_inquire_pd_connected(pd->tcpc) ? -EAGAIN : -ENODATA;
			goto unlock_request;
		}
		if (recover) {
			tcpm_dpm_pd_hard_reset(pd->tcpc, NULL);
			ret = -ECONNRESET;
			goto unlock_request;
		}
	}
	if (tcpm_inquire_pd_source_cap(pd->tcpc, &caps) != TCPM_SUCCESS) {
		ret = -EAGAIN;
		goto unlock_request;
	}
	pos = xiaomi_pd_find_direct_pdo(&caps, pps, mv, ma);
	if (pos < 0) {
		ret = pos;
		goto unlock_request;
	}
	if (!pps)
		ma = min_t(int, ma, PDO_FIXED_EXTRACT_CURR(caps.pdos[pos - 1]));
	ret = tcpm_dpm_pd_request_pdo_for_session(pd->tcpc, session, pos,
						 caps.pdos[pos - 1], mv, ma);
	if (ret != TCPM_SUCCESS ||
	    tcpm_inquire_pd_contract(pd->tcpc, &contract_mv, &contract_ma) != TCPM_SUCCESS ||
	    !tcpc_pd_session_matches(pd->tcpc, session) || contract_mv != mv || contract_ma != ma)
		ret = -EIO;
unlock_request:
	mutex_unlock(&pd->request_lock);
unlock_device:
	device_unlock(&pdev->dev);
	return ret;
}

int xiaomi_pd_direct_request(struct platform_device *pdev, u32 session, int mv, int ma)
{
	if (!session || mv < 3300 || mv > 11000 ||
	    ma <= 0 || ma > CP_BQ_MAX_PPS_MA)
		return -EINVAL;
	return xiaomi_pd_direct_contract(pdev, session, mv, ma, false);
}

int xiaomi_pd_direct_exit(struct platform_device *pdev, bool recover)
{
	return xiaomi_pd_direct_contract(pdev, 0, 5000, 1500, recover);
}
#endif

module_platform_driver(xiaomi_pd_driver);

MODULE_DESCRIPTION("Xiaomi USB-PD adapter authentication interface");
MODULE_LICENSE("GPL");
EXPORT_SYMBOL_GPL(xiaomi_pd_is_verified);
EXPORT_SYMBOL_GPL(xiaomi_pd_direct_session);
EXPORT_SYMBOL_GPL(xiaomi_pd_direct_request);
EXPORT_SYMBOL_GPL(xiaomi_pd_direct_exit);
