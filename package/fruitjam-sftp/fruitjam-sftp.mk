FRUITJAM_SFTP_VERSION = 10.0p1
FRUITJAM_SFTP_SITE = https://cdn.openbsd.org/pub/OpenBSD/OpenSSH/portable
FRUITJAM_SFTP_SOURCE = openssh-$(FRUITJAM_SFTP_VERSION).tar.gz
FRUITJAM_SFTP_LICENSE = BSD-3-Clause, BSD-2-Clause, ISC
FRUITJAM_SFTP_LICENSE_FILES = LICENCE
FRUITJAM_SFTP_CONF_OPTS = --without-openssl --without-zlib --without-pam --without-kerberos5 --without-stackprotect --without-hardening
FRUITJAM_SFTP_CONF_ENV = LD="$(TARGET_CC)" CFLAGS="$(TARGET_CFLAGS) -ffunction-sections -fdata-sections" LDFLAGS="$(TARGET_LDFLAGS) -Wl,--gc-sections"
# The full libssh archive also compiles the interactive client and its fork()
# helpers. Only the SFTP packet, logging and filesystem routines are needed.
FRUITJAM_SFTP_MAKE_OPTS = LIBSSH_OBJS="sshbuf.o sshbuf-getput-basic.o sshbuf-misc.o ssherr.o log.o fatal.o misc.o match.o xmalloc.o utf8.o sftp-realpath.o atomicio.o addr.o addrmatch.o platform-tracing.o platform-pledge.o" sftp-server

define FRUITJAM_SFTP_INSTALL_TARGET_CMDS
	$(TARGET_CROSS)flthdr -s 32768 $(@D)/sftp-server
	$(INSTALL) -D -m 0755 $(@D)/sftp-server $(TARGET_DIR)/usr/libexec/sftp-server
endef

$(eval $(autotools-package))
