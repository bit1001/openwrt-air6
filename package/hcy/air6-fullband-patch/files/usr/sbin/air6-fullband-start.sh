#!/bin/sh
# ==============================================================================
# Air6 FullBand + CA-232 + MML1 Provisioning Flow for openwrt-air6 (Linux 6.18.51)
# Strict cellular interface: network.modem5g (never modifies network.wan / eth1)
# ==============================================================================
set -u
umask 077

BASE="/usr/lib/air6-fullband"
N41_BIN="$BASE/n41_native_runner"
PROFILE="$BASE/n41_derived_rx.profile"
[ -f "$PROFILE" ] || PROFILE="/usr/share/air6-fullband/n41_derived_rx.profile"
SEED_DIR="/usr/share/air6-fullband"
STATE_ROOT="/tmp/air6-nr-state"
PERSIST_DIR="/etc/air6-fullband"
WORKER_LOCK="/tmp/air6-nr-worker.lock"
CONTROL_ACTIVE="/tmp/air6-modem-control.active"
RECOVERY_LOCK="/var/lock/air6-modem-recovery.lock"
MODEM_LOCK="/var/lock/luci-modem5g-control.lock"
STATUS_FILE="/tmp/air6_n41_status"
CELL_IFACE="modem5g"

mkdir -p "$STATE_ROOT" "$PERSIST_DIR"
rm -f "$STATE_ROOT/disabled" /etc/air6-nr.disabled 2>/dev/null || true

mkdir "$WORKER_LOCK" 2>/dev/null || exit 0
RECOVERY_OWNED=0
cleanup_locks() {
	rm -f "$CONTROL_ACTIVE"
	[ "$RECOVERY_OWNED" = "1" ] && rmdir "$RECOVERY_LOCK" 2>/dev/null || true
	rmdir "$WORKER_LOCK" 2>/dev/null || true
}
trap cleanup_locks EXIT INT TERM

log() { logger -t air6-fullband "$*"; }

uci_bool() {
	local v
	v="$(uci -q get "air6_fullband.main.$1" || echo "$2")"
	[ "$v" = "1" ] || [ "$v" = "true" ]
}

atn=0
at() {
	local cmd="$1" t="${2:-12}" out p txt rc=1
	atn=$((atn + 1))
	out="/tmp/air6-fb-at.$$.$atn"
	if [ -x /usr/bin/modem5g-at ]; then
		if [ -x /usr/bin/timeout ]; then
			/usr/bin/timeout "$t" /usr/bin/modem5g-at "$cmd" >"$out" 2>/dev/null
		else
			/usr/bin/modem5g-at "$cmd" >"$out" 2>/dev/null
		fi
		rc=$?
		txt="$(tr -d '\r' <"$out" 2>/dev/null || true)"
		rm -f "$out"
		if [ -n "$txt" ] && { [ "$rc" -eq 0 ] || printf '%s\n' "$txt" | grep -qE '(^|[[:space:]])(OK|ERROR|\+CME ERROR:|\+CMS ERROR:)'; }; then
			printf '%s\n' "$txt"
			return 0
		fi
	fi
	(
		exec 8>"$MODEM_LOCK"
		/usr/bin/flock -w 4 8 2>/dev/null || true
		mipc_wan_cli --at_cmd "$cmd"
	) >"$out" 2>/dev/null &
	p=$!
	while [ "$t" -gt 0 ] && kill -0 "$p" 2>/dev/null; do
		sleep 1
		t=$((t - 1))
	done
	if kill -0 "$p" 2>/dev/null; then
		kill -9 "$p" 2>/dev/null || true
		killall -9 mipc_wan_cli 2>/dev/null || true
	fi
	txt="$(tr -d '\r' <"$out" 2>/dev/null || true)"
	rm -f "$out"
	printf '%s\n' "$txt"
}

