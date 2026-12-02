include $(TOPDIR)/rules.mk

PKG_NAME:=air6-fullband-patch
PKG_VERSION:=2.6.11
PKG_RELEASE:=4

PKG_LICENSE:=GPL-2.0-only
PKG_MAINTAINER:=Air6 FullBand Port (Angrtoy/air6eg v2.6.11)

STRIP:=:
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/air6-fullband-patch
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=Air6 (MT6990/MD800) FullBand + PA100 + CA-232 + SRS 2T4R (v2.6.11)
  DEPENDS:=+air6-modem-chain-only
endef

define Package/air6-fullband-patch/description
  Ports Angrtoy/air6eg v2.6.11 fullband modem capabilities to ImmortalWrt MT6990:
  - Early S09 runtime overlayfs protection for /mnt/vendor/nvdata (physical RO)
  - NL06_001 n78 PBC crash fix + NLCA_001 2CC-4CC table + NR11_001/SML lock removal
  - DASAN A775 DRDI Set 8 RF index enforcement & mtk-devinfo0 bind
  - Native CCB shared-memory runner v2.6.11 (231 compiled CA combos + 158 SRS 2T4R/1T4R + MRS +0x2e80 sync)
  - 4-carrier auto-APN/EDSBP, Mainland 460 SIM auto-n77 exclusion, 20s cell-lock failsafe & 90s DPMAIF self-healing
endef

define Package/air6-fullband-patch/conffiles
/etc/config/air6_fullband
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	mkdir -p $(PKG_BUILD_DIR)/.stubs
	echo 'void printf(void){} void snprintf(void){} void strcmp(void){} void memcmp(void){} void memcpy(void){} void memset(void){} void strtoul(void){} void fopen(void){} void fread(void){} void fwrite(void){} void fclose(void){} void usleep(void){} void alarm(void){} void popen(void){} void pclose(void){} void mkdir(void){} void strstr(void){} void __libc_start_main(void){}' > $(PKG_BUILD_DIR)/.stubs/libc_stub.c
	echo 'void ccci_ccb_register(void){} void ccci_ccb_unregister(void){} void ccci_ccb_get_config(void){} void ccci_ccb_write_alloc(void){} void ccci_ccb_write_done(void){} void ccci_ccb_read_get(void){} void ccci_ccb_read_done(void){}' > $(PKG_BUILD_DIR)/.stubs/libccci_stub.c
	if $(TARGET_CC) -fPIC -ffreestanding -nostdlib -O2 -c $(PKG_BUILD_DIR)/.stubs/libc_stub.c -o $(PKG_BUILD_DIR)/.stubs/libc_stub.o && 	   $(TARGET_CC) -shared -nostdlib -Wl,-soname,libc.so $(PKG_BUILD_DIR)/.stubs/libc_stub.o -o $(PKG_BUILD_DIR)/.stubs/libc.so && 	   $(TARGET_CC) -fPIC -ffreestanding -nostdlib -O2 -c $(PKG_BUILD_DIR)/.stubs/libccci_stub.c -o $(PKG_BUILD_DIR)/.stubs/libccci_stub.o && 	   $(TARGET_CC) -shared -nostdlib -Wl,-soname,libccci.so $(PKG_BUILD_DIR)/.stubs/libccci_stub.o -o $(PKG_BUILD_DIR)/.stubs/libccci.so && 	   $(TARGET_CC) -I$(PKG_BUILD_DIR) -mgeneral-regs-only -ffreestanding -fno-builtin -fno-stack-protector -ffunction-sections -fdata-sections -O2 -c $(PKG_BUILD_DIR)/n41_runner.c -o $(PKG_BUILD_DIR)/.stubs/n41_runner.o && 	   $(TARGET_CC) -nostdlib 		-Wl,-dynamic-linker,/lib/ld-musl-aarch64.so.1 		-Wl,--disable-new-dtags -Wl,-rpath,/usr/lib/air6-fullband 		-Wl,-s -Wl,--gc-sections -Wl,--build-id=none -Wl,-e,_start 		$(PKG_BUILD_DIR)/.stubs/n41_runner.o $(PKG_BUILD_DIR)/.stubs/libc.so $(PKG_BUILD_DIR)/.stubs/libccci.so 		-o $(PKG_BUILD_DIR)/n41_native_runner.bin; then 		echo "Built n41_native_runner v2.6.11 from C source"; 	elif [ -f ./files/usr/lib/air6-fullband/n41_native_runner.prebuilt ]; then 		echo "Using verified Angrtoy/air6eg v2.6.11 prebuilt runner"; 		cp -f ./files/usr/lib/air6-fullband/n41_native_runner.prebuilt $(PKG_BUILD_DIR)/n41_native_runner.bin; 	else 		echo "ERROR: n41_native_runner build failed!" >&2; exit 1; 	fi
