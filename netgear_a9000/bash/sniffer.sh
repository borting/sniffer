#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<EOF
Usage:
  sudo $0 start [band] [channel] [bw]
  sudo $0 set   [band] [channel] [bw]
  sudo $0 stop

Arguments:
  band    : 0 = 2.4GHz (default), 1 = 5GHz, 2 = 6GHz
  channel : Primary channel (default: 2G=1, 5G=36, 6G=1)
  bw      : 0 = 20MHz (default), 1 = 40MHz, 2 = 80MHz, 3 = 160MHz, 4 = 320MHz

Examples:
  sudo $0 start               # 2.4GHz, Ch 1, 20MHz
  sudo $0 start 1 36 2        # 5GHz, Ch 36, 80MHz
  sudo $0 set 2 37 3          # 切換至 6GHz, Ch 37, 160MHz
  sudo $0 stop                # 退出 monitor mode 並交回 NetworkManager
EOF
    exit 1
}

[[ $# -lt 1 ]] && usage

if [[ $EUID -ne 0 ]]; then
    echo "Error: Please run as root (sudo)." >&2
    exit 1
fi

ACTION="$1"

# 自動尋找 Netgear A9000 (mt7925u 驅動) 對應的介面名稱
detect_iface() {
    local dev drv
    for dev in /sys/class/net/*; do
        [[ -e "$dev/device/driver" ]] || continue
        drv=$(basename "$(readlink -f "$dev/device/driver")")
        if [[ "$drv" == "mt7925u" ]]; then
            basename "$dev"
            return 0
        fi
    done
    return 1
}

IFACE=$(detect_iface || true)
if [[ -z "$IFACE" ]]; then
    echo "Error: 找不到 Netgear A9000 (mt7925u) 網卡介面，請確認裝置已插入。" >&2
    exit 1
fi
echo "[*] Detected Netgear A9000 interface: $IFACE"

# 處理 stop
if [[ "$ACTION" == "stop" ]]; then
    echo "[*] Stopping monitor mode on $IFACE..."
    ip link set "$IFACE" down
    iw dev "$IFACE" set type managed
    ip link set "$IFACE" up
    if command -v nmcli &>/dev/null; then
        echo "[*] Restoring $IFACE to NetworkManager (managed)..."
        nmcli device set "$IFACE" managed yes || true
    fi
    iw dev "$IFACE" info
    exit 0
fi

if [[ "$ACTION" != "start" && "$ACTION" != "set" ]]; then
    echo "Error: Unknown action '$ACTION'. Use start, set, or stop." >&2
    usage
fi

# 解析 band / channel / bw 參數與預設值
BAND="${2:-0}"
case "$BAND" in
    0) DEFAULT_CH=1  ;;
    1) DEFAULT_CH=36 ;;
    2) DEFAULT_CH=1  ;;
    *) echo "Error: Invalid band '$BAND' (use 0:2G, 1:5G, 2:6G)." >&2; exit 1 ;;
esac

CH="${3:-$DEFAULT_CH}"
BW_CODE="${4:-0}"

case "$BW_CODE" in
    0) BW=20  ;;
    1) BW=40  ;;
    2) BW=80  ;;
    3) BW=160 ;;
    4) BW=320 ;;
    *) echo "Error: Invalid bandwidth code '$BW_CODE' (use 0..4)." >&2; exit 1 ;;
esac

# 根據 band + primary channel + bw 計算 control freq 與 center_freq1
calc_freq_and_cf1() {
    local band="$1" ch="$2" bw="$3"
    local freq cf1="" center_ch

    if [[ "$band" -eq 0 ]]; then
        # 2.4 GHz
        if [[ "$ch" -ge 1 && "$ch" -le 13 ]]; then
            freq=$((2407 + ch * 5))
        elif [[ "$ch" -eq 14 ]]; then
            freq=2484
        else
            echo "Error: Invalid 2.4GHz channel $ch." >&2; exit 1
        fi

        if [[ "$bw" -eq 20 ]]; then
            cf1=""
        elif [[ "$bw" -eq 40 ]]; then
            if [[ "$ch" -le 7 ]]; then
                cf1=$((freq + 10))
            else
                cf1=$((freq - 10))
            fi
        else
            echo "Error: 2.4GHz does not support ${bw}MHz." >&2; exit 1
        fi

    elif [[ "$band" -eq 1 ]]; then
        # 5 GHz
        freq=$((5000 + ch * 5))
        case "$bw" in
            20) cf1="" ;;
            40)
                case "$ch" in
                    36|40)   center_ch=38  ;; 44|48)   center_ch=46  ;;
                    52|56)   center_ch=54  ;; 60|64)   center_ch=62  ;;
                    100|104) center_ch=102 ;; 108|112) center_ch=110 ;;
                    116|120) center_ch=118 ;; 124|128) center_ch=126 ;;
                    132|136) center_ch=134 ;; 140|144) center_ch=142 ;;
                    149|153) center_ch=151 ;; 157|161) center_ch=159 ;;
                    165|169) center_ch=167 ;; 173|177) center_ch=175 ;;
                    *) echo "Error: Channel $ch does not support 40MHz in 5GHz." >&2; exit 1 ;;
                esac
                cf1=$((5000 + center_ch * 5))
                ;;
            80)
                case "$ch" in
                    36|40|44|48)     center_ch=42  ;;
                    52|56|60|64)     center_ch=58  ;;
                    100|104|108|112) center_ch=106 ;;
                    116|120|124|128) center_ch=122 ;;
                    132|136|140|144) center_ch=138 ;;
                    149|153|157|161) center_ch=155 ;;
                    165|169|173|177) center_ch=171 ;;
                    *) echo "Error: Channel $ch does not support 80MHz in 5GHz." >&2; exit 1 ;;
                esac
                cf1=$((5000 + center_ch * 5))
                ;;
            160)
                case "$ch" in
                    36|40|44|48|52|56|60|64)         center_ch=50  ;;
                    100|104|108|112|116|120|124|128) center_ch=114 ;;
                    149|153|157|161|165|169|173|177) center_ch=163 ;;
                    *) echo "Error: Channel $ch does not support 160MHz in 5GHz." >&2; exit 1 ;;
                esac
                cf1=$((5000 + center_ch * 5))
                ;;
            320)
                echo "Error: 5GHz does not support 320MHz." >&2; exit 1
                ;;
        esac

    elif [[ "$band" -eq 2 ]]; then
        # 6 GHz
        if [[ "$ch" -eq 2 ]]; then
            freq=5935
        elif [[ "$ch" -ge 1 && "$ch" -le 233 ]]; then
            freq=$((5950 + ch * 5))
        else
            echo "Error: Invalid 6GHz channel $ch." >&2; exit 1
        fi

        case "$bw" in
            20)  cf1="" ;;
            40)  center_ch=$(( ((ch - 1) / 8)  * 8  + 3  )); cf1=$((5950 + center_ch * 5)) ;;
            80)  center_ch=$(( ((ch - 1) / 16) * 16 + 7  )); cf1=$((5950 + center_ch * 5)) ;;
            160) center_ch=$(( ((ch - 1) / 32) * 32 + 15 )); cf1=$((5950 + center_ch * 5)) ;;
            320)
                if [[ "$ch" -le 189 ]]; then
                    center_ch=$(( ((ch - 1) / 64) * 64 + 31 ))
                else
                    center_ch=191
                fi
                cf1=$((5950 + center_ch * 5))
                ;;
        esac
    fi

    echo "$freq $cf1"
}

# start 流程：設定國碼 -> 解除 rfkill & NM 管理 -> 切換 monitor mode
if [[ "$ACTION" == "start" ]]; then
    echo "[*] Setting regulatory domain to US..."
    iw reg set US

    command -v rfkill &>/dev/null && rfkill unblock wifi || true

    if command -v nmcli &>/dev/null; then
        echo "[*] Setting $IFACE as unmanaged in NetworkManager..."
        nmcli device set "$IFACE" managed no || true
    fi

    echo "[*] Switching $IFACE to monitor mode..."
    ip link set "$IFACE" down
    iw dev "$IFACE" set type monitor
    ip link set "$IFACE" up
elif [[ "$ACTION" == "set" ]]; then
    if ! iw dev "$IFACE" info | grep -q "type monitor"; then
        echo "Error: $IFACE 目前不是 monitor mode，請先執行 'sudo $0 start'。" >&2
        exit 1
    fi
fi

# 切換頻道與頻寬
read -r FREQ CF1 <<< "$(calc_freq_and_cf1 "$BAND" "$CH" "$BW")"

echo "[*] Tuning $IFACE -> Band=$BAND, Primary Ch=$CH (${FREQ} MHz), BW=${BW}MHz${CF1:+, Center=${CF1} MHz}..."
if [[ -n "$CF1" ]]; then
    iw dev "$IFACE" set freq "$FREQ" "$BW" "$CF1"
else
    iw dev "$IFACE" set freq "$FREQ" "$BW"
fi

echo "[+] Done. Current interface state:"
iw dev "$IFACE" info