wait_md1_ready() {
	local w=0
	while [ "$w" -lt 60 ]; do
		if grep -q "md1:4" /sys/kernel/ccci/boot 2>/dev/null; then
			if at "AT" 4 | grep -q "OK"; then
				return 0
			fi
			# Recover wedged ttyCMIPC6 / mipc_wan_cli (upstream 5d3af82)
			killall -9 mipc_wan_cli 2>/dev/null || true
			sleep 1
			if at "AT" 4 | grep -q "OK"; then
				return 0
			fi
			if [ "$w" -eq 16 ] && [ -x /etc/init.d/mipc_wan.init ]; then
				/etc/init.d/mipc_wan.init restart >/dev/null 2>&1 || true
			fi
		fi
		sleep 2
		w=$((w + 2))
	done
	return 1
}

wait_sim() {
	local max_s="$1" i=0 cpin_resp
	while [ "$i" -lt "$max_s" ]; do
		cpin_resp="$(at "AT+CPIN?" 5)"
		printf '%s\n' "$cpin_resp" | grep -q "READY" && return 0
		if printf '%s\n' "$cpin_resp" | grep -qE "PH-NET PIN|PH-SP PIN"; then
			log "SoftBank SIMLock detected; applying SML permanent unlock..."
			rm -f /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/D2A0* 2>/dev/null || true
			at 'AT+ESMLCK=0,0,"50603202"' 5 >/dev/null
			at 'AT+ESMLCK=2,0,"50603202"' 5 >/dev/null
			at 'AT+ESMLCK=0,3' 5 >/dev/null
			at 'AT+ESMLCK=2,3' 5 >/dev/null
			sync
			at "AT+CFUN=0" 12 >/dev/null
			sleep 2
			at "AT+CFUN=1" 12 >/dev/null
		elif printf '%s\n' "$cpin_resp" | grep -qE "SIM PIN|SIM PUK"; then
			log "SIM requires user PIN/PUK; standing by"
			return 1
		fi
		if [ "$i" -eq 14 ]; then
			if at "AT+CFUN?" 5 | grep -q "+CFUN: *0"; then
				at "AT+EFUN=1" 5 >/dev/null
				at "AT+CFUN=1" 10 >/dev/null
			fi
		fi
		sleep 2
		i=$((i + 2))
	done
	return 1
}

lookup_sim_db_apn() {
	local apn_data
	apn_data="$(ql_datacall --apn_provision_by_sim 2>/dev/null || true)"
	[ -n "$apn_data" ] || return 1
	(
		. /usr/share/libubox/jshn.sh
		json_load "$apn_data" 2>/dev/null || exit 1
		json_get_var db_apn apn
		json_get_var db_auth auth_type
		json_get_var db_user user
		json_get_var db_pass password
		printf '%s|%s|%s|%s\n' "${db_apn:-}" "${db_auth:-0}" "${db_user:-}" "${db_pass:-}"
	) 2>/dev/null
}

BOOT_ID="$(cat /proc/sys/kernel/random/boot_id)"
RUN_DIR="$STATE_ROOT/$BOOT_ID${AIR6_RUN_SUFFIX:-}"

if [ -z "${AIR6_RUN_SUFFIX:-}" ] && [ -f "$STATE_ROOT/$BOOT_ID/completed" ]; then
	exit 0
fi

log "Waiting for MD800 (md1:4) and AT channel..."
if ! wait_md1_ready; then
	log "ERROR: MD800 or AT channel did not become ready within 60s"
	exit 1
fi

# Pause air6-data-watchdog during initialization
w_lock=0
while ! mkdir "$RECOVERY_LOCK" 2>/dev/null; do
	[ "$w_lock" -ge 20 ] && break
	sleep 1
	w_lock=$((w_lock + 1))
done
[ -d "$RECOVERY_LOCK" ] && RECOVERY_OWNED=1
printf 'PID=%s\nSTARTED=%s\n' "$$" "$(date +%s)" > "$CONTROL_ACTIVE"

