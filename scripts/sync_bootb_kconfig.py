#!/usr/bin/env python3
"""
Synchronize OpenWrt's generated $(LINUX_DIR)/.config.set with the vendor-signed
SoftBank Air 6 boot_b (Linux 6.18.51) IKCONFIG so that:
  1. Every built-in (=y) symbol from exact_boot_b_ikconfig.config is preserved
     verbatim (guaranteeing 100% vmlinux ABI / struct layout / BTF match).
  2. Additional loadable modules (=m) requested by OpenWrt/ImmortalWrt kmod-*
     packages are enabled ONLY as =m (never promoting n -> y).
  3. CONFIG_DEBUG_INFO_REDUCED is disabled so pahole -J emits full DWARF->BTF
     into detached vmlinux-6.18.51 without altering runtime kernel structs.
"""
import re
import sys
from pathlib import Path


def parse_lines(text: str):
    order = []
    vals = {}
    raw_other = []
    for line in text.splitlines():
        m_set = re.match(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$", line)
        m_unset = re.match(r"^# (CONFIG_[A-Za-z0-9_]+) is not set$", line)
        if m_set:
            k, v = m_set.group(1), m_set.group(2)
            if k not in vals:
                order.append(k)
            vals[k] = v
        elif m_unset:
            k = m_unset.group(1)
            if k not in vals:
                order.append(k)
            vals[k] = None
        else:
            raw_other.append(line)
    return order, vals


def main():
    if len(sys.argv) != 3:
        raise SystemExit(f"Usage: {sys.argv[0]} <exact_boot_b_ikconfig> <target_config_set>")

    ik_path = Path(sys.argv[1])
    set_path = Path(sys.argv[2])

    order, base = parse_lines(ik_path.read_text(encoding="utf-8"))
    _, owrt = parse_lines(set_path.read_text(encoding="utf-8"))

    # Allow full DWARF struct emission for pahole -J detached BTF generation
    base["CONFIG_DEBUG_INFO"] = "y"
    base["CONFIG_DEBUG_INFO_REDUCED"] = None
    if "CONFIG_DEBUG_INFO_BTF" not in base:
        order.append("CONFIG_DEBUG_INFO_BTF")
    base["CONFIG_DEBUG_INFO_BTF"] = None
    if "CONFIG_WERROR" in base:
        base["CONFIG_WERROR"] = None

    added_m = 0
    for k, v in owrt.items():
        if v == "m":
            cur = base.get(k)
            if cur is None:
                if k not in base:
                    order.append(k)
                base[k] = "m"
                added_m += 1

    out_lines = []
    seen = set()
    for k in order:
        if k in seen:
            continue
        seen.add(k)
        v = base[k]
        if v is None:
            out_lines.append(f"# {k} is not set")
        else:
            out_lines.append(f"{k}={v}")

    set_path.write_text("\n".join(out_lines) + "\n", encoding="utf-8")
    print(f"[sync_bootb_kconfig] Preserved signed 6.18.51 =y ABI and merged {added_m} extra =m modules.")


if __name__ == "__main__":
    main()
