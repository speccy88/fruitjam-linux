FRUITJAM_MICROPYTHON_VERSION = 1.29.0
FRUITJAM_MICROPYTHON_SOURCE = micropython-$(FRUITJAM_MICROPYTHON_VERSION).tar.xz
FRUITJAM_MICROPYTHON_SITE = https://micropython.org/resources/source
FRUITJAM_MICROPYTHON_EXTRA_DOWNLOADS = https://curl.se/ca/cacert-2026-11-05.pem
FRUITJAM_MICROPYTHON_DEPENDENCIES = host-python3
FRUITJAM_MICROPYTHON_LICENSE = MIT, Apache-2.0 or GPL-2.0-or-later (mbedTLS), MPL-2.0 (CA certificates)
FRUITJAM_MICROPYTHON_LICENSE_FILES = LICENSE lib/mbedtls/LICENSE

define FRUITJAM_MICROPYTHON_CONFIGURE_CMDS
	mkdir -p $(@D)/ports/unix/variants/fruitjam
	cp $(FRUITJAM_MICROPYTHON_PKGDIR)/variant/* $(@D)/ports/unix/variants/fruitjam/
	$(HOST_DIR)/bin/python3 $(FRUITJAM_MICROPYTHON_PKGDIR)/prepare.py $(@D)
	$(HOST_DIR)/bin/python3 $(FRUITJAM_MICROPYTHON_PKGDIR)/roots.py \
		$(FRUITJAM_MICROPYTHON_DL_DIR)/cacert-2026-11-05.pem $(@D)/roots
endef

define FRUITJAM_MICROPYTHON_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/ports/unix VARIANT=fruitjam \
		CROSS_COMPILE="$(TARGET_CROSS)" \
		CFLAGS_EXTRA="$(TARGET_CFLAGS) -fno-unwind-tables -fno-asynchronous-unwind-tables" \
		LDFLAGS_EXTRA="$(TARGET_LDFLAGS)" STRIP=: SIZE=: CWARN=-Wall
	$(TARGET_CROSS)flthdr -s 32768 $(@D)/ports/unix/build-fruitjam/micropython
endef

define FRUITJAM_MICROPYTHON_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/ports/unix/build-fruitjam/micropython $(TARGET_DIR)/usr/bin/micropython
	$(INSTALL) -D -m 0755 $(FRUITJAM_MICROPYTHON_PKGDIR)/fruitjam-fetch $(TARGET_DIR)/usr/bin/fruitjam-fetch
	$(INSTALL) -D -m 0644 $(FRUITJAM_MICROPYTHON_PKGDIR)/requests.py $(TARGET_DIR)/usr/lib/micropython/requests.py
	$(INSTALL) -D -m 0644 $(FRUITJAM_MICROPYTHON_PKGDIR)/ssl.py $(TARGET_DIR)/usr/lib/micropython/ssl.py
	$(INSTALL) -D -m 0644 $(@D)/roots $(TARGET_DIR)/etc/ssl/fruitjam-roots
endef

$(eval $(generic-package))
