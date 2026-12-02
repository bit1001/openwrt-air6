#!/bin/sh
#
# netifd wireless driver for the MediaTek MT7992 stack managed by this program.
#
# This replaces the vendor driver scripts (the Lua mtwifi.lua / mtkdat.lua
# stack reached through /lib/netifd/wireless/mtkwifi.sh) for the "mt_dbdc"
# hardware type. All radio work is delegated to the long-running "mtwifi" ubus
# service by invoking the program itself in command-client mode
# (/usr/sbin/mtwifi <cmd>), so this script only has to describe the UCI schema
# to netifd, drive up/down, and map every wifi-iface section to its real Linux
# VAP name.
#
# Why an "mt_dbdc" script name: netifd enumerates /lib/netifd/wireless/*.sh and
# binds a `config wifi-device` to a driver by matching its `type` option against
# the driver name reported here. luci-mod-network's wireless.js keys its MTK
# handling on `hwtype == 'mt_dbdc'`, so the emitted UCI type is "mt_dbdc" and it
# must have a matching netifd driver.
#
# netifd contract (see netifd wireless.c / handler.c):
#   discovery : <script> '' dump            -> prints one JSON object (see the
#                                             add_driver block below); the value
#                                             of "name" becomes the driver name.
#   setup     : <script> mt_dbdc setup <device-section> <json>
#   teardown  : <script> mt_dbdc teardown <device-section> <json>
# where <json> carries `config` (the wifi-device options) and `interfaces`
# (every wifi-iface bound to this device, each with its own `config`).
#
# The <device-section> is the UCI section name (e.g. MT7992_1_1). The client
# normalises dots to underscores, so either spelling resolves to the same radio
# in the ubus service.

. /lib/netifd/netifd-wireless.sh

# The same binary serves both as the daemon and as this thin command client;
# there is no separate wrapper script.
WIFI_MTK=/usr/sbin/mtwifi

# How long (in seconds) to wait for the mtwifi ubus service during boot. The
# init ordering starts this service (START=19) before S20network, so the
# wait is only a safety net against a slow/absent daemon.
MT_DBDC_SERVICE_WAIT=10

init_wireless_driver "$@"

# ---------------------------------------------------------------------------
# UCI schema forwarded by netifd.
#
# Only options declared here reach the JSON passed to setup(); everything else
# in /etc/config/wireless stays in UCI and is read directly by our program.
# The common set (_wdev_common_*_config) already covers
#   device : channel hwmode band htmode noscan
#   iface  : mode ssid encryption key
# so only the extras our naming/derivation needs are added below.
# ---------------------------------------------------------------------------

drv_mt_dbdc_init_device_config() {
	# main_ifname/apcli_ifname are written by this program's `detect`
	# (ra / rai / rax ...); band is consumed as a fallback only.
	config_add_string main_ifname apcli_ifname
	config_add_string country
	config_add_int txpower beacon_int map_mode qos_enable cell_density
	config_add_boolean disabled
}

drv_mt_dbdc_init_iface_config() {
	# bss_index is emitted per interface and is the authoritative source for
	# the VAP number; ifname allows an explicit override.
	config_add_string ifname ieee80211w pmf_sha256
	config_add_int bss_index dtim_period rekey_interval mldgroup
	config_add_boolean disabled hidden wmm isolate ieee80211r ieee80211k ieee80211v
}

drv_mt_dbdc_init_vlan_config() {
	:
}

drv_mt_dbdc_init_station_config() {
	config_add_string mac key vid iface
}

# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------

_mt_dbdc_ap_prefix() {
	# Main VAP prefix per band (MT7992: 2.4G ra, 5G rai; 6G rax kept for
	# completeness). Defensive only: `detect` always writes main_ifname.
	case "$1" in
	2g) echo ra ;;
	5g) echo rai ;;
	6g) echo rax ;;
	*)  echo ra ;;
	esac
}

_mt_dbdc_apcli_prefix() {
	case "$1" in
	2g) echo apcli ;;
	5g) echo apclii ;;
	6g) echo apclix ;;
	*)  echo apcli ;;
	esac
}