# Re-verify NL06_001 & NLCA_001 in case ccci_fsd BinRegion restore overwrote them on first boot
rm -f /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/D2A0* /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/NR11_001 2>/dev/null || true
if [ -f "$SEED_DIR/NL06_001_patched" ] && [ -d /mnt/vendor/nvdata/md/NVRAM/CALIBRAT ]; then
	nl06_src="$(md5sum "$SEED_DIR/NL06_001_patched" | awk '{print $1}')"
	nl06_cur="$(md5sum /mnt/vendor/nvdata/md/NVRAM/CALIBRAT/NL06_001 2>/dev/null | awk '{print $1}')"
	if [ "$nl06_src" != "$nl06_cur" ]; then
		cp -f "$SEED_DIR/NL06_001_patched" /mnt/vendor/nvdata/md/NVRAM/CALIBRAT/NL06_001
		chmod 0644 /mnt/vendor/nvdata/md/NVRAM/CALIBRAT/NL06_001
		sync
		log "Re-restored CALIBRAT/NL06_001 after BinRegion sync; reloading MD1"
		/usr/bin/timeout 6 mipc_wan_cli --at_cmd "AT+CFUN=1,1" >/dev/null 2>&1 || true
		sleep 6
		rm -f /tmp/air6-atcid.failed /tmp/modem5g-at.failed /tmp/air6-modem-at.failed 2>/dev/null || true
		[ -x /etc/init.d/atcid ] && /etc/init.d/atcid restart >/dev/null 2>&1 || true
		wait_md1_ready || true
	fi
fi
if [ -f "$SEED_DIR/NLCA_001_2cc" ] && [ -d /mnt/vendor/nvdata/md/NVRAM/NVD_DATA ]; then
	cp -f "$SEED_DIR/NLCA_001_2cc" /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/NLCA_001
	chmod 0644 /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/NLCA_001
fi

# 2. Enforce external physical Nano-SIM slot (QUIMSLOT=1; slot 2 is onboard SoftBank eSIM) & clear cell lock
if uci_bool force_sim1 1; then
	cur_qslot="$(at "AT+QUIMSLOT?" 5 | sed -n 's/.*+QUIMSLOT: *\([0-9][0-9]*\).*/\1/p' | head -n 1)"
	if [ -n "$cur_qslot" ] && [ "$cur_qslot" != "1" ]; then
		log "Switching from UIM slot $cur_qslot to physical Nano-SIM (Slot 1)"
		at "AT+QUIMSLOT=1" 10 >/dev/null
		sleep 3
	fi
fi
at "AT+EMMCHLCK=0" 5 >/dev/null

# 3. Check SIM & auto-unlock SoftBank SIMLock
SIM_PRESENT=0
if wait_sim 30; then
	SIM_PRESENT=1
fi

IMSI=""
PLMN=""
CARRIER="NOSIM"
SBP=""
APN=""
AUTH="0"
USER_N=""
PASS_W=""
IS_INTL="0"

if [ "$SIM_PRESENT" = "1" ]; then
	IMSI="$(at "AT+CIMI" 5 | grep -E '^[0-9]{14,15}$' | head -n 1 || true)"
	PLMN="$(printf '%s' "$IMSI" | cut -c1-5)"
	case "$PLMN" in
		46000|46002|46004|46007|46008|46013|46020)
			CARRIER="CMCC"; SBP="1"; APN="cmnet" ;;
		46015)
			CARRIER="CBN";  SBP="1"; APN="cbnet" ;;
		46001|46006|46009|46010)
			CARRIER="CU";   SBP="2"; APN="3gnet" ;;
		46003|46005|46011|46012)
			CARRIER="CT";   SBP="3"; APN="ctnet"; AUTH="3"; USER_N="ctnet@mycdma.cn"; PASS_W="vnet.mobi" ;;
		44020*)
			CARRIER="SBK";  SBP="50"; APN=""; IS_INTL="1" ;;
		*)
			CARRIER="GLOBAL"; SBP="0"; APN=""; IS_INTL="1" ;;
	esac

	if [ "$IS_INTL" = "1" ]; then
		db_row="$(lookup_sim_db_apn || true)"
		if [ -n "$db_row" ]; then
			IFS='|' read -r db_apn db_auth db_u db_p <<EOF
$db_row
EOF
			if [ -n "$db_apn" ]; then
				APN="$db_apn"; AUTH="${db_auth:-0}"; USER_N="${db_u:-}"; PASS_W="${db_p:-}"
			fi
		fi
	fi
