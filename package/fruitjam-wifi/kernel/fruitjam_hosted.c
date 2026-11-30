// SPDX-License-Identifier: GPL-2.0-only
/* Fruit Jam station transport for ESP-Hosted v3.1.0, SPI, RPC v2.
 * Frame and control layouts follow eh_common_header.h, eh_common_interface.h,
 * eh_tlv_tags.h and rpc_v2.proto in the matching ESP-Hosted release.
 */
#include <linux/bitops.h>
#include <linux/capability.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/gpio/consumer.h>
#include <linux/if_arp.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/spi/spi.h>
#include <linux/uaccess.h>
#include <linux/unaligned.h>
#include "fruitjam_wifi.h"

#define FRAME_SIZE 1600
#define FRAME_HDR 12
#define SERIAL_HDR 12
#define STA_IF 1
#define SERIAL_IF 3
#define PRIV_IF 5
#define DUMMY_IF 8
#define TX_LIMIT 4
#define THROTTLE_POLL_MS 20

extern bool fruitjam_hosted_pins_ready;

struct fj_hosted {
	struct spi_device *spi;
	struct net_device *net;
	struct gpio_desc *handshake, *data_ready;
	struct delayed_work work;
	struct sk_buff_head packets, commands;
	u8 *tx, *rx;
	u16 seq;
	bool stopping;
	unsigned long next_refresh;
	struct fj_wifi_stats stats;
	struct fj_wifi_state state;
	spinlock_t lock;
	struct fj_wifi_rpc *waiting;
	int rpc_error;
	struct completion response;
};

static u16 frame_sum(const u8 *data, size_t size)
{
	u16 sum = 0;
	while (size--)
		sum += *data++;
	return sum;
}

/* The leading three scalar fields are the ESP-Hosted RPC envelope. */
static bool rpc_fields(const u8 *p, unsigned int len, u32 *id, u32 *uid)
{
	unsigned int i = 0;
	*id = *uid = 0;
	while (i < len) {
		u32 key = p[i++], val = 0;
		int shift;
		/* A multibyte key identifies the nested message (fields >= 257). */
		if (key & 0x80)
			break;
		if ((key & 7) != 0)
			return false;
		for (shift = 0; ; shift += 7) {
			u8 byte;
			if (i == len || shift > 28)
				return false;
			byte = p[i++];
			val |= (u32)(byte & 0x7f) << shift;
			if (!(byte & 0x80))
				break;
		}
		if (key == 16)
			*id = val;
		else if (key == 24)
			*uid = val;
	}
	return *id != 0;
}

static void serial_receive(struct fj_hosted *h, const u8 *p, unsigned int size)
{
	u32 id, uid;
	unsigned int len;
	unsigned long flags;
	if (size < SERIAL_HDR || p[0] != 1 || get_unaligned_le16(p + 1) != 6 ||
	    p[9] != 2)
		return;
	len = get_unaligned_le16(p + 10);
	if (len != size - SERIAL_HDR || !rpc_fields(p + SERIAL_HDR, len, &id, &uid))
		return;
	if (!memcmp(p + 3, "RPCEvt", 6)) {
		if (id == 775 || id == 776) {
			WRITE_ONCE(h->state.associated, id == 775);
			if (id == 775)
				netif_carrier_on(h->net);
			else
				netif_carrier_off(h->net);
		}
		return;
	}
	if (memcmp(p + 3, "RPCRsp", 6))
		return;
	spin_lock_irqsave(&h->lock, flags);
	if (h->waiting && uid == h->waiting->uid) {
		if (len > sizeof(h->waiting->data)) {
			h->rpc_error = -EMSGSIZE;
		} else {
			h->waiting->length = len;
			memcpy(h->waiting->data, p + SERIAL_HDR, len);
		}
		complete(&h->response);
	}
	spin_unlock_irqrestore(&h->lock, flags);
}

