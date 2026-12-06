#!/usr/bin/env bash
set -euo pipefail

# Универсальный автоустановщик зависимостей для любых дистрибутивов Linux и оболочек.
# Если пакет не найден по стандартному имени — автоматически ищет его через пакетный менеджер.

if [[ $EUID -ne 0 ]]; then
    if command -v sudo >/dev/null 2>&1; then
        exec sudo -E bash "$0" "$@"
    elif command -v doas >/dev/null 2>&1; then
        exec doas bash "$0" "$@"
    else
        echo "[ERROR] Требуются права root для установки системных пакетов."
        exit 1
    fi
fi

PKG_MGR=""
DISTRO_ID="unknown"
DISTRO_LIKE=""
DB_UPDATED=0

if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    source /etc/os-release || true
    DISTRO_ID="${ID:-unknown}"
    DISTRO_LIKE="${ID_LIKE:-}"
fi

detect_pkg_mgr() {
    if command -v pacman >/dev/null 2>&1; then
        PKG_MGR="pacman"
    elif command -v apt-get >/dev/null 2>&1; then
        if [[ "$DISTRO_ID" == "altlinux" ]] || command -v rpm >/dev/null 2>&1 && ! command -v dpkg >/dev/null 2>&1; then
            PKG_MGR="apt-rpm"
        else
            PKG_MGR="apt"
        fi
    elif command -v dnf >/dev/null 2>&1; then
        PKG_MGR="dnf"
    elif command -v yum >/dev/null 2>&1; then
        PKG_MGR="yum"
    elif command -v zypper >/dev/null 2>&1; then
        PKG_MGR="zypper"
    elif command -v apk >/dev/null 2>&1; then
        PKG_MGR="apk"
    elif command -v xbps-install >/dev/null 2>&1; then
        PKG_MGR="xbps"
    elif command -v emerge >/dev/null 2>&1; then
        PKG_MGR="emerge"
    elif command -v eopkg >/dev/null 2>&1; then
        PKG_MGR="eopkg"
    elif command -v nix-env >/dev/null 2>&1 || [[ "$DISTRO_ID" == "nixos" ]]; then
        PKG_MGR="nix"
    else
        PKG_MGR="unknown"
    fi
}

update_db_once() {
    [[ $DB_UPDATED -eq 1 ]] && return 0
    DB_UPDATED=1
    echo "[deps] Обновление базы пакетов ($PKG_MGR)..."
    case "$PKG_MGR" in
        pacman)  pacman -Sy --noconfirm >/dev/null 2>&1 || true ;;
        apt)     DEBIAN_FRONTEND=noninteractive apt-get update -qq >/dev/null 2>&1 || true ;;
        apt-rpm) apt-get update >/dev/null 2>&1 || true ;;
        dnf)     dnf makecache -q >/dev/null 2>&1 || true ;;
        yum)     yum makecache -q >/dev/null 2>&1 || true ;;
        zypper)  zypper --non-interactive refresh >/dev/null 2>&1 || true ;;
        apk)     apk update >/dev/null 2>&1 || true ;;
        xbps)    xbps-install -S >/dev/null 2>&1 || true ;;
        eopkg)   eopkg update-repo >/dev/null 2>&1 || true ;;
        *)       true ;;
    esac
}