fi

TARGET_LTE_EPBSEH="0800008500000300"
PRE_NR_EPBSEH="080000040000010000007000"
TARGET_NR_EPBSEH="080000850000010000007000"

if uci_bool cn_460_exclude_n77 1; then
	case "$PLMN" in
		460*)
			TARGET_NR_EPBSEH="080000850000010000006000"
			PRE_NR_EPBSEH="080000040000010000006000"
			log "Mainland China SIM ($PLMN) detected -> excluding n77 so 3.5GHz C-band resolves to n78"
			;;
	esac
fi

LAST_IMSI="$(cat "$PERSIST_DIR/last_imsi" 2>/dev/null || true)"
SIM_CHANGED=0
if [ -n "$IMSI" ] && [ "$IMSI" != "$LAST_IMSI" ]; then
	SIM_CHANGED=1
	printf '%s\n' "$IMSI" > "$PERSIST_DIR/last_imsi"
	rm -f /etc/modem5g-lock.state
fi

# 4. Provision EDSBP & network.modem5g (strictly modem5g, NEVER network.wan)
SBP_CHANGED=0
if [ -n "$SBP" ] && uci_bool auto_apn_sbp 1; then
	cur_sbp="$(at "AT+EDSBP?" 5 | sed -n 's/^+EDSBP: *\([0-9][0-9]*\).*/\1/p' | head -n 1)"
	if [ -n "$cur_sbp" ] && [ "$cur_sbp" != "$SBP" ]; then
		at "AT+EDSBP=$SBP" 10 >/dev/null
		SBP_CHANGED=1
		log "Updated carrier EDSBP ($cur_sbp -> $SBP)"
	fi

	if [ "$(uci -q get "network.$CELL_IFACE")" = "interface" ]; then
		if [ -n "$APN" ]; then
			cur_apn="$(uci -q get "network.$CELL_IFACE.apn" || true)"
			cur_plmn="$(uci -q get "network.$CELL_IFACE.plmn" || true)"
			if [ "$SIM_CHANGED" = "1" ] || [ "$cur_apn" != "$APN" ] || [ "$cur_plmn" != "$PLMN" ]; then
				uci -q set "network.$CELL_IFACE.apn=$APN"
				uci -q set "network.$CELL_IFACE.iaapn=$APN"
				uci -q set "network.$CELL_IFACE.plmn=$PLMN"
				uci -q set "network.$CELL_IFACE.auth=$AUTH"
				uci -q set "network.$CELL_IFACE.username=$USER_N"
				uci -q set "network.$CELL_IFACE.password=$PASS_W"
				uci -q set "network.$CELL_IFACE.iptype=3"
				uci -q set "network.$CELL_IFACE.roamingtype=3"
				uci -q set "network.$CELL_IFACE.auto_conf=1"
				uci -q commit network
				mipc_wan_cli --apn_ia_set "$APN" >/dev/null 2>&1 || true
				log "Configured network.$CELL_IFACE APN='$APN' for $CARRIER ($PLMN)"
			fi
		elif [ "$IS_INTL" = "1" ]; then
			uci -q set "network.$CELL_IFACE.auto_conf=1"
			uci -q commit network
		fi
	else
		log "WARN: network.$CELL_IFACE not found in UCI; skipping APN write (network.wan untouched)"
	fi
fi

# 5. Enable MediaTek MD800 NR/LTE CA, 4CC FR1, 2CC UL, VoNR, IMS/SMS & SRS TX Switch flags
log "Enabling MediaTek NR/LTE CA, 4CC, IMS/SMS & SRS SBP flags..."
at 'AT+EGMC=1,"NR_CAP_UPDATE",0' 8 >/dev/null
for feat in SBP_NR_CA SBP_NR_SRS_TX_SWITCH SBP_LTE_CA SBP_NW_SUPPORT_VONR SBP_CUSTOM_SETTING_FOR_SMS_OVER_NAS5G_SUPPORT; do
	at "AT+ESBP=5,\"$feat\",1" 5 >/dev/null
