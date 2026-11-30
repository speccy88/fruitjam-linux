FRUITJAM_WIFI_VERSION = 1.0
FRUITJAM_WIFI_SITE = $(FRUITJAM_WIFI_PKGDIR)/src
FRUITJAM_WIFI_SITE_METHOD = local
FRUITJAM_WIFI_LICENSE = MIT

ifeq ($(BR2_PACKAGE_FRUITJAM_WIFI),y)
define FRUITJAM_WIFI_INSTALL_KERNEL_DRIVER
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_RPI_PICO2_PATH)/package/fruitjam-wifi/kernel/fruitjam_hosted.c $(@D)/drivers/net/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_RPI_PICO2_PATH)/package/fruitjam-wifi/src/fruitjam_wifi.h $(@D)/drivers/net/
endef
LINUX_POST_PATCH_HOOKS += FRUITJAM_WIFI_INSTALL_KERNEL_DRIVER
endif

define FRUITJAM_WIFI_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -Wall -Wextra -Os -o $(@D)/fruitjam-wifi $(@D)/fruitjam-wifi.c
	$(TARGET_CROSS)flthdr -s 8192 $(@D)/fruitjam-wifi
endef

define FRUITJAM_WIFI_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-wifi $(TARGET_DIR)/usr/bin/fruitjam-wifi
endef

$(eval $(generic-package))
