#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CORE_DIR="$ROOT_DIR/core"
STRATEGY_NAME="${1:-}"
MODE="${2:-foreground}"

if [[ -z "$STRATEGY_NAME" ]]; then
    echo "Usage: $0 <strategy-name> [foreground|service]"
    exit 1
fi

# Если бинарники ядра ещё не собраны — автоматически ставим зависимости и собираем
if [[ ! -x "$CORE_DIR/bin/zapret-manager" ]] || [[ ! -x "$CORE_DIR/bin/nfqws2" ]]; then
    echo "[INFO] Первый запуск: автоматическая установка зависимостей и сборка ядра..."
    bash "$ROOT_DIR/install.sh"
fi

if [[ $EUID -ne 0 ]]; then
    if command -v sudo >/dev/null 2>&1; then
        exec sudo -E bash "$0" "$@"
    elif command -v doas >/dev/null 2>&1; then
        exec doas bash "$0" "$@"
    else
        echo "[ERROR] Требуются права root (sudo/doas)."
        exit 1
    fi
fi

"$CORE_DIR/bin/zapret-manager" --root "$ROOT_DIR" --init-env >/dev/null
sysctl -w net.ipv4.tcp_timestamps=1 >/dev/null 2>&1 || true

if [[ "$MODE" == "foreground" ]] && command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet zapret.service 2>/dev/null; then
    echo "\"zapret\" is ALREADY RUNNING as service, use \"service.sh\" and choose \"Remove Services\" first if you want to run standalone script."
    read -rp "Press Enter to exit..."
    exit 1
fi

eval "$("$CORE_DIR/bin/zapret-manager" --root "$ROOT_DIR" --emit-env "$STRATEGY_NAME")"

cleanup() {
    "$CORE_DIR/scripts/fw_clear.sh"
    if [[ -n "${NFQWS_PID:-}" ]] && kill -0 "$NFQWS_PID" 2>/dev/null; then
        kill "$NFQWS_PID" 2>/dev/null || true
        wait "$NFQWS_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

"$CORE_DIR/scripts/fw_apply.sh" "$ZAPRET_NFT_TCP" "$ZAPRET_NFT_UDP" "$ZAPRET_YT_WS" 200 0x40000000

cd "$CORE_DIR/bin"
export EXEDIR="$CORE_DIR/bin"

if [[ "$MODE" != "service" ]]; then
    printf '\033]0;zapret: %s\007' "$STRATEGY_NAME"
    echo "Starting zapret: $STRATEGY_NAME"
    echo "Press Ctrl+C to stop and restore firewall rules..."
fi

"$CORE_DIR/bin/nfqws2" "${ZAPRET_ARGS[@]}" &
NFQWS_PID=$!
wait "$NFQWS_PID"