done
at 'AT+ESBP=5,"SBP_L5_SEND_EIMSCFG_AUTO",0' 5 >/dev/null
at 'AT+ESBP=6,"SBP_NR_CA_MAX_CC_NUM",4' 5 >/dev/null
at 'AT+ESBP=6,"SBP_NR_CA_MAX_CC_FR1_NUM",4' 5 >/dev/null
at 'AT+ESBP=6,"SBP_NR_CA_MAX_UL_CC_NUM",2' 5 >/dev/null
at 'AT+ECFGSET="sms_support","1"' 5 >/dev/null
at 'AT+ECFGSET="voice_support","1"' 5 >/dev/null
at 'AT+ECFGSET="mncmcc_pass_flag","1"' 5 >/dev/null
at 'AT+ECFGSET="open_volte_cc","1"' 5 >/dev/null
at 'AT+C5GUSMS=2,1' 5 >/dev/null
at 'AT+CGSMS=2' 5 >/dev/null
at 'AT+CIREG=2' 5 >/dev/null
at 'AT+CPMS="MT","MT","MT"' 5 >/dev/null
if ! at 'AT+CGDCONT?' 5 | grep -qi ',"ims"'; then
	at 'AT+CGDCONT=3,"IPV4V6","ims"' 5 >/dev/null
fi
at 'AT+ECNCFG=1,1,1,0,0,0' 5 >/dev/null
at 'AT+EIMSCFG=3,0,0,0,1,1' 5 >/dev/null
mipc_wan_cli --ims_set_config 3 >/dev/null 2>&1 || true
at 'AT+ECASW=1' 5 >/dev/null
at 'AT+ECAINFO=1' 5 >/dev/null

# 6. Set EPBSEH band mask (preserve explicit user band lock across reboots if SIM unchanged)
EPBSEH_CHANGED=0
USER_BAND_LOCK=0
if [ "$SIM_CHANGED" = "0" ] && [ -f /etc/modem5g-lock.state ] &&
   grep -qx 'MODE=bands' /etc/modem5g-lock.state 2>/dev/null &&
   grep -qx 'STATUS=verified' /etc/modem5g-lock.state 2>/dev/null; then
	USER_BAND_LOCK=1
fi

if [ "$USER_BAND_LOCK" = "0" ]; then
	cur_epbseh="$(at 'AT+EPBSEH?' 5)"
	if ! printf '%s\n' "$cur_epbseh" | grep -qi "\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\""; then
		EPBSEH_CHANGED=1
		if ! at "AT+EPBSEH=\"00000002\",\"00000080\",\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\"" 8 | grep -q "OK"; then
			at "AT+EPBSEH=\"00000002\",\"00000080\",\"0000008100000300\",\"$PRE_NR_EPBSEH\"" 8 >/dev/null
		fi
	fi
fi
rm -f /mnt/vendor/nvdata/md/NVRAM/NVD_DATA/NR11_001 2>/dev/null || true

SAVED_ERAT="$(at "AT+ERAT?" 5 | awk -F, '/^\+ERAT:/ {gsub(/ /,"",$3);gsub(/ /,"",$4);print $3 "," $4}' | head -n 1)"
printf '%s\n' "$SAVED_ERAT" | grep -Eq '^[0-9]+,[0-9]+$' || SAVED_ERAT="21,128"
[ "$SAVED_ERAT" = "3,0" ] && SAVED_ERAT="21,128"

