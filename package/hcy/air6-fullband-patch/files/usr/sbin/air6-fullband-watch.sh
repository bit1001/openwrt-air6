#!/bin/sh
# ==============================================================================
# Runtime Self-Healing & Anti-Lockout Watchdog (START=99):
#   1. SIM hot-swap / CIMI change -> re-runs air6-fullband-start.sh (APN & 460 n77 mask)
#   2. 20s Cell/PCI lock unreachable failsafe -> AT+EMMCHLCK=0
#   3. 90s DPMAIF downlink RX zero-growth stall -> flushes PPE HNAT & resets MD1 (AT+CFUN=1,1) + re-injects CCB
#   4. Periodic MD800 RAM table verification across unexpected modem resets
# ==============================================================================
set -u

N41_BIN="/usr/lib/air6-fullband/n41_native_runner"
STATE_ROOT="/tmp/air6-nr-state"
PERSIST_DIR="/etc/air6-fullband"
CONTROL_ACTIVE="/tmp/air6-modem-control.active"

log() { logger -t air6-fullband-watch "$*"; }

at_quick() {
	local out
	if [ -x /usr/bin/timeout ]; then
		out="$(/usr/bin/timeout "${2:-6}" /usr/bin/modem5g-at "$1" 2>/dev/null || \
		       /usr/bin/timeout "${2:-6}" /usr/bin/air6-modem-at "$1" 2>/dev/null || true)"
	else
		out="$(/usr/bin/modem5g-at "$1" 2>/dev/null || \
		       /usr/bin/air6-modem-at "$1" 2>/dev/null || true)"
	fi
	printf '%s\n' "$out" | tr -d '\r'
}

ccmni_sum() {
	local field="$1" sum=0 v f
	for f in /sys/class/net/ccmni*/statistics/"$field"; do
		[ -r "$f" ] || continue
		read -r v < "$f" 2>/dev/null || v=0
		sum=$((sum + ${v:-0}))
	done
	echo "$sum"
}

modem5g_is_up() {
	ubus call network.interface.modem5g status 2>/dev/null | grep -q '"up": *true'
}

modem5g_l3_dev() {
	local js dev
	js="$(ubus call network.interface.modem5g status 2>/dev/null || true)"
	dev="$(printf '%s\n' "$js" | sed -n 's/.*"l3_device"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
	[ -n "$dev" ] || dev="$(printf '%s\n' "$js" | sed -n 's/.*"device"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
	printf '%s' "$dev"
}

active_ping_ok() {
	local h
	for h in 223.5.5.5 119.29.29.29 1.1.1.1; do
		ping -c 1 -W 2 "$h" >/dev/null 2>&1 && return 0
	done
	return 1
}

is_registered() {
	local r5 r4
	if [ -s /tmp/air6-modem-status.state ] && grep -qx 'REGISTERED=YES' /tmp/air6-modem-status.state 2>/dev/null; then
		return 0
	fi
	r5="$(at_quick 'AT+C5GREG?' 5)"
	printf '%s\n' "$r5" | grep -Eq '\+C5GREG: *[0-9]+, *(1|5)(,|$)' && return 0
	r4="$(at_quick 'AT+CEREG?' 5)"
	printf '%s\n' "$r4" | grep -Eq '\+CEREG: *[0-9]+, *(1|5)(,|$)' && return 0
	return 1
}

sleep 45

TICK=0
LOCK_FAIL_SEC=0
VFAIL=0
RX_STALL_COUNT=0
PREV_RX="$(ccmni_sum rx_packets)"
PREV_TX="$(ccmni_sum tx_packets)"

