################################################################################
#
# fruitjam-utils
#
################################################################################

FRUITJAM_UTILS_VERSION = 1.0
FRUITJAM_UTILS_SITE = $(FRUITJAM_UTILS_PKGDIR)/src
FRUITJAM_UTILS_SITE_METHOD = local
FRUITJAM_UTILS_LICENSE = MIT
FRUITJAM_UTILS_DEPENDENCIES = fruitjam-netbox
FRUITJAM_UTILS_TINY_CFLAGS = \
	$(TARGET_CFLAGS) -ffunction-sections -fdata-sections
FRUITJAM_UTILS_TINY_LDFLAGS = \
	$(TARGET_LDFLAGS) -Wl,--gc-sections

ifeq ($(BR2_PACKAGE_FRUITJAM_NETTOOLS),y)
FRUITJAM_SERVICES_CFLAGS = -DFRUITJAM_HOSTED_PROFILE
define FRUITJAM_HOSTED_HELPER_STACKS
	$(TARGET_CROSS)flthdr -s 8192 $(@D)/fruitjam-httpd $(@D)/fruitjam-services $(@D)/fruitjam-wget
endef
FRUITJAM_UTILS_POST_BUILD_HOOKS += FRUITJAM_HOSTED_HELPER_STACKS
define FRUITJAM_UTILS_INSTALL_FTP_TELNET
	rm -f $(TARGET_DIR)/usr/bin/telnet $(TARGET_DIR)/usr/bin/fruitjam-shell \
		$(TARGET_DIR)/usr/sbin/fruitjam-telnetd $(TARGET_DIR)/usr/sbin/fruitjam-ftpd
endef
else
define FRUITJAM_UTILS_BUILD_FTP_TELNET
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-ftpd $(@D)/fruitjam-ftpd.c
	$(TARGET_CROSS)flthdr -s 4096 $(@D)/fruitjam-ftpd
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-telnet $(@D)/fruitjam-telnet.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-shell $(@D)/fruitjam-shell.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-telnetd $(@D)/fruitjam-telnetd.c
	$(TARGET_CROSS)flthdr -s 1024 $(@D)/fruitjam-telnet $(@D)/fruitjam-shell $(@D)/fruitjam-telnetd
endef
define FRUITJAM_UTILS_INSTALL_FTP_TELNET
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-ftpd $(TARGET_DIR)/usr/sbin/fruitjam-ftpd
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-telnet $(TARGET_DIR)/usr/bin/telnet
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-shell $(TARGET_DIR)/usr/bin/fruitjam-shell
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-telnetd $(TARGET_DIR)/usr/sbin/fruitjam-telnetd
endef
endif

define FRUITJAM_UTILS_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjamctl $(@D)/fruitjamctl.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-env.cgi $(@D)/fruitjam-env-cgi.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-web.cgi \
		$(@D)/fruitjam-web-cgi.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-i2c $(@D)/fruitjam-i2c.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-adc $(@D)/fruitjam-adc.c
		$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-usbhost \
			$(@D)/fruitjam-usbhost.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-hidkeys \
			$(@D)/fruitjam-hidkeys.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-dvi \
			$(@D)/fruitjam-dvi.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-rm \
			$(@D)/fruitjam-rm.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			$(FRUITJAM_SERVICES_CFLAGS) -Wall -Wextra -Os -o $(@D)/fruitjam-services $(@D)/fruitjam-services.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-berry-run \
			$(@D)/fruitjam-berry-run.c
		$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
			-Wall -Wextra -Os -o $(@D)/fruitjam-berry-json \
			$(@D)/fruitjam-berry-json.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/mosquitto_pub $(@D)/mosquitto_pub.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/mosquitto_sub $(@D)/mosquitto_sub.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-buttons \
		$(@D)/fruitjam-buttons.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-buttonlog \
		$(@D)/fruitjam-buttonlog.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-rtttl \
		$(@D)/fruitjam-rtttl.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-wavplay \
		$(@D)/fruitjam-wavplay.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-nc \
		$(@D)/fruitjam-nc.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-uart-login \
		$(@D)/fruitjam-uart-login.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-mem \
		$(@D)/fruitjam-mem.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-uptime \
		$(@D)/fruitjam-uptime.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-du \
		$(@D)/fruitjam-du.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-ps \
		$(@D)/fruitjam-ps.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-pgrep \
		$(@D)/fruitjam-pgrep.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-wget \
		$(@D)/fruitjam-wget.c
	$(TARGET_CC) $(FRUITJAM_UTILS_TINY_CFLAGS) $(FRUITJAM_UTILS_TINY_LDFLAGS) \
		-Wall -Wextra -Os -o $(@D)/fruitjam-httpd \
		$(@D)/fruitjam-httpd.c
	$(FRUITJAM_UTILS_BUILD_FTP_TELNET)
	$(TARGET_CROSS)flthdr -s 4096 \
		$(@D)/fruitjam-du \
		$(@D)/fruitjam-rm \
		$(@D)/fruitjamctl \
		$(@D)/fruitjam-env.cgi \
		$(@D)/fruitjam-i2c \
		$(@D)/fruitjam-adc \
		$(@D)/fruitjam-dvi \
		$(@D)/mosquitto_pub \
		$(@D)/mosquitto_sub \
		$(@D)/fruitjam-buttons \
		$(@D)/fruitjam-buttonlog \
		$(@D)/fruitjam-rtttl \
		$(@D)/fruitjam-wavplay
	$(TARGET_CROSS)flthdr -s 16384 $(@D)/fruitjam-usbhost
	$(TARGET_CROSS)flthdr -s 8192 $(@D)/fruitjam-web.cgi
	$(TARGET_CROSS)flthdr -s 4096 \
			$(@D)/fruitjam-nc \
			$(@D)/fruitjam-uart-login \
			$(@D)/fruitjam-mem \
			$(@D)/fruitjam-uptime \
			$(@D)/fruitjam-ps \
			$(@D)/fruitjam-pgrep \
			$(@D)/fruitjam-hidkeys \
			$(@D)/fruitjam-berry-run \
			$(@D)/fruitjam-berry-json \
			$(@D)/fruitjam-wget \
			$(@D)/fruitjam-httpd \
			$(@D)/fruitjam-services