# 7. Check if modem already has native ROM/DRDI FullBand (e.g. Iteration 9 V86.P56); else inject via CCB
APPLY_FALLBACK=0
NEED_REREG=1
NATIVE_ROM_INFO="$("$N41_BIN" check-native 2>/dev/null | grep '^NATIVE_FULLBAND_ROM ' || true)"
if [ -n "$NATIVE_ROM_INFO" ]; then
	rm -f "$STATE_ROOT/current"
	MD_PROF="$(printf '%s\n' "$NATIVE_ROM_INFO" | sed -n 's/.*profile=\([^ ]*\).*/\1/p')"
	[ -n "$MD_PROF" ] || MD_PROF="V86.P56"
	if [ "$USER_BAND_LOCK" = "0" ] && [ "$EPBSEH_CHANGED" = "1" ]; then
		at "AT+EPBSEH=\"00000002\",\"00000080\",\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\"" 8 >/dev/null || true
	fi
	if [ "$SBP_CHANGED" = "1" ] || [ "$SIM_CHANGED" = "1" ]; then
		at "AT+COPS=2" 15 >/dev/null
		at "AT+ERAT=3,0" 8 >/dev/null
		at "AT+ERAT=$SAVED_ERAT" 8 >/dev/null
		at "AT+ESBP=1,1533,1,1" 8 >/dev/null
	elif [ "$EPBSEH_CHANGED" = "0" ]; then
		if_st="$(ubus call "network.interface.$CELL_IFACE" status 2>/dev/null || true)"
		if printf '%s\n' "$if_st" | grep -qE '"(up|pending)": *true'; then
			NEED_REREG=0
		fi
	fi
	printf 'boot=%s state=applied arch=NATIVE_ROM_FULLBAND ca=218 ver=26.12.01 profile=%s verify_rc=0 carrier=%s ts=%s\n' \
		"$BOOT_ID" "$MD_PROF" "$CARRIER" "$(date '+%Y-%m-%d_%H:%M:%S')" > "$STATUS_FILE"
	log "Detected native FullBand + PA100 + CA-218 ROM ($MD_PROF); skipping redundant CCB RAM injection"