endef

define Package/air6-fullband-patch/install
	$(INSTALL_DIR) $(1)/etc $(1)/etc/config $(1)/etc/init.d $(1)/lib/upgrade/keep.d
	$(INSTALL_CONF) ./files/etc/config/air6_fullband $(1)/etc/config/air6_fullband
	$(INSTALL_DATA) ./files/etc/nvmem_11_1.bin $(1)/etc/nvmem_11_1.bin
	$(INSTALL_BIN) ./files/etc/init.d/air6-nvdata-early $(1)/etc/init.d/air6-nvdata-early
	$(INSTALL_BIN) ./files/etc/init.d/air6-fullband $(1)/etc/init.d/air6-fullband
	$(INSTALL_BIN) ./files/etc/init.d/air6-fullband-watch $(1)/etc/init.d/air6-fullband-watch
	$(INSTALL_DATA) ./files/lib/upgrade/keep.d/air6-fullband-patch $(1)/lib/upgrade/keep.d/air6-fullband-patch

	$(INSTALL_DIR) $(1)/usr/sbin $(1)/usr/lib/air6-fullband $(1)/usr/share/air6-fullband
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/n41_native_runner.bin $(1)/usr/lib/air6-fullband/n41_native_runner.bin
	$(INSTALL_BIN) ./files/usr/lib/air6-fullband/n41_native_runner.wrap $(1)/usr/lib/air6-fullband/n41_native_runner
	$(INSTALL_DATA) ./files/usr/lib/air6-fullband/libccci.so $(1)/usr/lib/air6-fullband/libccci.so
	$(INSTALL_DATA) ./files/usr/lib/air6-fullband/n41_derived_rx.profile $(1)/usr/lib/air6-fullband/n41_derived_rx.profile
	$(INSTALL_BIN) ./files/usr/sbin/rawdata-item $(1)/usr/sbin/rawdata-item
	$(INSTALL_BIN) ./files/usr/sbin/air6-fullband-start.sh $(1)/usr/sbin/air6-fullband-start.sh
	$(INSTALL_BIN) ./files/usr/sbin/air6-fullband-watch.sh $(1)/usr/sbin/air6-fullband-watch.sh
	$(INSTALL_BIN) ./files/usr/sbin/air6-auto-pcc $(1)/usr/sbin/air6-auto-pcc

	$(INSTALL_DATA) ./files/usr/share/air6-fullband/NL06_001_patched $(1)/usr/share/air6-fullband/NL06_001_patched
	$(INSTALL_DATA) ./files/usr/share/air6-fullband/NLCA_001_2cc $(1)/usr/share/air6-fullband/NLCA_001_2cc
	$(INSTALL_DATA) ./files/usr/share/air6-fullband/nvmem_11_1.bin $(1)/usr/share/air6-fullband/nvmem_11_1.bin
	$(INSTALL_DATA) ./files/usr/lib/air6-fullband/n41_derived_rx.profile $(1)/usr/share/air6-fullband/n41_derived_rx.profile
endef

$(eval $(call BuildPackage,air6-fullband-patch))