install_pkg_raw() {
    local pkg="$1"
    [[ -z "$pkg" ]] && return 1
    update_db_once
    echo "  -> Попытка установки пакета: $pkg ($PKG_MGR)"
    case "$PKG_MGR" in
        pacman)
            pacman -S --needed --noconfirm "$pkg" >/dev/null 2>&1 && return 0
            # Fallback на AUR helper если есть SUDO_USER
            if [[ -n "${SUDO_USER:-}" ]]; then
                if command -v yay >/dev/null 2>&1; then
                    su - "$SUDO_USER" -c "yay -S --needed --noconfirm $pkg" >/dev/null 2>&1 && return 0
                elif command -v paru >/dev/null 2>&1; then
                    su - "$SUDO_USER" -c "paru -S --needed --noconfirm $pkg" >/dev/null 2>&1 && return 0
                fi
            fi
            return 1
            ;;
        apt)
            DEBIAN_FRONTEND=noninteractive apt-get install -y -qq "$pkg" >/dev/null 2>&1
            ;;
        apt-rpm)
            apt-get install -y "$pkg" >/dev/null 2>&1
            ;;
        dnf)
            dnf install -y -q "$pkg" >/dev/null 2>&1
            ;;
        yum)
            yum install -y -q "$pkg" >/dev/null 2>&1
            ;;
        zypper)
            zypper --non-interactive install --no-recommends "$pkg" >/dev/null 2>&1
            ;;
        apk)
            apk add --no-cache "$pkg" >/dev/null 2>&1
            ;;
        xbps)
            xbps-install -y "$pkg" >/dev/null 2>&1
            ;;
        emerge)
            emerge --noreplace --quiet "$pkg" >/dev/null 2>&1
            ;;
        eopkg)
            eopkg install -y "$pkg" >/dev/null 2>&1
            ;;
        *)
            return 1
            ;;
    esac
}

# Динамический поиск пакета через пакетный менеджер, если стандартные имена не сработали
search_and_install() {
    local hint="$1"
    local file_hint="$2"
    local found=""
    update_db_once
    echo "  -> Автопоиск зависимости '$hint' ($file_hint) в репозиториях $PKG_MGR..."
    case "$PKG_MGR" in
        pacman)
            found="$(pacman -Ssq "^${hint}" 2>/dev/null | head -n 3 || true)"
            if [[ -z "$found" ]]; then
                found="$(pacman -Ssq "${hint}" 2>/dev/null | head -n 3 || true)"
            fi
            ;;
        apt)
            found="$(apt-cache search --names-only "${hint}" 2>/dev/null | awk '{print $1}' | grep -E 'dev$|'"${hint}" | head -n 5 || true)"
            ;;
        apt-rpm)
            found="$(apt-cache search "${hint}" 2>/dev/null | awk '{print $1}' | head -n 5 || true)"
            ;;
        dnf|yum)
            if [[ -n "$file_hint" ]]; then
                found="$($PKG_MGR provides -q "*/${file_hint}" 2>/dev/null | awk -F':' '/^[A-Za-z0-9_.+-]+-/{print $1}' | sed -E 's/-[0-9].*$//' | sort -u | head -n 3 || true)"
            fi
            if [[ -z "$found" ]]; then
                found="$($PKG_MGR search -q "${hint}" 2>/dev/null | awk -F'.' '/devel|'"${hint}"'/{print $1}' | head -n 3 || true)"
            fi
            ;;
        zypper)
            if [[ -n "$file_hint" ]]; then
                found="$(zypper --non-interactive se --provides --match-substrings "${file_hint}" 2>/dev/null | awk -F'|' 'NR>4 && $2 ~ /[a-z]/ {gsub(/ /,"",$2); print $2}' | head -n 3 || true)"
            fi
            if [[ -z "$found" ]]; then
                found="$(zypper --non-interactive se "${hint}" 2>/dev/null | awk -F'|' 'NR>4 && $2 ~ /devel|'"${hint}"'/ {gsub(/ /,"",$2); print $2}' | head -n 3 || true)"
            fi
            ;;
        apk)
            found="$(apk search -q "*${hint}*" 2>/dev/null | sed -E 's/-[0-9].*$//' | sort -u | head -n 5 || true)"
            ;;
        xbps)
            found="$(xbps-query -Rs "${hint}" 2>/dev/null | awk '{print $2}' | sed -E 's/-[0-9][^ ]*$//' | head -n 5 || true)"
            ;;
        eopkg)
            found="$(eopkg search "${hint}" 2>/dev/null | awk '{print $1}' | head -n 5 || true)"
            ;;
    esac

    for p in $found; do
        if install_pkg_raw "$p"; then
            return 0
        fi
    done
    return 1
}

# Проверки наличия инструментов и C-заголовков
has_header() {
    local h="$1"
    for dir in /usr/include /usr/local/include /usr/include/x86_64-linux-gnu /usr/include/aarch64-linux-gnu; do
        [[ -f "$dir/$h" ]] && return 0
    done
    return 1
}

has_pkg() {
    command -v pkg-config >/dev/null 2>&1 && pkg-config --exists "$1" 2>/dev/null
}

