#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CORE_DIR="$ROOT_DIR/core"
SKIP_DEPS=0

for arg in "$@"; do
    [[ "$arg" == "--skip-deps" ]] && SKIP_DEPS=1
done

if [[ $SKIP_DEPS -eq 0 ]]; then
    bash "$CORE_DIR/scripts/deps.sh" || true
fi

echo ""
echo "==> Сборка ядра nfqws2 из встроенных исходников core/nfq2..."
LUA_MAKE_ARGS=()
if pkg-config --exists luajit 2>/dev/null || [[ -f /usr/include/luajit-2.1/lua.h ]] || [[ -f /usr/include/luajit-2.0/lua.h ]]; then
    LUA_MAKE_ARGS+=(LUA_JIT=1)
else
    LUA_MAKE_ARGS+=(LUA_JIT=0)
    for ver in 5.4 5.3 5.2 5.1; do
        if pkg-config --exists "lua${ver}" 2>/dev/null || pkg-config --exists "lua-${ver}" 2>/dev/null || [[ -d "/usr/include/lua${ver}" ]]; then
            LUA_MAKE_ARGS+=("LUA_VER=${ver}")
            break
        fi
    done
fi

make -C "$CORE_DIR/nfq2" clean >/dev/null 2>&1 || true
make -C "$CORE_DIR/nfq2" -j"$(nproc)" "${LUA_MAKE_ARGS[@]}"
cp -f "$CORE_DIR/nfq2/nfqws2" "$CORE_DIR/bin/nfqws2"
chmod +x "$CORE_DIR/bin/nfqws2"

echo "==> Сборка C++20 менеджера (core/bin/zapret-manager) со всеми 24 встроенными стратегиями..."
g++ -std=c++20 -O2 -Wall -Wextra -pthread "$CORE_DIR/src/main.cpp" -o "$CORE_DIR/bin/zapret-manager"
chmod +x "$CORE_DIR/bin/zapret-manager" "$ROOT_DIR/service.sh" "$CORE_DIR"/scripts/*.sh "$ROOT_DIR"/general*.sh

echo ""
echo "[OK] Ядро собрано и готово к работе!"
echo "  Менеджер (аналог service.bat):  ./service.sh"
echo "  Разовый запуск стратегии:       ./general.sh  или  ./\"general (ALT).sh\""
