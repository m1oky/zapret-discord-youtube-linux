#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CORE_DIR="$ROOT_DIR/core"

# Автоматическая установка зависимостей и сборка ядра при первом запуске
if [[ ! -x "$CORE_DIR/bin/zapret-manager" ]] || [[ ! -x "$CORE_DIR/bin/nfqws2" ]]; then
    echo "[INFO] Первый запуск: установка зависимостей и сборка ядра..."
    bash "$ROOT_DIR/install.sh"
fi

if [[ $EUID -ne 0 ]]; then
    echo "Requesting admin rights..."
    if command -v sudo >/dev/null 2>&1; then
        exec sudo -E bash "$0" "$@"
    elif command -v doas >/dev/null 2>&1; then
        exec doas bash "$0" "$@"
    else
        echo "[ERROR] Требуются права root (sudo/doas)."
        exit 1
    fi
fi

exec "$CORE_DIR/bin/zapret-manager" --root "$ROOT_DIR" "$@"