# LuCI's mac80211 form omits default options (`ieee80211w=1` on sae-mixed, `wmm=1`,
# `bss_index`) and can unset `band` / `channel` (or write `channel=auto` / `phy=phy*`).
# Because vendor `/usr/sbin/mtwifi` treats omitted `ieee80211w` as `PMFMFPC=0` in `.dat`
# while still emitting `ieee80211w=1` in `hostapd.conf`, WPA3-SAE clients associate
# without MFPC and get immediately kicked with reason=20 (INVALID_AKMP / "wrong password").
# Auto-heal both radio and VAP UCI options before `/usr/sbin/mtwifi up`.
_mt_dbdc_heal_uci_device() {
	local dev="$1" mif="$2"
	local hw_band def_ch def_ht cur_band cur_ch cur_ht cur_phy cur_qos dirty=0
	local sec sdev enc pmf wmm bidx idx=0

	case "$mif:$dev" in
	rai:*|*:MT*_2) hw_band="5g"; def_ch="36"; def_ht="EHT160" ;;
	rax:*|*:MT*_3) hw_band="6g"; def_ch="37"; def_ht="EHT320" ;;
	*)             hw_band="2g"; def_ch="6";  def_ht="EHT40"  ;;
	esac

	cur_band="$(uci -q get "wireless.$dev.band" || true)"
	case "$cur_band" in
	2g|5g|6g) ;;
	*) uci -q set "wireless.$dev.band=$hw_band"; cur_band="$hw_band"; dirty=1 ;;
	esac

	cur_ch="$(uci -q get "wireless.$dev.channel" || true)"
	case "$cur_ch" in
	''|auto|0|*[!0-9]*) uci -q set "wireless.$dev.channel=$def_ch"; dirty=1 ;;
	esac

	cur_ht="$(uci -q get "wireless.$dev.htmode" || true)"
	if [ -z "$cur_ht" ]; then
		uci -q set "wireless.$dev.htmode=$def_ht"
		dirty=1
	fi

	cur_phy="$(uci -q get "wireless.$dev.phy" || true)"
	if [ -n "$cur_phy" ]; then
		uci -q delete "wireless.$dev.phy" || true
		dirty=1
	fi

	for sec in $(uci -q show wireless | sed -n "s/^wireless\.\([^.=]*\)=wifi-iface$/\1/p"); do
		sdev="$(uci -q get "wireless.$sec.device" || true)"
		[ "$sdev" = "$dev" ] || continue

		bidx="$(uci -q get "wireless.$sec.bss_index" || true)"
		if [ -z "$bidx" ]; then
			uci -q set "wireless.$sec.bss_index=$idx"
			dirty=1
		fi
		idx=$((idx + 1))

		wmm="$(uci -q get "wireless.$sec.wmm" || true)"
		if [ -z "$wmm" ]; then
			uci -q set "wireless.$sec.wmm=1"
			dirty=1
		fi

		enc="$(uci -q get "wireless.$sec.encryption" || echo none)"
		pmf="$(uci -q get "wireless.$sec.ieee80211w" || true)"
		if [ "$cur_band" = "6g" ]; then
			if [ "$pmf" != "2" ]; then
				uci -q set "wireless.$sec.ieee80211w=2"
				dirty=1
			fi
		else
			case "$enc" in
			sae*|owe*)
				case "$enc" in
				sae-mixed*)
					if [ "$pmf" != "1" ] && [ "$pmf" != "2" ]; then
						uci -q set "wireless.$sec.ieee80211w=1"
						dirty=1
					fi
					;;
				*)
					if [ "$pmf" != "2" ]; then
						uci -q set "wireless.$sec.ieee80211w=2"
						dirty=1
					fi
					;;
				esac
				;;
			*)
				if [ -z "$pmf" ]; then
					uci -q set "wireless.$sec.ieee80211w=0"
					dirty=1
				fi
				;;
			esac
		fi
	done

	[ "$dirty" = "1" ] && uci -q commit wireless || true
}

# Make sure the mtwifi ubus service can be reached, starting it on demand.
# netifd sets the radios up as soon as it starts (S20network), i.e. before
# init.d runs S50mtwifi, so at the first setup the service is usually still
# absent. Failing here is not an option: netifd disables retries for MTK, so the
# device would stay "not active" even though the daemon lights the radios up.
_mt_dbdc_wait_service() {
	local i=0

	[ -x "$WIFI_MTK" ] || {
		echo "mt_dbdc: $WIFI_MTK is missing" >&2
		return 1
	}

	ubus list 2>/dev/null | grep -qx mtwifi && return 0
	[ -x /etc/init.d/mtwifi ] && /etc/init.d/mtwifi start >/dev/null 2>&1

	while [ "$i" -lt "$MT_DBDC_SERVICE_WAIT" ]; do
		ubus list 2>/dev/null | grep -qx mtwifi && return 0
		sleep 1
		i=$((i + 1))
	done

	echo "mt_dbdc: mtwifi ubus service is not running" >&2
	return 1
}

# ---------------------------------------------------------------------------
# driver entry points
# ---------------------------------------------------------------------------

