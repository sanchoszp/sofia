# Sophia P4-V3 — Прошивка для Guition JC1060P470C-I-W-Y (Ревизия V3)

Прошивка на **ESP-IDF 5.5 + LVGL 9** под плату **Guition JC1060P470C-I-W-Y V3** (`ESP32-P4NRW32` rev v3.x + `ESP32-C6` Wi-Fi 6 + 7" `1024×600` IPS MIPI-DSI `JD9165` + тач `GT911`). Подключается напрямую к локальному хабу `cybergirl-hub.exe` (`http://192.168.1.10:8787`).

## Что умеет
- Анимированное киберпанк-лицо Софии (моргание, реакция на тревогу, стресс, низкую энергию и поглаживание по экрану).
- Живые метрики **Living Core** (`Energy`, `Oxytocin`, `Stress`, `Boredom`), текущая рутина, погода и часы.
- Показатели с **Redmi Watch** (`HR`, `SpO2`, `Steps`, `Sleep`) и статус Саши.
- 4 крупные сенсорные кнопки: `COFFEE`, `SOOTHE`, `PET`, `SYNC` — отправляют команды напрямую в `cybergirl-hub.exe`.
- Собран с правильными флагами под **ревизию V3** (`CONFIG_ESP32P4_SELECTS_REV_LESS_V3=n`, `CONFIG_ESP32P4_REV_MIN_301=y`, `360 MHz`), без чёрного экрана.

## Как получить готовый `.bin` за 3 минуты (без установки ESP-IDF на ПК)

1. Создай **приватный** репозиторий на GitHub и загрузи в него все файлы из этого архива (включая скрытую папку `.github/workflows/build.yml`).
2. Открой вкладку **Actions** -> **Build Sophia P4 V3 Firmware** -> нажми **Run workflow**.
3. Впиши прямо в поля формы:
   - `wifi_ssid` — имя твоего Wi-Fi
   - `wifi_pass` — пароль Wi-Fi
   - `hub_host` — IP компьютера с `cybergirl-hub.exe` (по умолчанию `192.168.1.10`)
   - `hub_port` — `8787`
4. Подожди ~3 минуты и скачай артефакт **`sophia-p4-v3-firmware-bin`** -> внутри лежит единый файл **`sophia-p4-v3-merged.bin`**.

## Как прошить плату V3 (один файл, адрес `0x0`)

Подключи `JC1060P470C` по USB-C к ПК (при необходимости зажми `BOOT` -> нажми `RESET` -> отпусти `BOOT`) и прошей одним из способов:

- **Через браузер Chrome (без установки программ):** открой `espressif.github.io/esptool-js`, нажми **Connect**, выбери COM-порт, укажи адрес **`0x0`** и файл **`sophia-p4-v3-merged.bin`**, нажми **Program**.
- **Через `esptool` в терминале:**
  ```bash
  esptool --chip esp32p4 --baud 460800 write_flash 0x0 sophia-p4-v3-merged.bin
  ```
