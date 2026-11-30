/* SPDX-License-Identifier: MIT */
#ifndef FRUITJAM_WIFI_H
#define FRUITJAM_WIFI_H

#include <linux/types.h>
#include <linux/sockios.h>

/* Private, fixed-layout wlan0 ioctls used by the board's station utility. */
#define FJ_WIFI_STATE   (SIOCDEVPRIVATE + 0)
#define FJ_WIFI_RPC     (SIOCDEVPRIVATE + 1)
#define FJ_WIFI_STARTED (SIOCDEVPRIVATE + 2)
#define FJ_WIFI_STATS   (SIOCDEVPRIVATE + 3)
#define FJ_WIFI_RPC_MAX 1440

struct fj_wifi_state {
	__u32 generation, firmware, ready, started, associated;
	__u32 handshake, data_ready, transfers, corrupt, spi_errors;
};

struct fj_wifi_stats {
	__u32 throttled, pauses, refreshes, rx_nomem, rx_backlog_drops;
};

struct fj_wifi_rpc {
	__u32 uid, length;
	__u8 data[FJ_WIFI_RPC_MAX];
};

#endif