drv_mt_dbdc_cleanup() {
	# Nothing per-driver to clean up here; radio state is owned by the ubus
	# service, which tears itself down on stop.
	:
}

drv_mt_dbdc_setup() {
	local device="$1"
	local main_ifname apcli_ifname band disabled

	# netifd always passes the device section name; refuse to guess otherwise
	# so we never drive the wrong (or a phantom) radio.
	[ -n "$device" ] || return 1

	json_select config
	json_get_vars main_ifname apcli_ifname band disabled
	json_select ..

	[ "$disabled" = "1" ] && return 0

	[ -n "$main_ifname" ] || main_ifname="$(_mt_dbdc_ap_prefix "$band")"
	[ -n "$apcli_ifname" ] || apcli_ifname="$(_mt_dbdc_apcli_prefix "$band")"
	_mt_dbdc_heal_uci_device "$device" "$main_ifname"

	_mt_dbdc_wait_service || {
		# The radio cannot be started yet. Do not ask netifd to retry
		# forever; the service reconciles all radios on its own start.
		wireless_setup_failed "BACKEND_UNAVAILABLE"
		return 1
	}

	# Bring the radio (and its main VAP) up. A non-zero return means the
	# radio genuinely failed; let netifd mark the device down. The service
	# re-converges every configured BSS when it (re)starts.
	# Note: When only a wifi-iface option (e.g. key/ssid/encryption) changes in
	# LuCI, netifd's reconf path invokes setup() directly without teardown().
	# Calling `mtwifi up` while `state=up` (`hostapd_started=1`) updates `.dat`
	# without regenerating `/var/run/hostapd/hostapd-*.conf` or reloading hostapd,
	# leaving hostapd on the old passphrase/PMKSA. Tear down active VAPs first.
	# Serialize concurrent netifd per-radio setup calls to the single-threaded mtwifi daemon.
	if ! (
		exec 9>/var/lock/mt_dbdc.lock
		/usr/bin/flock -w 25 9
		if "$WIFI_MTK" status "$device" 2>/dev/null | grep -q 'state=up'; then
			"$WIFI_MTK" down "$device" >/dev/null 2>&1 || true
			rm -f /var/run/hostapd/"${main_ifname}"[0-9]* 2>/dev/null || true
		fi
		"$WIFI_MTK" up "$device"
	); then
		echo "mt_dbdc: failed to start $device" >&2
		wireless_setup_failed "DEVICE_UP_FAILED"
		return 1
	fi

	# Per-radio counters used while naming VAPs.
	mt_dbdc_main_ifname="$main_ifname"
	mt_dbdc_apcli_ifname="$apcli_ifname"
	mt_dbdc_ap_index=0
	mt_dbdc_sta_index=0

	wireless_set_data phy="$device"
	for_each_interface "ap" mt_dbdc_setup_vif
	for_each_interface "sta" mt_dbdc_setup_vif
	wireless_set_up
}

# Called by for_each_interface() with the UCI section name as $1. Registers the
# section -> Linux ifname mapping with netifd so its status (and therefore
# LuCI's iwinfo lookups) can resolve the running VAP.
mt_dbdc_setup_vif() {
	local section="$1"
	local mode disabled ifname bss_index

	json_select config
	json_get_vars mode disabled ifname bss_index
	json_select ..

	[ "$disabled" = "1" ] && return 0

	case "$mode" in
	sta)
		ifname="${mt_dbdc_apcli_ifname}${mt_dbdc_sta_index}"
		mt_dbdc_sta_index=$((mt_dbdc_sta_index + 1))
		;;
	*)
		if [ -z "$ifname" ]; then
			if [ -n "$bss_index" ]; then
				ifname="${mt_dbdc_main_ifname}${bss_index}"
			else
				ifname="${mt_dbdc_main_ifname}${mt_dbdc_ap_index}"
			fi
		fi
		mt_dbdc_ap_index=$((mt_dbdc_ap_index + 1))
		;;
	esac

	[ -n "$ifname" ] || ifname="$section"

	wireless_add_vif "$section" "$ifname"
}

drv_mt_dbdc_teardown() {
	local device="$1"

	# A failing teardown must never wedge netifd; the service owns the real
	# radio state and can be re-converged on the next setup.
	[ -n "$device" ] || return 0
	[ -x "$WIFI_MTK" ] || return 0
	( exec 9>/var/lock/mt_dbdc.lock; /usr/bin/flock -w 25 9; "$WIFI_MTK" down "$device" >/dev/null 2>&1 ) || true

	return 0
}

add_driver mt_dbdc
