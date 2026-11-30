include $(TOPDIR)/rules.mk

PKG_NAME:=kdae-panel
PKG_VERSION:=1.2.0
PKG_RELEASE:=1

STRIP:=:
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/kdae-panel
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Routing and Redirection
  TITLE:=Web management panel for dae (:2026) with LuCI integration
  DEPENDS:=+air6-dae +rpcd
endef

define Package/kdae-panel/conffiles
/etc/config/kdae-panel
/etc/kdae-panel/
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Compile
endef

define Package/kdae-panel/install
	$(INSTALL_DIR) $(1)/usr/bin $(1)/etc/init.d $(1)/etc/config $(1)/etc/hotplug.d/iface $(1)/lib/upgrade/keep.d
	$(INSTALL_BIN) ./files/usr/bin/kdae-panel $(1)/usr/bin/kdae-panel
	$(INSTALL_BIN) ./files/etc/init.d/kdae-panel $(1)/etc/init.d/kdae-panel
	$(INSTALL_CONF) ./files/etc/config/kdae-panel $(1)/etc/config/kdae-panel
	$(INSTALL_DATA) ./files/etc/hotplug.d/iface/90-kdae-dae $(1)/etc/hotplug.d/iface/90-kdae-dae
	printf '/etc/kdae-panel/
' > $(1)/lib/upgrade/keep.d/kdae-panel

	$(INSTALL_DIR) $(1)/usr/share/luci/menu.d $(1)/usr/share/rpcd/acl.d $(1)/www/luci-static/resources/view/kdae-panel
	$(INSTALL_DATA) ./files/usr/share/luci/menu.d/luci-app-kdae-panel.json $(1)/usr/share/luci/menu.d/luci-app-kdae-panel.json
	$(INSTALL_DATA) ./files/usr/share/rpcd/acl.d/luci-app-kdae-panel.json $(1)/usr/share/rpcd/acl.d/luci-app-kdae-panel.json
	$(INSTALL_DATA) ./files/www/luci-static/resources/kdae_setup_urls.js $(1)/www/luci-static/resources/kdae_setup_urls.js
	$(INSTALL_DATA) ./files/www/luci-static/resources/view/kdae-panel/panel.js $(1)/www/luci-static/resources/view/kdae-panel/panel.js
endef

$(eval $(call BuildPackage,kdae-panel))
