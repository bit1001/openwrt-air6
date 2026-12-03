#
# LuCI 5G modem management for Air6 (MT6990 / Quectel RG620T)
#
# Status and cell telemetry use the native QuecOpen RIL API via ubus.
# Manual AT/SMS actions remain separate from read-only status polling.
# C helpers are target binaries, so this package is architecture-specific.
#
include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-air6-modem
PKG_VERSION:=1.0.0
PKG_RELEASE:=6

PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=Air6 bring-up
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/$(PKG_NAME)
  SECTION:=luci
  CATEGORY:=LuCI
  SUBMENU:=3. Applications
  TITLE:=LuCI 5G modem management for Air6 (MT6990 / RG620T)
  DEPENDS:=+rpcd +libuci +libubox +libubus +libblobmsg-json +air6-modem-chain-only
endef

define Package/$(PKG_NAME)/description
Cellular status, SMS, dial-up control and an AT terminal for the built-in
MT6990 modem. Status, CA, EN-DC and cell measurements use the native QuecOpen
RIL API. Manual AT commands remain available through the debug terminal.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-I$(STAGING_DIR)/usr/include -L$(TOPDIR)/package/vendor/air6-modem-chain-only/files/usr/lib \
		-Wl,-rpath-link,$(TOPDIR)/package/vendor/air6-modem-chain-only/files/usr/lib \
		-o $(PKG_BUILD_DIR)/air6-nw-api $(PKG_BUILD_DIR)/air6-nw-api.c \
		-Wl,--no-as-needed -lqlril -lql_uinf -Wl,--as-needed -lblobmsg_json -lubox
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-o $(PKG_BUILD_DIR)/air6-modem-at $(PKG_BUILD_DIR)/air6-at.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-L$(TOPDIR)/package/vendor/air6-modem-chain-only/files/usr/lib \
		-Wl,-rpath-link,$(TOPDIR)/package/vendor/air6-modem-chain-only/files/usr/lib \
		-o $(PKG_BUILD_DIR)/air6-modem-sms-send $(PKG_BUILD_DIR)/air6-sms-send.c \
		-Wl,--no-as-needed -lqlril -lql_uinf
endef

define Package/$(PKG_NAME)/install
	$(INSTALL_DIR) $(1)/usr/bin $(1)/usr/libexec
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/air6-modem-at $(1)/usr/bin/air6-modem-at
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/air6-nw-api $(1)/usr/bin/air6-nw-api
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/air6-modem-sms-send $(1)/usr/bin/air6-modem-sms-send
	$(INSTALL_BIN) ./root/usr/libexec/air6-sms-sgs-fallback $(1)/usr/libexec/air6-sms-sgs-fallback

	$(INSTALL_DIR) $(1)/usr/share/rpcd/ucode
	$(INSTALL_DATA) ./root/usr/share/rpcd/ucode/luci.air6modem \
		$(1)/usr/share/rpcd/ucode/luci.air6modem

	$(INSTALL_DIR) $(1)/usr/share/rpcd/acl.d
	$(INSTALL_DATA) ./root/usr/share/rpcd/acl.d/luci-app-air6-modem.json \
		$(1)/usr/share/rpcd/acl.d/luci-app-air6-modem.json

	$(INSTALL_DIR) $(1)/usr/share/luci/menu.d
	$(INSTALL_DATA) ./root/usr/share/luci/menu.d/luci-app-air6-modem.json \
		$(1)/usr/share/luci/menu.d/luci-app-air6-modem.json

	$(INSTALL_DIR) $(1)/etc/init.d $(1)/etc/config
	$(INSTALL_BIN) ./root/etc/init.d/air6-modem-status $(1)/etc/init.d/air6-modem-status
	$(INSTALL_CONF) ./root/etc/config/air6_modem_status $(1)/etc/config/air6_modem_status

	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) ./root/usr/bin/air6-modem-status $(1)/usr/bin/air6-modem-status
	$(INSTALL_BIN) ./root/usr/bin/air6-modem-lock $(1)/usr/bin/air6-modem-lock
	$(INSTALL_BIN) ./root/usr/bin/air6-simslot $(1)/usr/bin/air6-simslot
	$(INSTALL_BIN) ./root/etc/init.d/air6-simslot $(1)/etc/init.d/air6-simslot
	$(INSTALL_CONF) ./root/etc/config/air6_simslot $(1)/etc/config/air6_simslot
	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(INSTALL_BIN) ./root/etc/uci-defaults/99-air6-simslot $(1)/etc/uci-defaults/99-air6-simslot

	$(INSTALL_DIR) $(1)/www/luci-static/resources/air6modem
	$(INSTALL_DATA) ./htdocs/luci-static/resources/air6modem/common_v2.js \
		$(1)/www/luci-static/resources/air6modem/common_v2.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/air6modem/i18n.js \
		$(1)/www/luci-static/resources/air6modem/i18n.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/air6modem/control_v1.js \
		$(1)/www/luci-static/resources/air6modem/control_v1.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/air6modem/bandauth_card.js \
		$(1)/www/luci-static/resources/air6modem/bandauth_card.js

	$(INSTALL_DIR) $(1)/usr/lib/lua/luci/i18n
	$(INSTALL_DATA) ./files/usr/lib/lua/luci/i18n/luci-app-air6-modem.en.lmo \
		$(1)/usr/lib/lua/luci/i18n/luci-app-air6-modem.en.lmo
	[ ! -f ./files/usr/lib/lua/luci/i18n/air6-modem.zh-cn.lmo ] || \
		$(INSTALL_DATA) ./files/usr/lib/lua/luci/i18n/air6-modem.zh-cn.lmo \
			$(1)/usr/lib/lua/luci/i18n/air6-modem.zh-cn.lmo

	$(INSTALL_DIR) $(1)/www/luci-static/resources/view/air6modem
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/overview_v11.js \
		$(1)/www/luci-static/resources/view/air6modem/overview_v11.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/overview_v12.js \
		$(1)/www/luci-static/resources/view/air6modem/overview_v12.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/bands_v3.js \
		$(1)/www/luci-static/resources/view/air6modem/bands_v3.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/network_v5.js \
		$(1)/www/luci-static/resources/view/air6modem/network_v5.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/sms_v5.js \
		$(1)/www/luci-static/resources/view/air6modem/sms_v5.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/terminal_v5.js \
		$(1)/www/luci-static/resources/view/air6modem/terminal_v5.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/air6modem/accel_v1.js \
		$(1)/www/luci-static/resources/view/air6modem/accel_v1.js
	$(INSTALL_DATA) ./htdocs/luci-static/resources/air6modem/unlock_v3.js \
		$(1)/www/luci-static/resources/air6modem/unlock_v3.js
endef

define Package/$(PKG_NAME)/postinst
#!/bin/sh
[ -n "$${IPKG_INSTROOT}" ] || {
	[ ! -x /etc/init.d/air6-ca-daemon ] || { /etc/init.d/air6-ca-daemon stop; /etc/init.d/air6-ca-daemon disable; } >/dev/null 2>&1
	/etc/init.d/rpcd restart >/dev/null 2>&1
	[ ! -x /etc/init.d/air6-modem-status ] || /etc/init.d/air6-modem-status stop >/dev/null 2>&1
	[ ! -x /etc/init.d/uhttpd ] || /etc/init.d/uhttpd restart >/dev/null 2>&1
	rm -f /tmp/luci-indexcache
	rm -rf /tmp/luci-modulecache
}
exit 0
endef

define Package/$(PKG_NAME)/conffiles
/etc/config/air6_modem_status
endef

$(eval $(call BuildPackage,$(PKG_NAME)))
