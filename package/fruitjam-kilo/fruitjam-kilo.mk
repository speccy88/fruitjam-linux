FRUITJAM_KILO_VERSION = 323d93b29bd89a2cb446de90c4ed4fea1764176e
FRUITJAM_KILO_SITE = $(call github,antirez,kilo,$(FRUITJAM_KILO_VERSION))
FRUITJAM_KILO_LICENSE = BSD-2-Clause
FRUITJAM_KILO_LICENSE_FILES = LICENSE

define FRUITJAM_KILO_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -D_GNU_SOURCE -ffunction-sections -fdata-sections \
		$(TARGET_LDFLAGS) -o $(@D)/kilo $(@D)/kilo.c
	$(TARGET_CROSS)flthdr -s 8192 $(@D)/kilo
endef

define FRUITJAM_KILO_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/kilo $(TARGET_DIR)/usr/bin/kilo
endef

$(eval $(generic-package))