while :; do
	sleep 10
	TICK=$((TICK + 1))

	if [ -e "$CONTROL_ACTIVE" ] || [ -d /tmp/air6-nr-worker.lock ] || [ -d /tmp/air6-ui-band.lock ]; then
		LOCK_FAIL_SEC=0
		RX_STALL_COUNT=0
		PREV_RX="$(ccmni_sum rx_packets)"
		PREV_TX="$(ccmni_sum tx_packets)"
		continue
	fi

	# 1. 20-second Cell/PCI lock anti-lockout failsafe
	LOCK_TIMEOUT="$(uci -q get air6_fullband.main.cell_lock_timeout || echo 20)"
	CHLCK="$(at_quick 'AT+EMMCHLCK?' 4)"
	if printf '%s\n' "$CHLCK" | grep -q '+EMMCHLCK: *1'; then
		if is_registered; then
			LOCK_FAIL_SEC=0
		else
			LOCK_FAIL_SEC=$((LOCK_FAIL_SEC + 10))
			log "Modem unregistered under active PCI/ARFCN lock (${LOCK_FAIL_SEC}/${LOCK_TIMEOUT}s)"
			if [ "$LOCK_FAIL_SEC" -ge "$LOCK_TIMEOUT" ]; then
				log "PCI/ARFCN lock timeout reached -> clearing EMMCHLCK=0 to restore registration!"
				at_quick 'AT+EMMCHLCK=0' 6 >/dev/null
				at_quick 'AT+COPS=0' 10 >/dev/null
				rm -f /tmp/air6-auto-pcc.json 2>/dev/null || true
				LOCK_FAIL_SEC=0
			fi
		fi
	else
		LOCK_FAIL_SEC=0
	fi

	# 1b. Multi-band Smart Auto-PCC capacity evaluation every 20s
	if [ $((TICK % 2)) -eq 0 ] && [ -x /usr/sbin/air6-auto-pcc ]; then
		/usr/sbin/air6-auto-pcc step >/dev/null 2>&1 || true
	fi

	# 2. Hot-swap SIM CIMI change detection every 30s
	if [ $((TICK % 3)) -eq 0 ]; then
		IMSI="$(at_quick 'AT+CIMI' 5 | tr -d '\r' | grep -E '^[0-9]{14,15}$' | head -n 1 || true)"
		LAST_IMSI="$(cat "$PERSIST_DIR/last_imsi" 2>/dev/null || true)"
		if [ -n "$IMSI" ] && [ "$IMSI" != "$LAST_IMSI" ]; then
			log "Hot-swapped / newly ready SIM detected ($IMSI) -> re-running FullBand + APN provisioning"
			now_up="$(cut -d. -f1 /proc/uptime)"
			AIR6_RUN_SUFFIX="-sim$now_up" /bin/sh /usr/sbin/air6-fullband-start.sh >/dev/null 2>&1 || true
			PREV_RX="$(ccmni_sum rx_packets)"
			RX_STALL_COUNT=0
			continue
		fi
	fi

	# 3. 90-second DPMAIF downlink RX zero-growth self-healing (checked every 30s x 3 = 90s)
	if [ $((TICK % 3)) -eq 0 ] && [ "$(uci -q get air6_fullband.main.dpmaif_self_heal || echo 1)" = "1" ]; then
		if modem5g_is_up; then
			CUR_RX="$(ccmni_sum rx_packets)"
			CUR_TX="$(ccmni_sum tx_packets)"
			DX_RX=$((CUR_RX - PREV_RX))
			DX_TX=$((CUR_TX - PREV_TX))
			PREV_RX="$CUR_RX"
			PREV_TX="$CUR_TX"
			if [ "$DX_TX" -ge 8 ] && [ "$DX_RX" -le 0 ] && ! active_ping_ok; then
				RX_STALL_COUNT=$((RX_STALL_COUNT + 1))
				if [ "$RX_STALL_COUNT" -ge 3 ]; then
					log "DPMAIF downlink RX zero growth for 90s with failed ping -> flushing PPE HNAT & resetting MD1 (AT+CFUN=1,1)"
					[ -e /proc/hnat/hnat_entry ] && echo '1 0' > /proc/hnat/hnat_entry 2>/dev/null || true
					ifdown modem5g >/dev/null 2>&1 || true
					mipc_wan_cli --at_cmd 'AT+CFUN=1,1' >/dev/null 2>&1 &
					cf_pid=$!
					sleep 6
					kill -9 "$cf_pid" 2>/dev/null || true
					killall -9 mipc_wan_cli 2>/dev/null || true
					w_md=0
					while [ "$w_md" -lt 25 ]; do
						sleep 1
						w_md=$((w_md + 1))
						[ "$w_md" -ge 6 ] && grep -q "md1:4" /sys/kernel/ccci/boot 2>/dev/null && break
					done
					sleep 3
					now_up="$(cut -d. -f1 /proc/uptime)"
					AIR6_RUN_SUFFIX="-dpmaif$now_up" /bin/sh /usr/sbin/air6-fullband-start.sh >/dev/null 2>&1 || true
					PREV_RX="$(ccmni_sum rx_packets)"
					RX_STALL_COUNT=0
				fi
			else
				RX_STALL_COUNT=0
			fi
		else
			PREV_RX="$(ccmni_sum rx_packets)"
			RX_STALL_COUNT=0
		fi
	fi

	# 4. Verify MD800 RAM tables every 5 minutes in case MD800 self-reset
	if [ $((TICK % 30)) -eq 0 ] && [ -L "$STATE_ROOT/current" ]; then
		if "$N41_BIN" verify-normal "$STATE_ROOT/current" >/dev/null 2>&1; then
			VFAIL=0
		else
			VFAIL=$((VFAIL + 1))
			if [ "$VFAIL" -ge 2 ]; then
				log "MD800 RAM FullBand tables lost after modem reset -> re-applying automatically"
				VFAIL=0
				now_up="$(cut -d. -f1 /proc/uptime)"
				AIR6_RUN_SUFFIX="-recover$now_up" /bin/sh /usr/sbin/air6-fullband-start.sh >/dev/null 2>&1 || true
			fi
		fi
	fi
done