check_gcc()    { command -v gcc >/dev/null 2>&1; }
check_gpp()    { command -v g++ >/dev/null 2>&1; }
check_make()   { command -v make >/dev/null 2>&1; }
check_pkgcfg() { command -v pkg-config >/dev/null 2>&1; }
check_curl()   { command -v curl >/dev/null 2>&1; }
check_ping()   { command -v ping >/dev/null 2>&1; }
check_fw()     { command -v nft >/dev/null 2>&1 || command -v iptables >/dev/null 2>&1; }
check_zlib()   { has_pkg zlib || has_header "zlib.h"; }
check_nfq()    { has_pkg libnetfilter_queue || has_header "libnetfilter_queue/libnetfilter_queue.h"; }
check_nfnl()   { has_pkg libnfnetlink || has_header "libnfnetlink/libnfnetlink.h"; }
check_mnl()    { has_pkg libmnl || has_header "libmnl/libmnl.h"; }
check_lua() {
    has_pkg luajit && return 0
    for d in /usr/include/luajit-2.1 /usr/include/luajit-2.0 /usr/local/include/luajit-2.1; do
        [[ -f "$d/lua.h" ]] && return 0
    done
    for v in lua5.4 lua-5.4 lua5.3 lua-5.3 lua5.2 lua5.1 lua; do
        has_pkg "$v" && return 0
    done
    for d in /usr/include/lua5.4 /usr/include/lua5.3 /usr/include/lua5.1 /usr/include; do
        [[ -f "$d/lua.h" ]] && return 0
    done
    return 1
}

ensure_dep() {
    local label="$1"
    local check_fn="$2"
    local search_hint="$3"
    local file_hint="$4"
    shift 4

    if "$check_fn"; then
        echo "[OK] $label"
        return 0
    fi

    echo "[MISSING] $label — устанавливаем автоматически..."
    for cand in "$@"; do
        if install_pkg_raw "$cand" && "$check_fn"; then
            echo "[INSTALLED] $label ($cand)"
            return 0
        fi
    done

    # Динамический автопоиск через пакетный менеджер
    if search_and_install "$search_hint" "$file_hint" && "$check_fn"; then
        echo "[INSTALLED] $label (найдено автоматически)"
        return 0
    fi

    echo "[WARN] Не удалось автоматически установить $label."
    return 1
}

detect_pkg_mgr
echo "============================================================"
echo "  ZAPRET LINUX :: Автопроверка зависимостей"
echo "  Distro: ${DISTRO_ID} | Package Manager: ${PKG_MGR}"
echo "============================================================"

if [[ "$PKG_MGR" == "nix" ]]; then
    echo "[INFO] Обнаружен NixOS. Запустите сборку через nix-shell:"
    echo "  nix-shell -p gcc gnumake pkg-config zlib libnetfilter_queue libnfnetlink libmnl luajit nftables curl iputils --run './install.sh --skip-deps'"
    exit 0
fi

if [[ "$PKG_MGR" == "unknown" ]]; then
    echo "[WARN] Неизвестный пакетный менеджер. Продолжаем с тем, что уже установлено в системе."
    exit 0
fi