static void boot_event(struct fj_hosted *h, const u8 *p, unsigned int size)
{
	u8 reply[] = {0x22,18, 0x44,1,0, 0x45,1,0, 0x46,1,0,
		      0x47,1,60, 0x48,1,20, 0x1a,1,2};
	struct sk_buff *skb;
	u32 fw = 0;
	unsigned int i, end;
	u8 rpc = 0;
	if (size < 2 || p[0] != 0x22 || p[1] > size - 2)
		return;
	end = 2 + p[1];
	for (i = 2; i + 2 <= end; ) {
		u8 tag = p[i++], len = p[i++];
		if (len > end - i)
			return;
		if (tag == 0x12 && len == 1)
			reply[7] = p[i];
		if (tag == 0x17 && len == 4)
			fw = get_unaligned_le32(p + i);
		if (tag == 0x1a && len == 1)
			rpc = p[i];
		i += len;
	}
	WRITE_ONCE(h->state.ready, 0);
	WRITE_ONCE(h->state.started, 0);
	WRITE_ONCE(h->state.associated, 0);
	netif_carrier_off(h->net);
	skb_queue_purge(&h->packets);
	WRITE_ONCE(h->stats.throttled, 0);
	WRITE_ONCE(h->state.firmware, fw);
	WRITE_ONCE(h->state.generation, h->state.generation + 1);
	if (rpc != 2) {
		dev_warn(&h->spi->dev, "unsupported ESP-Hosted RPC version %u\n", rpc);
		return;
	}
	skb = alloc_skb(sizeof(reply), GFP_KERNEL);
	if (!skb)
		return;
	skb_put_data(skb, reply, sizeof(reply));
	skb->cb[0] = PRIV_IF;
	skb_queue_head(&h->commands, skb);
	dev_info(&h->spi->dev, "C6 init fw=%#x rpc=%u\n", fw, rpc);
}

/* The v3.1.0 SPI slave reports its current queue state on every frame. */
static void update_throttle(struct fj_hosted *h, u8 header)
{
	u8 state = header & 3;

	if (state > 1)
		return;
	if (state && !h->stats.throttled) {
		h->stats.pauses++;
		h->next_refresh = jiffies;
	}
	WRITE_ONCE(h->stats.throttled, state);
}

static void receive_frame(struct fj_hosted *h)
{
	u8 *f = h->rx;
	u8 type = f[0] & 15;
	u16 len = get_unaligned_le16(f + 2), off = get_unaligned_le16(f + 4);
	u16 sum = get_unaligned_le16(f + 6);
	struct sk_buff *skb;
	if (!len || type == DUMMY_IF || !type) {
		/* SPI v1 dummies have no checksum or payload. */
		if (f[0] == (0xf0 | DUMMY_IF) && !f[1] && !len && !off && !sum &&
		    !get_unaligned_le16(f + 8) && f[10] <= 1 && !f[11])
			update_throttle(h, f[10]);
		return;
	}
	if (off < FRAME_HDR || off > FRAME_HDR + 7 || len > FRAME_SIZE - off)
		goto corrupt;
	put_unaligned_le16(0, f + 6);
	if (frame_sum(f, len + off) != sum)
		goto corrupt;
	update_throttle(h, f[10]);
	if (type == PRIV_IF && f[11] == 0x33) {
		boot_event(h, f + off, len);
	} else if (type == SERIAL_IF && !(f[1] & 1)) {
		serial_receive(h, f + off, len);
	} else if (type == STA_IF && netif_running(h->net) && len >= ETH_HLEN) {
		skb = netdev_alloc_skb_ip_align(h->net, len);
		if (!skb) {
			h->stats.rx_nomem++;
			h->net->stats.rx_dropped++;
			return;
		}
		skb_put_data(skb, f + off, len);
		skb->protocol = eth_type_trans(skb, h->net);
		h->net->stats.rx_packets++;
		h->net->stats.rx_bytes += len;
		if (netif_rx(skb) == NET_RX_DROP)
			h->stats.rx_backlog_drops++;
	}
	return;
corrupt:
	h->state.corrupt++;
	h->net->stats.rx_errors++;
}

static bool transfer_one(struct fj_hosted *h)
{
	struct spi_transfer x = {.tx_buf = h->tx, .rx_buf = h->rx, .len = FRAME_SIZE};
	struct sk_buff *skb;
	u8 type = DUMMY_IF;
	if (!gpiod_get_value_cansleep(h->handshake))
		return false;
	skb = skb_dequeue(&h->commands);
	if (!skb && !h->stats.throttled)
		skb = skb_dequeue(&h->packets);
	if (!skb && !gpiod_get_value_cansleep(h->data_ready)) {
		/* The C6 deasserts DR when it queues a dummy. Clock it to learn
		 * when the slave can take pending Ethernet frames again.
		 */
		if (!h->stats.throttled || skb_queue_empty(&h->packets) ||
		    time_before(jiffies, h->next_refresh))
			return false;
		h->next_refresh = jiffies + msecs_to_jiffies(THROTTLE_POLL_MS);
		h->stats.refreshes++;
	}
	memset(h->tx, 0, FRAME_SIZE);
	if (skb) {
		type = skb->cb[0];
		if (skb_copy_bits(skb, 0, h->tx + FRAME_HDR, skb->len)) {
			kfree_skb(skb);
			return true;
		}
		h->tx[0] = type;
		put_unaligned_le16(skb->len, h->tx + 2);
		put_unaligned_le16(FRAME_HDR, h->tx + 4);
		if (type == SERIAL_IF)
			put_unaligned_le16(++h->seq, h->tx + 8);
		if (type == PRIV_IF)
			h->tx[11] = 0x33;
		put_unaligned_le16(frame_sum(h->tx, FRAME_HDR + skb->len), h->tx + 6);
	} else {
		/* A v1 dummy has if_num=15 and a zero length/offset. */
		h->tx[0] = 0xf0 | DUMMY_IF;
	}
	if (spi_sync_transfer(h->spi, &x, 1)) {
		h->state.spi_errors++;
		if (type == STA_IF)
			h->net->stats.tx_errors++;
	} else {
		h->state.transfers++;
		if (type == STA_IF) {
			h->net->stats.tx_packets++;
			h->net->stats.tx_bytes += skb->len;
		}
		if (type == PRIV_IF)
			WRITE_ONCE(h->state.ready, 1);
		receive_frame(h);
	}
	kfree_skb(skb);
	if (netif_running(h->net) && skb_queue_len(&h->packets) < TX_LIMIT)
		netif_wake_queue(h->net);
	return true;
}

