#pragma once

/* ============================================================================
 * USER CONFIGURATION (also overridable via GitHub Actions workflow inputs)
 * ============================================================================ */
#ifndef SOPHIA_WIFI_SSID
#define SOPHIA_WIFI_SSID       "YOUR_WIFI_SSID"
#endif

#ifndef SOPHIA_WIFI_PASS
#define SOPHIA_WIFI_PASS       "YOUR_WIFI_PASSWORD"
#endif

#ifndef SOPHIA_HUB_HOST
#define SOPHIA_HUB_HOST        "192.168.1.10"
#endif

#ifndef SOPHIA_HUB_PORT
#define SOPHIA_HUB_PORT        8787
#endif

#define SOPHIA_POLL_MS         4000
#define SOPHIA_TZ_KYIV         "EET-2EEST,M3.5.0/3,M10.5.0/4"

/* ============================================================================
 * GUITION JC1060P470C-I-W-Y (Hardware Revision V3) VERIFIED PINOUT
 * ============================================================================ */
#define BOARD_LCD_H_RES        1024
#define BOARD_LCD_V_RES        600
#define BOARD_LCD_RST_GPIO     27
#define BOARD_LCD_BL_GPIO      23
#define BOARD_MIPI_LDO_CHAN    3
#define BOARD_MIPI_LDO_MV      2500

/* Shared I2C Bus (GT911 Touch, ES8311 Audio Codec, OV02C10 Camera) */
#define BOARD_I2C_PORT         0
#define BOARD_I2C_SDA_GPIO     7
#define BOARD_I2C_SCL_GPIO     8
#define BOARD_I2C_FREQ_HZ      400000

/* GT911 Capacitive Touch */
#define BOARD_TOUCH_RST_GPIO   22
#define BOARD_TOUCH_INT_GPIO   21