FAIL=0
case "$PKG_MGR" in
    pacman)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc base-devel || FAIL=1
        ensure_dep "g++"                check_gpp    "gcc"                "g++"                gcc base-devel || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make base-devel || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkgconf"            "pkg-config"         pkgconf pkg-config || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables-nft iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping (iputils)"     check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib"               "zlib.h"             zlib || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit lua54 lua || FAIL=1
        ;;
    apt)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc build-essential || FAIL=1
        ensure_dep "g++"                check_gpp    "g++"                "g++"                g++ build-essential || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make build-essential || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkg-config"         "pkg-config"         pkg-config pkgconf || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils-ping"       "ping"               iputils-ping || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib1g-dev"         "zlib.h"             zlib1g-dev || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "netfilter-queue"    "libnetfilter_queue.h" libnetfilter-queue-dev || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "nfnetlink"          "libnfnetlink.h"     libnfnetlink-dev || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-dev || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              libluajit-5.1-dev liblua5.4-dev liblua5.3-dev || FAIL=1
        ;;
    apt-rpm)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc || FAIL=1
        ensure_dep "g++"                check_gpp    "gcc-c++"            "g++"                gcc-c++ || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkg-config"         "pkg-config"         pkg-config pkgconf || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib-devel"         "zlib.h"             zlib-devel || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-devel || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-devel || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-devel || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit-devel liblua5.4-devel liblua5.3-devel || FAIL=1
        ;;
    dnf|yum)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc || FAIL=1
        ensure_dep "g++"                check_gpp    "gcc-c++"            "g++"                gcc-c++ || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkgconf"            "pkg-config"         pkgconf-pkg-config pkgconf pkgconfig || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables-nft iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib"               "zlib.h"             zlib-ng-compat-devel zlib-devel || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-devel || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-devel || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-devel || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit-devel lua-devel || FAIL=1
        ;;
    zypper)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc || FAIL=1
        ensure_dep "g++"                check_gpp    "gcc-c++"            "g++"                gcc-c++ || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkgconf"            "pkg-config"         pkgconf-pkg-config pkg-config || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib-devel"         "zlib.h"             zlib-devel || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-devel || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-devel || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-devel || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit-devel lua54-devel lua-devel || FAIL=1
        ;;
    apk)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc build-base || FAIL=1
        ensure_dep "g++"                check_gpp    "g++"                "g++"                g++ build-base || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make build-base || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkgconf"            "pkg-config"         pkgconf || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib-dev"           "zlib.h"             zlib-dev || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-dev || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-dev || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-dev || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit-dev lua5.4-dev lua5.3-dev || FAIL=1
        ;;
    xbps)
        ensure_dep "gcc"                check_gcc    "gcc"                "gcc"                gcc base-devel || FAIL=1
        ensure_dep "g++"                check_gpp    "gcc"                "g++"                gcc base-devel || FAIL=1
        ensure_dep "make"               check_make   "make"               "make"               make base-devel || FAIL=1
        ensure_dep "pkg-config"         check_pkgcfg "pkg-config"         "pkg-config"         pkg-config || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "ping"               check_ping   "iputils"            "ping"               iputils || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib-devel"         "zlib.h"             zlib-devel || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-devel || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-devel || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-devel || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "LuaJIT"             "lua.h"              LuaJIT-devel lua54-devel lua-devel || FAIL=1
        ;;
    emerge)
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                net-firewall/nftables net-firewall/iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               net-misc/curl || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib"               "zlib.h"             sys-libs/zlib || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" net-libs/libnetfilter_queue || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     net-libs/libnfnetlink || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           net-libs/libmnl || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              dev-lang/luajit dev-lang/lua || FAIL=1
        ;;
    eopkg)
        ensure_dep "build tools"        check_gpp    "system.devel"       "g++"                gcc g++ make pkg-config || FAIL=1
        ensure_dep "nftables"           check_fw     "nftables"           "nft"                nftables iptables || FAIL=1
        ensure_dep "curl"               check_curl   "curl"               "curl"               curl || FAIL=1
        ensure_dep "zlib"               check_zlib   "zlib-devel"         "zlib.h"             zlib-devel || FAIL=1
        ensure_dep "libnetfilter_queue" check_nfq    "libnetfilter_queue" "libnetfilter_queue.h" libnetfilter_queue-devel || FAIL=1
        ensure_dep "libnfnetlink"       check_nfnl   "libnfnetlink"       "libnfnetlink.h"     libnfnetlink-devel || FAIL=1
        ensure_dep "libmnl"             check_mnl    "libmnl"             "libmnl.h"           libmnl-devel || FAIL=1
        ensure_dep "luajit / lua"       check_lua    "luajit"             "lua.h"              luajit-devel lua-devel || FAIL=1
        ;;
esac

if [[ $FAIL -ne 0 ]]; then
    echo "[WARN] Часть зависимостей не удалось установить автоматически, пробуем продолжить сборку..."
    exit 1
fi

echo "[OK] Все зависимости установлены."
