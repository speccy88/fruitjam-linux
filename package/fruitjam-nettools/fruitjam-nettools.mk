FRUITJAM_NETTOOLS_VERSION = 1.37.0
FRUITJAM_NETTOOLS_SOURCE = busybox-$(FRUITJAM_NETTOOLS_VERSION).tar.bz2
FRUITJAM_NETTOOLS_SITE = https://busybox.net/downloads
FRUITJAM_NETTOOLS_LICENSE = GPL-2.0
FRUITJAM_NETTOOLS_LICENSE_FILES = LICENSE
FRUITJAM_NETTOOLS_ENV = $(TARGET_MAKE_ENV) CFLAGS="$(TARGET_CFLAGS)"
FRUITJAM_NETTOOLS_OPTS = ARCH=$(NORMALIZED_ARCH) CROSS_COMPILE="$(TARGET_CROSS)" CC="$(TARGET_CC)" EXTRA_LDFLAGS="$(TARGET_LDFLAGS)" SKIP_STRIP=y

ifeq ($(BR2_PACKAGE_FRUITJAM_NETTOOLS),y)
DROPBEAR_CONF_ENV += CFLAGS="$(TARGET_CFLAGS) -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables" LDFLAGS="$(TARGET_LDFLAGS) -Wl,--gc-sections"
define FRUITJAM_DROPBEAR_STACK
	$(TARGET_CROSS)flthdr -s 24576 $(TARGET_DIR)/usr/sbin/dropbear
endef
DROPBEAR_POST_INSTALL_TARGET_HOOKS += FRUITJAM_DROPBEAR_STACK
endif

define FRUITJAM_NETTOOLS_CONFIGURE_CMDS
	$(FRUITJAM_NETTOOLS_ENV) $(MAKE) -C $(@D) $(FRUITJAM_NETTOOLS_OPTS) allnoconfig
	for opt in STATIC NOMMU LFS BUSYBOX UDHCPC NTPD; do \
		sed -i "/^\(# \)\?CONFIG_$$opt\>/d" $(@D)/.config; \
		echo "CONFIG_$$opt=y" >> $(@D)/.config; \
	done
	yes "" | $(FRUITJAM_NETTOOLS_ENV) $(MAKE) -C $(@D) $(FRUITJAM_NETTOOLS_OPTS) oldconfig
endef

define FRUITJAM_NETTOOLS_BUILD_CMDS
	$(FRUITJAM_NETTOOLS_ENV) $(MAKE) -C $(@D) $(FRUITJAM_NETTOOLS_OPTS) busybox
	$(TARGET_CROSS)flthdr -s 16384 $(@D)/busybox
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra -ffunction-sections -fdata-sections $(TARGET_LDFLAGS) -Wl,--gc-sections \
		-o $(@D)/fruitjam-networkd $(FRUITJAM_NETTOOLS_PKGDIR)/networkd.c
	$(TARGET_CROSS)flthdr -s 4096 $(@D)/fruitjam-networkd
endef

define FRUITJAM_NETTOOLS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 755 $(@D)/busybox $(TARGET_DIR)/usr/libexec/fruitjam/busybox
	$(INSTALL) -D -m 755 $(@D)/fruitjam-networkd $(TARGET_DIR)/usr/sbin/fruitjam-networkd
	ln -sf /run/resolv.conf $(TARGET_DIR)/etc/resolv.conf
endef

$(eval $(generic-package))
