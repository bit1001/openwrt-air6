include $(TOPDIR)/rules.mk

PKG_NAME:=air6-dae
PKG_VERSION:=2.1.3
PKG_RELEASE:=1

PKG_LICENSE:=AGPL-3.0-only

STRIP:=:
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/air6-dae
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Routing and Redirection
  TITLE:=dae eBPF transparent proxy adapted for SoftBank Air 6 (MT6990)
  DEPENDS:=+kmod-sched-core +kmod-sched-bpf +kmod-veth +kmod-nft-bridge +kmod-nft-tproxy +kmod-nft-socket +kmod-tun +ca-bundle
  PROVIDES:=dae
endef

define Package/air6-dae/conffiles
/etc/dae/config.dae
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Compile
	curl -fSL --retry 3 -o $(PKG_BUILD_DIR)/dae-linux-arm64.zip 		"https://github.com/daeuniverse/dae/releases/latest/download/dae-linux-arm64.zip"
	unzip -o $(PKG_BUILD_DIR)/dae-linux-arm64.zip -d $(PKG_BUILD_DIR)/unz
	mv -f $(PKG_BUILD_DIR)/unz/dae-linux-arm64 $(PKG_BUILD_DIR)/dae
	chmod 0755 $(PKG_BUILD_DIR)/dae
	cp -f $(PKG_BUILD_DIR)/unz/geoip.dat $(PKG_BUILD_DIR)/geoip.dat
	cp -f $(PKG_BUILD_DIR)/unz/geosite.dat $(PKG_BUILD_DIR)/geosite.dat
endef

define Package/air6-dae/install
	$(INSTALL_DIR) $(1)/usr/bin $(1)/etc/dae $(1)/usr/share/dae $(1)/etc/init.d $(1)/etc/modules.d $(1)/lib/upgrade/keep.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/dae $(1)/usr/bin/dae
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/geoip.dat $(1)/usr/share/dae/geoip.dat
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/geosite.dat $(1)/usr/share/dae/geosite.dat
	ln -sf /usr/share/dae/geoip.dat $(1)/etc/dae/geoip.dat
	ln -sf /usr/share/dae/geosite.dat $(1)/etc/dae/geosite.dat
	$(INSTALL_CONF) ./files/config.dae $(1)/etc/dae/config.dae
	chmod 0600 $(1)/etc/dae/config.dae
	$(INSTALL_BIN) ./files/dae.init $(1)/etc/init.d/dae
	$(INSTALL_DATA) ./files/80-dae-ebpf $(1)/etc/modules.d/80-dae-ebpf
	printf '/etc/dae/
' > $(1)/lib/upgrade/keep.d/air6-dae
endef

define Package/air6-dae/postinst
#!/bin/sh
# Keep dae disabled on fresh rootfs assembly until nodes are configured
if [ -n "$${IPKG_INSTROOT}" ]; then
	rm -f "$${IPKG_INSTROOT}/etc/rc.d/S99dae" "$${IPKG_INSTROOT}/etc/rc.d/K10dae"
fi
exit 0
endef

$(eval $(call BuildPackage,air6-dae))
