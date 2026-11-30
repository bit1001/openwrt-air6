ARCH:=aarch64
SUBTARGET:=mt6990
BOARDNAME:=MT6990 / T830
CPU_TYPE:=cortex-a53
KERNELNAME:=Image dtbs

FEATURES+=boot-part ext4 fpu gpio pci pcie rootfs-part rtc squashfs usb usbgadget

# AIR6 uses an F2FS loop overlay. On a newly created/rootfs-replaced
# overlay, mount_root invokes mkfs.f2fs before it can persist configuration.
DEFAULT_PACKAGES += audio-support fitblk kmod-usb3 libf2fs mkf2fs f2fsck rpcd-mod-rpcsys uhttpd-mod-ucode
DEFAULT_PACKAGES += luci luci-ssl luci-compat 	luci-app-air6-modem luci-app-air6-slot 	air6-modem-manager air6-modem-chain-only air6-fullband-patch air6-cpe-ui 	kmod-mt7990-wifi mtwifi-cfg-tool air6-boot-confirm 	air6-dae kdae-panel 	luci-app-firewall luci-app-package-manager 	luci-i18n-base-zh-cn luci-i18n-firewall-zh-cn luci-i18n-package-manager-zh-cn 	jq flock coreutils-timeout coremark curl ca-bundle
