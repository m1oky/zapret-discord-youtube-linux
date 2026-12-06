# zapret-discord-youtube-linux

Нативный порт **zapret-discord-youtube v2.0.0** для Linux на базе движка **nfqws2** (Netfilter `NFQUEUE` + `nftables` / `iptables`) и консольного менеджера на **C++20**.

Все 24 стратегии обхода DPI, бинарные пейлоады и Lua-модули десинхронизации работают с теми же флагами и логикой профилей, что и в оригинальной Windows-сборке, но без `WinDivert` и Wine.

---

## Особенности

- **Полная совместимость флагов:** 1-в-1 перенос параметров `--lua-desync`, `--blob`, `--template`, `--import`, `Game Filter`, `IPSet Filter` и `YouTube WS` (`wssize-compensate` / `wssize-retry`).
- **Монолитное C++20 ядро:** все 24 базовые стратегии вшиты в бинарник `zapret-manager` (поддерживается также добавление своих `.bat`-профилей в `core/strategies/`).
- **Автоустановка зависимостей:** `core/scripts/deps.sh` сам определяет дистрибутив и пакетный менеджер (`pacman`, `apt`, `apt-rpm`, `dnf`/`yum`, `zypper`, `apk`, `xbps`, `emerge`, `eopkg`) и при необходимости ищет недостающие библиотеки в репозиториях.
- **Универсальный перехват трафика:** таблица `inet zapret` в `nftables` (IPv4 + IPv6, склейка пересекающихся диапазонов портов, флаг `bypass`) с автоматическим откатом на `iptables` / `ip6tables`.
- **Интеграция с systemd:** установка выбранной стратегии в автозагрузку, проверка статуса, диагностика сети и многопоточный тестер конфигов.

---

## Быстрый старт

Рекомендуется размещать проект в `/opt`, так как после запуска `nfqws2` сбрасывает привилегии на системного пользователя `UID=2147483647` и должен иметь права на чтение каталогов `core/lists/` и `core/lua/`.

```bash
sudo git clone [https://github.com/m1oky/zapret-discord-youtube-linux.git](https://github.com/m1oky/zapret-discord-youtube-linux.git) /opt/zapret-discord-youtube-linux
cd /opt/zapret-discord-youtube-linux
chmod +x install.sh service.sh general*.sh core/scripts/*.sh
./service.sh
```

При первом запуске `./service.sh` автоматически установит недостающие пакеты, скомпилирует `nfqws2` и `zapret-manager` и откроет главное меню.

> Если проект находится внутри `/home/<user>`, разрешите проход по директории:
> `chmod o+x ~ && chmod -R a+rX ~/zapret-discord-youtube-linux`

---

## Использование

### Консольный менеджер (`service.sh`)

```bash
./service.sh
```

| Пункт меню | Назначение |
| :--- | :--- |
| `1. Install / Reinstall Service` | Проверка аргументов (`--dry-run`) и установка стратегии как `zapret.service` |
| `2. Remove Services` | Остановка службы, удаление unit-файла и очистка правил фаервола |
| `3. Check Status` | Проверка состояния `systemd`, `nftables`/`iptables` и процесса `nfqws2` |
| `4. Game Filter` | Включение обхода для игровых TCP/UDP портов и настройка диапазонов |
| `5. IPSet Filter` | Переключение режима списков IP (`loaded` / `none` / `any`) |
| `6. Auto-Update Check` | Включение или отключение проверки обновлений при запуске |
| `7. YouTube WS` | Выбор режима `GooglevideoWS` (`disabled`, `ws-fake`, `ws-disorder`, `ws-disorder2`) |
| `8. Replace Active Fakes` | Подмена активных UDP-фейков для Discord и игр из `core/bin/*.bin` |
| `9–11. Updates` | Обновление `ipset-all.txt`, проверка `/etc/hosts` и версии |
| `12. Run Diagnostics` | Проверка `nftables`, `tcp_timestamps`, прокси, VPN/TUN-интерфейсов и кэша Discord |
| `13. Run Tests` | Многопоточный прогон стратегий (`Standard HTTP/TLS/Ping` и `DPI TCP 16-20KB`) |

### Разовый запуск стратегии без службы

```bash
./general.sh
# или любая альтернативная стратегия:
./"general (ALT10).sh"
```

Остановка по `Ctrl+C` автоматически очищает правила `nftables` / `iptables`.

---

## Структура проекта

```text
zapret-discord-youtube-linux/
├── install.sh              # Установка зависимостей и сборка nfqws2 + zapret-manager
├── service.sh              # Точка входа в TUI-менеджер
├── general*.sh             # Лаунчеры для 24 встроенных стратегий
└── core/
    ├── src/                # Исходный код C++20 менеджера и вшитых стратегий
    ├── nfq2/               # Исходный код ядра nfqws2
    ├── scripts/            # deps.sh, fw_apply.sh, fw_clear.sh, run_strategy.sh
    ├── bin/                # Собранные бинарники и *.bin пейлоады
    ├── lists/              # Списки доменов и IP-адресов
    ├── lua/                # Lua-скрипты десинхронизации
    └── utils/              # targets.txt и файлы конфигурации режимов
```

---

<sub>
Based on <a href="https://github.com/bol-van/zapret2">zapret2</a> (<code>nfqws2</code> core &amp; Lua libraries, MIT License, Copyright (c) 2016–2026 bol-van) and <a href="https://github.com/Flowseal/zapret-discord-youtube">zapret-discord-youtube</a> (DPI bypass strategies, fake payloads &amp; lists by Flowseal).
</sub>