else
	WAS_IF_UP=0
	if ubus call "network.interface.$CELL_IFACE" status 2>/dev/null | grep -q '"up": *true'; then
		WAS_IF_UP=1
	fi
	ifdown "$CELL_IFACE" >/dev/null 2>&1 || true
	ql_datacall --data_call_deact 1 >/dev/null 2>&1 || true
	[ "$WAS_IF_UP" = "1" ] && sleep 3

	if [ -L "$STATE_ROOT/current" ] && "$N41_BIN" verify-normal "$STATE_ROOT/current" >/dev/null 2>&1; then
		MD_PROF="$(tr -d '\000\r\n ' <"$STATE_ROOT/current/md_profile" 2>/dev/null || echo "auto")"
		log "Modem RAM tables already active ($MD_PROF, FullBand + CA-232 + SRS + MML1)"
		at "AT+EPBSEH=\"00000002\",\"00000080\",\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\"" 8 >/dev/null || true
		if [ "$SBP_CHANGED" = "1" ] || [ "$SIM_CHANGED" = "1" ]; then
			at "AT+COPS=2" 15 >/dev/null
			at "AT+ERAT=3,0" 8 >/dev/null
			"$N41_BIN" refresh-ca "$STATE_ROOT/current" >/dev/null 2>&1 || true
			at "AT+ERAT=$SAVED_ERAT" 8 >/dev/null
			at "AT+ESBP=1,1533,1,1" 8 >/dev/null
		fi
		printf 'boot=%s state=applied arch=CA232_FULLBAND substate=already_active profile=%s verify_rc=0 carrier=%s ts=%s\n' \
			"$BOOT_ID" "$MD_PROF" "$CARRIER" "$(date '+%Y-%m-%d_%H:%M:%S')" > "$STATUS_FILE"
	else
		mkdir -p "$RUN_DIR"
		rm -rf "$RUN_DIR/native"
		ln -sfn "$RUN_DIR/native" "$STATE_ROOT/current"
		at "AT+COPS=2" 15 >/dev/null
		at "AT+CFUN=0" 20 >/dev/null
		CFUN_OK=0
		for _i in 1 2 3 4 5 6; do
			if at "AT+CFUN?" 5 | grep -Eq '^\+CFUN: *0([^0-9]|$)'; then
				CFUN_OK=1
				break
			fi
			[ "$_i" = "3" ] && at "AT+CFUN=0" 15 >/dev/null
			sleep 1
		done

		APPLY_RC=1
		MD1_RELOAD_FLAG="/tmp/air6-md1-reloaded.$BOOT_ID"
		for _try in 1 2 3; do
			[ ! -f "$RUN_DIR/native/modem_restart_required" ] && rm -rf "$RUN_DIR/native"
			killall -9 mipc_wan_cli 2>/dev/null || true
			APPLY_RC=0
			"$N41_BIN" apply-rf-off "$PROFILE" "$RUN_DIR/native" >>/tmp/n41_runner_last.log 2>&1 || APPLY_RC=$?
			[ "$APPLY_RC" = "0" ] && break
			FAIL_CODE="$(hexdump -e '1/4 "%d"' "$RUN_DIR/native/failure_code.bin" 2>/dev/null || true)"
			log "n41_native_runner apply-rf-off attempt $_try rc=$APPLY_RC fail_code=${FAIL_CODE:-none} (cfun_off=$CFUN_OK)"
			if [ "$_try" = "1" ] && [ "$CFUN_OK" = "0" ]; then
				at "AT+CFUN=0" 15 >/dev/null
				sleep 2
				at "AT+CFUN?" 5 | grep -Eq '^\+CFUN: *0([^0-9]|$)' && CFUN_OK=1 || true
			elif [ "$_try" -lt 3 ] && [ ! -f "$MD1_RELOAD_FLAG" ]; then
				touch "$MD1_RELOAD_FLAG"
				log "MD1 RAM dirty or pre-upgrade state detected; reloading clean MD1 once via AT+CFUN=1,1"
				at "AT+EMETACFG=0" 6 >/dev/null || true
				at "AT+CFUN=1,1" 8 >/dev/null || true
				_mi=0
				while [ "$_mi" -lt 25 ]; do
					sleep 1
					_mi=$((_mi + 1))
					[ "$_mi" -ge 6 ] && grep -q "md1:4" /sys/kernel/ccci/boot 2>/dev/null && break
				done
				sleep 3
				wait_md1_ready || true
				[ "$SIM_PRESENT" = "1" ] && wait_sim 30 || true
				if [ -n "$SBP" ] && [ "$SBP" != "0" ]; then
					cur_sbp_rl="$(at "AT+EDSBP?" 5 | sed -n 's/^+EDSBP: *\([0-9][0-9]*\).*/\1/p' | head -n 1)"
					[ -n "$cur_sbp_rl" ] && [ "$cur_sbp_rl" != "$SBP" ] && at "AT+EDSBP=$SBP" 10 >/dev/null || true
				fi
				ifdown "$CELL_IFACE" >/dev/null 2>&1 || true
				ql_datacall --data_call_deact 1 >/dev/null 2>&1 || true
				at "AT+COPS=2" 15 >/dev/null
				at "AT+CFUN=0" 20 >/dev/null
				CFUN_OK=0
				for _cf in 1 2 3 4 5 6; do
					if at "AT+CFUN?" 5 | grep -Eq '^\+CFUN: *0([^0-9]|$)'; then
						CFUN_OK=1
						break
					fi
					[ "$_cf" = "3" ] && at "AT+CFUN=0" 15 >/dev/null
					sleep 1
				done
				rm -rf "$RUN_DIR/native"
				killall -9 mipc_wan_cli 2>/dev/null || true
				APPLY_RC=0
				"$N41_BIN" apply-rf-off "$PROFILE" "$RUN_DIR/native" >>/tmp/n41_runner_last.log 2>&1 || APPLY_RC=$?
				[ "$APPLY_RC" = "0" ] && { log "apply-rf-off succeeded after clean MD1 reload"; break; }
				break
			else
				break
			fi
		done

		if [ "$APPLY_RC" != "0" ]; then
			APPLY_FALLBACK=1
			rm -f "$STATE_ROOT/current"
			FAIL_CODE="$(hexdump -e '1/4 "%d"' "$RUN_DIR/native/failure_code.bin" 2>/dev/null || true)"
			log "ERROR: n41_native_runner fallback (rc=$APPLY_RC fail_code=${FAIL_CODE:-unknown}); restoring stock radio without retry loop"
			printf 'boot=%s state=apply_fail arch=CA232_FULLBAND apply_rc=%s fail_code=%s carrier=%s ts=%s\n' \
				"$BOOT_ID" "$APPLY_RC" "${FAIL_CODE:-unknown}" "$CARRIER" "$(date '+%Y-%m-%d_%H:%M:%S')" > "$STATUS_FILE"
			at "AT+EMETACFG=0" 8 >/dev/null || true
			at "AT+CFUN=1" 20 >/dev/null || true
			[ "$SIM_PRESENT" = "1" ] && wait_sim 25 || true
		else
			at "AT+CFUN=1" 20 >/dev/null
			[ "$SIM_PRESENT" = "1" ] && wait_sim 25 || true
			at "AT+COPS=2" 15 >/dev/null
			at 'AT+ECASW=1' 5 >/dev/null
			at 'AT+ECAINFO=1' 5 >/dev/null
			if ! at "AT+EPBSEH=\"00000002\",\"00000080\",\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\"" 10 | grep -q "OK"; then
				at "AT+EPBSEH=\"00000002\",\"00000080\",\"$TARGET_LTE_EPBSEH\",\"$TARGET_NR_EPBSEH\"" 10 >/dev/null || true
			fi
			at "AT+ERAT=3,0" 8 >/dev/null
			"$N41_BIN" refresh-ca "$RUN_DIR/native" >>/tmp/n41_runner_last.log 2>&1 || log "refresh-ca warning"
			at "AT+ERAT=$SAVED_ERAT" 8 >/dev/null
			at "AT+ESBP=1,1533,1,1" 8 >/dev/null
			VERIFY_RC=0
			"$N41_BIN" verify-normal "$RUN_DIR/native" >>/tmp/n41_runner_last.log 2>&1 || VERIFY_RC=$?
			"$N41_BIN" release-lifetime "$RUN_DIR/native" >>/tmp/n41_runner_last.log 2>&1 || true
			MD_PROF="$(tr -d '\000\r\n ' <"$RUN_DIR/native/md_profile" 2>/dev/null || echo "auto")"
			printf 'boot=%s state=applied arch=CA232_FULLBAND ver=2.6.11 profile=%s verify_rc=%s carrier=%s ts=%s\n' \
				"$BOOT_ID" "$MD_PROF" "$VERIFY_RC" "$CARRIER" "$(date '+%Y-%m-%d_%H:%M:%S')" > "$STATUS_FILE"
			log "Successfully injected FullBand + PA100 + CA-232 + SRS 2T4R/1T4R + MML1 into MD800 ($MD_PROF, verify_rc=$VERIFY_RC)"
		fi
	fi