static void service_bus(struct work_struct *work)
{
	struct fj_hosted *h = container_of(to_delayed_work(work), struct fj_hosted, work);
	unsigned int n;
	for (n = 0; n < 4 && !READ_ONCE(h->stopping); n++)
		if (!transfer_one(h))
			break;
	if (!READ_ONCE(h->stopping))
		schedule_delayed_work(&h->work, n == 4 ? 0 : 1);
}

static netdev_tx_t fj_xmit(struct sk_buff *skb, struct net_device *net)
{
	struct fj_hosted *h = netdev_priv(net);
	if (skb->len > FRAME_SIZE - FRAME_HDR) {
		net->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	skb->cb[0] = STA_IF;
	skb_queue_tail(&h->packets, skb);
	if (skb_queue_len(&h->packets) >= TX_LIMIT) {
		netif_stop_queue(net);
		if (skb_queue_len(&h->packets) < TX_LIMIT)
			netif_wake_queue(net);
	}
	mod_delayed_work(system_wq, &h->work, 0);
	return NETDEV_TX_OK;
}

static int fj_ioctl(struct net_device *net, struct ifreq *ifr, void __user *arg, int cmd)
{
	struct fj_hosted *h = netdev_priv(net);
	struct fj_wifi_state state;
	struct fj_wifi_rpc *rpc;
	struct sk_buff *skb;
	u8 *p;
	long timeout;
	unsigned long flags;
	int err = 0;
	u32 generation;
	if (cmd == FJ_WIFI_STATE) {
		state = h->state;
		state.handshake = gpiod_get_value_cansleep(h->handshake);
		state.data_ready = gpiod_get_value_cansleep(h->data_ready);
		return copy_to_user(arg, &state, sizeof(state)) ? -EFAULT : 0;
	}
	if (cmd == FJ_WIFI_STATS) {
		struct fj_wifi_stats snapshot = {
			.throttled = READ_ONCE(h->stats.throttled),
			.pauses = READ_ONCE(h->stats.pauses),
			.refreshes = READ_ONCE(h->stats.refreshes),
			.rx_nomem = READ_ONCE(h->stats.rx_nomem),
			.rx_backlog_drops = READ_ONCE(h->stats.rx_backlog_drops),
		};
		return copy_to_user(arg, &snapshot, sizeof(snapshot)) ? -EFAULT : 0;
	}
	if (!capable(CAP_NET_ADMIN))
		return -EPERM;
	if (cmd == FJ_WIFI_STARTED) {
		if (copy_from_user(&generation, arg, sizeof(generation)))
			return -EFAULT;
		if (generation != READ_ONCE(h->state.generation))
			return -EAGAIN;
		WRITE_ONCE(h->state.started, 1);
		return 0;
	}
	if (cmd != FJ_WIFI_RPC)
		return -EOPNOTSUPP;
	if (!READ_ONCE(h->state.ready))
		return -ENOLINK;
	/* A stopped C6 may leave a timed-out RPC waiting for handshake. */
	if (skb_queue_len(&h->commands) >= 2)
		return -EBUSY;
	rpc = memdup_user(arg, sizeof(*rpc));
	if (IS_ERR(rpc))
		return PTR_ERR(rpc);
	if (!rpc->uid || !rpc->length || rpc->length > FJ_WIFI_RPC_MAX) {
		err = -EINVAL;
		goto out;
	}
	skb = alloc_skb(SERIAL_HDR + rpc->length, GFP_KERNEL);
	if (!skb) {
		err = -ENOMEM;
		goto out;
	}
	skb->cb[0] = SERIAL_IF;
	p = skb_put(skb, SERIAL_HDR);
	p[0] = 1;
	put_unaligned_le16(6, p + 1);
	memcpy(p + 3, "RPCRsp", 6);
	p[9] = 2;
	put_unaligned_le16(rpc->length, p + 10);
	skb_put_data(skb, rpc->data, rpc->length);
	/* ndo_siocdevprivate is serialized by rtnl; the worker doesn't take it. */
	spin_lock_irqsave(&h->lock, flags);
	reinit_completion(&h->response);
	h->waiting = rpc;
	h->rpc_error = 0;
	spin_unlock_irqrestore(&h->lock, flags);
	skb_queue_tail(&h->commands, skb);
	mod_delayed_work(system_wq, &h->work, 0);
	timeout = wait_for_completion_interruptible_timeout(&h->response, 10 * HZ);
	spin_lock_irqsave(&h->lock, flags);
	h->waiting = NULL;
	err = h->rpc_error;
	spin_unlock_irqrestore(&h->lock, flags);
	if (timeout <= 0)
		err = timeout ? (int)timeout : -ETIMEDOUT;
	if (!err && copy_to_user(arg, rpc, sizeof(*rpc)))
		err = -EFAULT;
out:
	kfree_sensitive(rpc);
	return err;
}

static const struct net_device_ops fj_ops = {
	.ndo_start_xmit = fj_xmit,
	.ndo_set_mac_address = eth_mac_addr,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_siocdevprivate = fj_ioctl,
};

static int fj_probe(struct spi_device *spi)
{
	struct net_device *net;
	struct fj_hosted *h;
	struct gpio_desc *reset;
	int ret;
	if (!smp_load_acquire(&fruitjam_hosted_pins_ready))
		return -EPROBE_DEFER;
	net = devm_alloc_etherdev(&spi->dev, sizeof(*h));
	if (!net)
		return -ENOMEM;
	h = netdev_priv(net);
	h->net = net;
	h->spi = spi;
	h->handshake = devm_gpiod_get(&spi->dev, "handshake", GPIOD_IN);
	if (IS_ERR(h->handshake))
		return PTR_ERR(h->handshake);
	h->data_ready = devm_gpiod_get(&spi->dev, "data-ready", GPIOD_IN);
	if (IS_ERR(h->data_ready))
		return PTR_ERR(h->data_ready);
	/* C6 IO9 (data-ready) is a boot strap. It is already high impedance. */
	reset = devm_gpiod_get(&spi->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return PTR_ERR(reset);
	h->tx = devm_kmalloc(&spi->dev, FRAME_SIZE, GFP_KERNEL);
	h->rx = devm_kmalloc(&spi->dev, FRAME_SIZE, GFP_KERNEL);
	if (!h->tx || !h->rx)
		return -ENOMEM;
	spin_lock_init(&h->lock);
	init_completion(&h->response);
	skb_queue_head_init(&h->commands);
	skb_queue_head_init(&h->packets);
	INIT_DELAYED_WORK(&h->work, service_bus);
	strscpy(net->name, "wlan%d", IFNAMSIZ);
	SET_NETDEV_DEV(net, &spi->dev);
	net->netdev_ops = &fj_ops;
	net->tx_queue_len = TX_LIMIT;
	net->max_mtu = ETH_DATA_LEN;
	eth_hw_addr_random(net); /* Replaced with the C6 MAC before raising IFF_UP. */
	netif_carrier_off(net);
	ret = register_netdev(net);
	if (ret)
		return ret;
	spi_set_drvdata(spi, h);
	msleep(20);
	gpiod_set_value_cansleep(reset, 0);
	schedule_delayed_work(&h->work, 1);
	return 0;
}

static void fj_remove(struct spi_device *spi)
{
	struct fj_hosted *h = spi_get_drvdata(spi);
	unregister_netdev(h->net);
	WRITE_ONCE(h->stopping, true);
	cancel_delayed_work_sync(&h->work);
	skb_queue_purge(&h->commands);
	skb_queue_purge(&h->packets);
}

static const struct of_device_id fj_match[] = {
	{ .compatible = "adafruit,fruitjam-esp-hosted" }, {}
};
static const struct spi_device_id fj_spi_ids[] = {
	{ "fruitjam-esp-hosted", 0 }, {}
};
static struct spi_driver fj_spi_driver = {
	.driver = { .name = "fruitjam-hosted", .of_match_table = fj_match },
	.id_table = fj_spi_ids, .probe = fj_probe, .remove = fj_remove,
};
module_spi_driver(fj_spi_driver);
MODULE_LICENSE("GPL");
