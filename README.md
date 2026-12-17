# Sophia P4-V3 (Full AiKoder + 25fps HW-JPEG Animations + OV02C10 Live Camera + microSD)

Прошивка `r12` для **Guition JC1060P470C-I-W-Y (Rev V3 / ESP32-P4 rev 3.2)**.

## Что положить на microSD (из папки `SD_CARD_CONTENT/`)
Скопируйте в корень FAT32-карты microSD:
- `anim/` — готовые 25 fps MJPEG-циклы (352×352, аппаратный JPEG-декодер ESP32-P4):
  - `idle.mjpg` — ожидание
  - `speaking.mjpg` — разговор
  - `dance.mjpg` — **весёлые танцы под музыку** (автоматически включается от DJ WASAPI / музыки на ПК!)
  - `coffee.mjpg` — кофе / бодрость
  - `cozy.mjpg` — уют / отдых / поглаживание
- `skins/` — 9 статичных портретов Софии (`base`, `cozy`, `cyber`, `flirt`, `casual`, `balcony`, `bedroom`, `cafe`, `sunset`)
- `config.json` — настройки Wi-Fi, IP хаба, громкости и микрофона без перепрошивки
- `convert_video.bat` — перетащите любой MP4 с Софией (Kling/Veo/Grok), чтобы получить готовый 25 fps `.mjpg` для microSD

## Камера OV02C10
- По кнопке **CAM** запускается реальный видеопоток MIPI-CSI + ISP (1920×1080 → 352×352 RGB565) прямо в окне Софии. Повторное нажатие **CAM** останавливает камеру и освобождает PSRAM.