fi

# Re-register and bring up modem5g if needed
if [ "$SIM_PRESENT" = "1" ]; then
	[ -n "$APN" ] && mipc_wan_cli --apn_ia_set "$APN" >/dev/null 2>&1 || true
	if [ "$NEED_REREG" = "1" ]; then
		at "AT+COPS=0" 15 >/dev/null
		for _r in $(seq 1 15); do
			if at "AT+C5GREG?" 4 | grep -Eq '^\+C5GREG: *[0-9]+, *(1|5)(,|$)' || \
			   at "AT+CEREG?" 4 | grep -Eq '^\+CEREG: *[0-9]+, *(1|5)(,|$)'; then
				break
			fi
			sleep 2
		done
	fi
fi

mkdir -p "$STATE_ROOT/$BOOT_ID"
if [ "$APPLY_FALLBACK" = "1" ]; then
	printf 'fallback\n' > "$STATE_ROOT/$BOOT_ID/completed"
else
	printf 'ok\n' > "$STATE_ROOT/$BOOT_ID/completed"
fi
for _old_d in "$STATE_ROOT"/*; do
	[ -d "$_old_d" ] || continue
	[ -L "$_old_d" ] && continue
	case "${_old_d##*/}" in
		"$BOOT_ID"*|lost+found) continue ;;
	esac
	rm -rf "$_old_d" 2>/dev/null || true
done
cleanup_locks
[ "$NEED_REREG" = "1" ] && ifup "$CELL_IFACE" >/dev/null 2>&1 || true
exit 0
