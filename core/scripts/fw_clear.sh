#!/usr/bin/env bash
set -u

if command -v nft >/dev/null 2>&1; then
    nft delete table inet zapret 2>/dev/null || true
fi

for bin in iptables ip6tables; do
    if command -v "$bin" >/dev/null 2>&1; then
        "$bin" -t mangle -D POSTROUTING -j ZAPRET_OUT 2>/dev/null || true
        "$bin" -t mangle -F ZAPRET_OUT 2>/dev/null || true
        "$bin" -t mangle -X ZAPRET_OUT 2>/dev/null || true
        "$bin" -t mangle -D PREROUTING -j ZAPRET_IN 2>/dev/null || true
        "$bin" -t mangle -F ZAPRET_IN 2>/dev/null || true
        "$bin" -t mangle -X ZAPRET_IN 2>/dev/null || true
    fi
done