endef

define FRUITJAM_UTILS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/fruitjamctl $(TARGET_DIR)/usr/bin/fruitjamctl
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-env.cgi $(TARGET_DIR)/www/cgi-bin/env.cgi
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-web.cgi $(TARGET_DIR)/www/cgi-bin/fruitjam.cgi
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-i2c $(TARGET_DIR)/usr/bin/fruitjam-i2c
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-adc $(TARGET_DIR)/usr/bin/fruitjam-adc
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-usbhost $(TARGET_DIR)/usr/bin/fruitjam-usbhost
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-hidkeys $(TARGET_DIR)/usr/bin/fruitjam-hidkeys
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-dvi $(TARGET_DIR)/usr/bin/fruitjam-dvi
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-rm $(TARGET_DIR)/bin/rm
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-berry-run $(TARGET_DIR)/usr/bin/berry-run
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-berry-json $(TARGET_DIR)/usr/bin/fruitjam-berry-json
		$(INSTALL) -D -m 0755 $(@D)/fruitjam-services $(TARGET_DIR)/usr/bin/fruitjam-services
	$(INSTALL) -D -m 0755 $(@D)/mosquitto_pub $(TARGET_DIR)/usr/bin/mosquitto_pub
	$(INSTALL) -D -m 0755 $(@D)/mosquitto_sub $(TARGET_DIR)/usr/bin/mosquitto_sub
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-buttons $(TARGET_DIR)/usr/bin/fruitjam-buttons
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-buttonlog $(TARGET_DIR)/usr/bin/fruitjam-buttonlog
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-rtttl $(TARGET_DIR)/usr/bin/fruitjam-rtttl
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-wavplay $(TARGET_DIR)/usr/bin/fruitjam-wavplay
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-nc $(TARGET_DIR)/usr/bin/nc
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-uart-login $(TARGET_DIR)/usr/bin/fruitjam-uart-login
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-mem $(TARGET_DIR)/usr/bin/fruitjam-mem
	ln -sf fruitjam-mem $(TARGET_DIR)/usr/bin/free
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-uptime $(TARGET_DIR)/usr/bin/fruitjam-uptime
	ln -sf fruitjam-uptime $(TARGET_DIR)/usr/bin/uptime
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-du $(TARGET_DIR)/usr/bin/fruitjam-du
	ln -sf fruitjam-du $(TARGET_DIR)/usr/bin/du
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-ps $(TARGET_DIR)/usr/bin/fruitjam-ps
	ln -sf fruitjam-ps $(TARGET_DIR)/usr/bin/ps
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-pgrep $(TARGET_DIR)/usr/bin/fruitjam-pgrep
	ln -sf fruitjam-pgrep $(TARGET_DIR)/usr/bin/pgrep
	ln -sf fruitjam-pgrep $(TARGET_DIR)/usr/bin/pkill
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-wget $(TARGET_DIR)/usr/bin/wget
	$(INSTALL) -D -m 0755 $(@D)/fruitjam-httpd $(TARGET_DIR)/usr/sbin/fruitjam-httpd
	$(FRUITJAM_UTILS_INSTALL_FTP_TELNET)
	rm -f $(TARGET_DIR)/etc/fruitjam-wifi.conf
	rm -f $(TARGET_DIR)/usr/bin/sqlite3 $(TARGET_DIR)/usr/lib/libsqlite3*
endef

$(eval $(generic-package))
