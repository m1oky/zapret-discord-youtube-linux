#!/usr/bin/env bash
set -euo pipefail

TCP_PORTS="${1:-}"
UDP_PORTS="${2:-}"
YOUTUBE_WS="${3:-0}"
QNUM="${4:-200}"
FWMARK="${5:-0x40000000}"

# Очищаем предыдущие правила
"$(dirname "${BASH_SOURCE[0]}")/fw_clear.sh"

apply_nft() {
    local rules=""
    rules+="table inet zapret {\n"
    rules+="    chain postrouting {\n"
    rules+="        type filter hook postrouting priority mangle; policy accept;\n"
    rules+="        meta mark and ${FWMARK} != 0 return\n"
    rules+="        oifname \"lo\" return\n"

    if [[ "$YOUTUBE_WS" == "1" ]]; then
        rules+="        tcp dport 443 queue num ${QNUM} bypass\n"
    fi
    if [[ -n "$TCP_PORTS" ]]; then
        rules+="        tcp dport { ${TCP_PORTS} } ct original packets 1-20 queue num ${QNUM} bypass\n"
    fi
    if [[ -n "$UDP_PORTS" ]]; then
        rules+="        udp dport { ${UDP_PORTS} } ct original packets 1-20 queue num ${QNUM} bypass\n"
    fi
    rules+="    }\n"

    if [[ "$YOUTUBE_WS" == "1" ]]; then
        rules+="    chain prerouting {\n"
        rules+="        type filter hook prerouting priority mangle; policy accept;\n"
        rules+="        iifname \"lo\" return\n"
        rules+="        tcp sport 443 tcp flags & (syn | ack) == (syn | ack) queue num ${QNUM} bypass\n"
        rules+="    }\n"
    fi

    rules+="}\n"
    printf "%b" "$rules" | nft -f -
}

apply_iptables_proto() {
    local bin="$1"
    local proto="$2"
    local ports_csv="$3"
    [[ -z "$ports_csv" ]] && return 0

    # Преобразуем "80, 443, 1024-65535" -> "80,443,1024:65535" и бьём по чанкам <= 6 элементов
    local clean="${ports_csv// /}"
    clean="${clean//-/:}"
    IFS=',' read -r -a arr <<< "$clean"
    local chunk=""
    local count=0
    for item in "${arr[@]}"; do
        [[ -z "$item" ]] && continue
        if [[ -z "$chunk" ]]; then chunk="$item"; else chunk="${chunk},${item}"; fi
        count=$((count + 1))
        if [[ $count -ge 6 ]]; then
            "$bin" -t mangle -A ZAPRET_OUT -p "$proto" -m multiport --dports "$chunk" \
                -m connbytes --connbytes 1:20 --connbytes-mode packets --connbytes-dir original \
                -j NFQUEUE --queue-num "$QNUM" --queue-bypass
            chunk=""
            count=0
        fi
    done
    if [[ -n "$chunk" ]]; then
        "$bin" -t mangle -A ZAPRET_OUT -p "$proto" -m multiport --dports "$chunk" \
            -m connbytes --connbytes 1:20 --connbytes-mode packets --connbytes-dir original \
            -j NFQUEUE --queue-num "$QNUM" --queue-bypass
    fi
}

apply_iptables() {
    for bin in iptables ip6tables; do
        command -v "$bin" >/dev/null 2>&1 || continue
        "$bin" -t mangle -N ZAPRET_OUT 2>/dev/null || "$bin" -t mangle -F ZAPRET_OUT
        "$bin" -t mangle -A ZAPRET_OUT -m mark --mark "${FWMARK}/${FWMARK}" -j RETURN
        "$bin" -t mangle -A ZAPRET_OUT -o lo -j RETURN
        if [[ "$YOUTUBE_WS" == "1" ]]; then
            "$bin" -t mangle -A ZAPRET_OUT -p tcp --dport 443 -j NFQUEUE --queue-num "$QNUM" --queue-bypass
        fi
        apply_iptables_proto "$bin" tcp "$TCP_PORTS"
        apply_iptables_proto "$bin" udp "$UDP_PORTS"
        "$bin" -t mangle -C POSTROUTING -j ZAPRET_OUT 2>/dev/null || "$bin" -t mangle -I POSTROUTING 1 -j ZAPRET_OUT

        if [[ "$YOUTUBE_WS" == "1" ]]; then
            "$bin" -t mangle -N ZAPRET_IN 2>/dev/null || "$bin" -t mangle -F ZAPRET_IN
            "$bin" -t mangle -A ZAPRET_IN -i lo -j RETURN
            "$bin" -t mangle -A ZAPRET_IN -p tcp --sport 443 --tcp-flags SYN,ACK SYN,ACK -j NFQUEUE --queue-num "$QNUM" --queue-bypass
            "$bin" -t mangle -C PREROUTING -j ZAPRET_IN 2>/dev/null || "$bin" -t mangle -I PREROUTING 1 -j ZAPRET_IN
        fi
    done
}

if command -v nft >/dev/null 2>&1 && apply_nft 2>/dev/null; then
    exit 0
fi

if command -v iptables >/dev/null 2>&1; then
    apply_iptables
    exit 0
fi

echo "[ERROR] Neither nftables nor iptables is available." >&2
exit 1
